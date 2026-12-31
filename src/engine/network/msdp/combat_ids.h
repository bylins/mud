#pragma once

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

class CharData;

namespace msdp {
// A pursuit belongs to one connection and one controlled character. Room changes
// invalidate ViewIds, but must not discard an opponent who just fled.
class CombatIds {
 public:
	using Clock = std::chrono::steady_clock;
	using Time = Clock::time_point;

	void clear() { entries_.clear(); last_.reset(); }
	void clear_reports();
	void remember(const std::shared_ptr<CharData> &viewer, const std::shared_ptr<CharData> &enemy);
	std::shared_ptr<CharData> last(CharData *viewer, Time now = Clock::now()) const;
	std::string number(CharData *viewer, CharData *enemy, Time now = Clock::now()) const;
	void start(const std::shared_ptr<CharData> &viewer, const std::shared_ptr<CharData> &enemy,
			   Time now = Clock::now());
	void finish(CharData *enemy, Time now = Clock::now());
	std::string id(CharData *viewer, CharData *enemy, Time now = Clock::now()) const;
	std::shared_ptr<CharData> find(CharData *viewer, std::string_view token, Time now = Clock::now()) const;

 private:
	struct Entry {
		std::weak_ptr<CharData> enemy;
		std::string token;
		std::string number;
		Time until;
	};
	const Entry *lookup(CharData *viewer, CharData *enemy, Time now) const;
	std::weak_ptr<CharData> viewer_;
	std::weak_ptr<CharData> last_;
	unsigned next_number_ = 1;
	std::unordered_map<CharData *, Entry> entries_;
};

// Shown only beside a visible, addressable opponent in the current room.
std::string CombatNumber(CharData *viewer, CharData *enemy);

// Only for explicit single-character targets. Never search the world by this token.
CharData *ResolveCombatId(CharData *viewer, std::string_view argument);
}  // namespace msdp
