#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

class CharData;
class ObjData;

namespace msdp {
// Tokens are local to one observer. Never put an address, a vnum or a game UID on the wire.
// Each refresh retires entries missing from that view. A weak owner also catches allocator
// reuse between two samples, without keeping extracted entities alive.
class ViewIds {
 public:
	enum class Scope { kRoom, kInspection };

	void reset() {
		entries_.clear();
		viewer_ = nullptr;
	}
	void observe(const CharData *viewer, int room) {
		if (viewer_ != viewer || room_ != room) {
			reset();
			viewer_ = viewer;
			room_ = room;
		}
	}
	void begin(Scope scope) {
		for (auto &[key, entry] : entries_) {
			if (entry.scope == scope) {
				entry.seen = false;
			}
		}
	}
	void finish(Scope scope) {
		std::erase_if(entries_, [scope](const auto &pair) {
			return pair.second.scope == scope && !pair.second.seen;
		});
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
	};
	std::string token(const void *key, const std::shared_ptr<const void> &owner, Scope scope);
	std::unordered_map<const void *, Entry> entries_;
	const CharData *viewer_{};
	int room_{};
	std::uint64_t next_{1};
};
}  // namespace msdp
