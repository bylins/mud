#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class CharData;
class ObjData;

namespace msdp {
// Reserve numeric selectors, including malformed tails: never retry a stale
// or invalid @ID as an alias, label, extra description or ordinal.
inline bool IsViewTarget(std::string_view arg) {
	return arg.size() >= 2 && arg[0] == '@' && arg[1] >= '0' && arg[1] <= '9';
}
bool ViewTargetsEnabled(const CharData *viewer);
inline bool IsViewTarget(const CharData *viewer, std::string_view arg) {
	return IsViewTarget(arg) && ViewTargetsEnabled(viewer);
}
bool MatchesViewTarget(CharData *viewer, CharData *candidate, std::string_view arg);
bool MatchesViewTarget(CharData *viewer, ObjData *candidate, std::string_view arg);
// Only for the already authorized personal depot list.
bool MatchesDepotTarget(CharData *viewer, ObjData *candidate, std::string_view arg);

// Per connection, independent of room changes and MSDP renegotiation.
class CharacterViewLimit {
 public:
	using Clock = std::chrono::steady_clock;
	enum class Decision { kAllow, kNotify, kDrop };

	Decision consume(Clock::time_point now = Clock::now()) {
		if (now < available_[next_]) {
			if (notified_) {
				return Decision::kDrop;
			}
			notified_ = true;
			return Decision::kNotify;
		}
		available_[next_] = now + std::chrono::seconds(1);
		next_ = (next_ + 1) % available_.size();
		notified_ = false;
		return Decision::kAllow;
	}

 private:
	std::array<Clock::time_point, 4> available_{};
	std::size_t next_ = 0;
	bool notified_ = false;
};

// Tokens are local to one observer. Never put an address, a vnum or a game UID on the wire.
// Only entries in the current view can be selected. A separate zone cache
// remembers NPC numbers, never permissions or strong references to mobs.
class ViewIds {
 public:
	enum class Scope { kRoom, kInspection, kInventory, kBags };

	// Keep recognizing stale selectors after a room change or unsubscribe.
	// A plain text connection never issues IDs and keeps the old name parser.
	bool has_issued_ids() const { return next_ != 1; }

	// Если игрок видит те же вещи в том же состоянии, повторное сообщение не собираем.
	struct ItemState {
		std::string id;
		std::string parent;
		std::string name;
		std::string aliases;
		std::string label;
		std::string_view kind;
		std::string_view state;
		int slot;
		int weight;
		bool stacked;
		bool bag;
		bool operator==(const ItemState &) const = default;
	};
	std::vector<ItemState> items;
	int encoding = -1;
	std::string inventory;
	std::unordered_map<std::string, std::string> bags;

	void leave_room() {
		items.clear();
		encoding = -1;
		inventory.clear();
		bags.clear();
		entries_.clear();
		room_ = -1;
	}
	void reset() {
		leave_room();
		viewer_ = nullptr;
		zone_ = -1;
		mobs_.clear();
	}
	void observe(const CharData *viewer, int room);
	void prune_mobs();
	void begin(Scope scope) {
		for (auto &[key, entry] : entries_) {
			if (entry.scope == scope) {
				entry.seen = false;
			}
		}
	}
	void finish(Scope scope);
	void forget_bags() {
		items.clear();
		encoding = -1;
		bags.clear();
		std::erase_if(entries_, [](const auto &pair) { return pair.second.scope == Scope::kBags; });
	}
	// Реплика и команда могут использовать только уже выданный номер из текущего снимка.
	std::string_view current_id(const CharData *viewer, int room, const void *key) const {
		if (!viewer || viewer != viewer_ || room != room_) {
			return {};
		}
		const auto it = entries_.find(key);
		if (it == entries_.end() || !it->second.seen || !it->second.tracked || it->second.owner.expired()) {
			return {};
		}
		return it->second.id;
	}
	bool matches(const CharData *viewer, int room, const void *key, std::string_view arg) const {
		return IsViewTarget(arg) && arg.substr(1) == current_id(viewer, room, key);
	}
	void forget(const CharData *ch) { entries_.erase(ch); }
	std::string character(CharData *ch);
	std::string object(ObjData *obj, Scope scope);

 private:
	struct Entry {
		std::weak_ptr<const void> owner;
		std::string id;
		Scope scope;
		bool seen;
		bool tracked;
		std::weak_ptr<ObjData> item;
	};
	std::string token(const void *key, const std::shared_ptr<const void> &owner, Scope scope, std::uint64_t remembered = 0);
	struct RememberedMob {
		std::weak_ptr<CharData> owner;
		std::uint64_t id;
	};
	std::unordered_map<long, RememberedMob> mobs_;
	int zone_ = -1;
	unsigned prune_tick_ = 0;
	std::unordered_map<const void *, Entry> entries_;
	const CharData *viewer_{};
	int room_{};
	std::uint64_t next_{1};
};
}  // namespace msdp
