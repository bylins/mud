// issue #4428: главное меню medit показывает первые умения и заклинания моба, а не пустую строку.

#include "engine/olc/olc.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

TEST(MeditAbilityPreview, EmptyListSaysNone) {
	EXPECT_EQ(MeditAbilityPreview({}), "нет");
}

TEST(MeditAbilityPreview, ShortListEndsWithDot) {
	EXPECT_EQ(MeditAbilityPreview({"пнуть (50)"}), "пнуть (50).");
	EXPECT_EQ(MeditAbilityPreview({"пнуть (50)", "оглушить (60)"}), "пнуть (50), оглушить (60).");
}

TEST(MeditAbilityPreview, ExactlyFiveEndsWithDot) {
	const std::vector<std::string> five{"a", "b", "c", "d", "e"};
	ASSERT_EQ(five.size(), kMeditAbilityPreviewSize);
	EXPECT_EQ(MeditAbilityPreview(five), "a, b, c, d, e.");
}

TEST(MeditAbilityPreview, LongerListShowsFiveAndEllipsis) {
	EXPECT_EQ(MeditAbilityPreview({"a", "b", "c", "d", "e", "f", "g"}), "a, b, c, d, e...");
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
