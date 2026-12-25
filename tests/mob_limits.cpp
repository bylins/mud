// Part of Bylins http://www.mud.ru
// Mob parameter limits (issue #4223): one set of ranges for loaders, OLC, admin API and recalc.

#include "engine/entities/mob_limits.h"

#include <gtest/gtest.h>

TEST(MobLimits, RangeClampAndContains) {
	constexpr mob_limits::Range range{-5, 10};
	EXPECT_EQ(-5, range.Clamp(-100));
	EXPECT_EQ(3, range.Clamp(3));
	EXPECT_EQ(10, range.Clamp(100));
	EXPECT_TRUE(range.Contains(-5));
	EXPECT_TRUE(range.Contains(10));
	EXPECT_FALSE(range.Contains(11));
}

TEST(MobLimits, ClampOnLoadReturnsClampedValue) {
	EXPECT_EQ(300, mob_limits::ClampOnLoad(mob_limits::kCastSuccess, 1000, 100, "cast_success"));
	EXPECT_EQ(-200, mob_limits::ClampOnLoad(mob_limits::kCastSuccess, -1000, 100, "cast_success"));
	EXPECT_EQ(42, mob_limits::ClampOnLoad(mob_limits::kCastSuccess, 42, 100, "cast_success"));
}

// The values agreed in #4223 / #4362: what OLC accepts is what survives a reboot.
TEST(MobLimits, AgreedValues) {
	EXPECT_EQ(999, mob_limits::kMorale.max);
	EXPECT_EQ(-999, mob_limits::kMorale.min);
	EXPECT_EQ(200, mob_limits::kInitiative.max);
	EXPECT_EQ(-200, mob_limits::kInitiative.min);
	EXPECT_EQ(300, mob_limits::kCastSuccess.max);
	EXPECT_EQ(127, mob_limits::kExtraAttack.max);
	EXPECT_EQ(400, mob_limits::kSaving.max);
	EXPECT_EQ(100, mob_limits::kResistance.max);
	EXPECT_EQ(100, mob_limits::kBaseStat.max);
	EXPECT_EQ(100, mob_limits::kLevel.max);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
