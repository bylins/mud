#include "engine/entities/mob_limits.h"

#include "engine/structs/structs.h"
#include "utils/logger.h"

namespace mob_limits {

static_assert(kRemort.max == kMaxRemort, "mob remorts are capped like the players'");

int ClampOnLoad(const Range &range, int value, int mob_vnum, const char *field) {
	const int clamped = range.Clamp(value);
	if (clamped != value) {
		log("SYSERR: mob %d: %s = %d is out of range [%d, %d], set to %d.",
			mob_vnum, field, value, range.min, range.max, clamped);
	}
	return clamped;
}

} // namespace mob_limits

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
