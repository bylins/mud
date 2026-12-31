/**
\file feat_timer.h - a part of the Bylins engine.
\brief The delay before a feat can be used again, from the <timed> tag of a feat in cfg/feats.xml.
\details <timed base="18" min="3" remort_divisor="1"/>: the delay is base - remorts / remort_divisor, but not
 less than min. A <timed/> without attributes only marks the feat as timed; its delay is set in code.
 charges="N" (issue.magus-veil, needs base): the feat can be used N times in a row -- each use adds its delay
 to one timer, a use is refused once that timer would pass N delays, so a charge comes back every delay.
*/

#ifndef BYLINS_SRC_GAMEPLAY_ABILITIES_FEAT_TIMER_H_
#define BYLINS_SRC_GAMEPLAY_ABILITIES_FEAT_TIMER_H_

#include "feats_constants.h"
#include "utils/parser_wrapper.h"

#include <optional>
#include <string>

namespace feats {

struct FeatTimer {
	static constexpr int kMaxDelay{255};	// TimedFeat::time is one byte

	bool has_base{false};	// false: a plain marker, the delay is computed in code
	int base{0};
	int min{1};
	int remort_divisor{0};	// 0 -- remorts do not shorten the delay
	int charges{1};			// uses in a row before the feat must wait (see the file comment)

	// The delay for a character with `remorts` remorts; only meaningful with has_base.
	[[nodiscard]] int CalcDelay(int remorts) const;
	// Uses left for a character with `remorts` remorts whose feat timer has `hours_left` to run; 0 without base.
	[[nodiscard]] int ChargesLeft(int remorts, int hours_left) const;
	// #4520: hours until the next use comes back; 0 when every charge is there or without base.
	[[nodiscard]] int NextChargeIn(int remorts, int hours_left) const;
	// The delay as text for immortals, e.g. "18 - remorts hours, at least 3".
	[[nodiscard]] std::string Describe() const;

	// Reads the <timed> child of the <feat> node `node` points at. No tag -- nullopt; an invalid tag is
	// logged and also gives nullopt.
	[[nodiscard]] static std::optional<FeatTimer> Parse(parser_wrapper::DataNode &node, EFeat owner);
};

} // namespace feats

#endif // BYLINS_SRC_GAMEPLAY_ABILITIES_FEAT_TIMER_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
