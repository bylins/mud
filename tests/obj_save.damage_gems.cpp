// Камень 907 давал 5% повреждений, стал давать 3%: пересчет уже вплавленных при чтении предмета.

#include <gtest/gtest.h>

#include "engine/db/obj_save.h"

TEST(ObjSaveDamageGems, EveryGemBecomesThreePercent) {
	for (int old_gems = 0; old_gems <= 3; ++old_gems) {
		for (int new_gems = 0; old_gems + new_gems <= 3; ++new_gems) {
			const int fixed = RecalcDamageGems(old_gems * 5 + new_gems * 3);
			EXPECT_EQ((old_gems + new_gems) * 3, fixed) << old_gems << " по 5 и " << new_gems << " по 3";
			EXPECT_EQ(fixed, RecalcDamageGems(fixed));
		}
	}
}

TEST(ObjSaveDamageGems, UnknownSumIsLeftAlone) {
	for (const int percent : {-3, 1, 2, 4, 7, 12, 14, 16, 20}) {
		EXPECT_EQ(percent, RecalcDamageGems(percent));
	}
}
