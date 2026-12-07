// Убывающая отдача спас-бросков с одеваемых предметов: сумма отрицательных apply одного спаса
// с вещей R ложится в спас как E = 900 * R / (900 + R). Тест держит таблицу формулы и то, что
// копилка забирает только вещевые минусы своего спаса, а штрафы и прочее оставляет как было.

#include <gtest/gtest.h>

#include "char.utilities.hpp"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/saving.h"

namespace saving_item_diminishing_test {

TEST(ItemSaving_Diminish, TableFromTheProposal) {
	EXPECT_EQ(-29, DiminishItemSaving(-30));
	EXPECT_EQ(-90, DiminishItemSaving(-100));
	EXPECT_EQ(-163, DiminishItemSaving(-200));
	EXPECT_EQ(-225, DiminishItemSaving(-300));
	EXPECT_EQ(-321, DiminishItemSaving(-500));
	EXPECT_EQ(-360, DiminishItemSaving(-600));
	EXPECT_EQ(-473, DiminishItemSaving(-1000));
}

TEST(ItemSaving_Diminish, ZeroAndPenaltiesAreNotTouched) {
	EXPECT_EQ(0, DiminishItemSaving(0));
	EXPECT_EQ(50, DiminishItemSaving(50));
}

TEST(ItemSaving_Diminish, EachNextPointGivesLess) {
	// Каждое очко с вещей не ухудшает спас, но каждые следующие 100 очков дают меньше прежних.
	// Шаг 100, а не 1: целое деление на соседних очках даёт дрожание в единицу.
	for (int raw = -1; raw >= -3000; --raw) {
		EXPECT_LE(DiminishItemSaving(raw), DiminishItemSaving(raw + 1)) << "raw " << raw;
	}
	int previous_gain = DiminishItemSaving(-100) - DiminishItemSaving(0);
	for (int raw = -200; raw >= -1700; raw -= 100) {
		const int gain = DiminishItemSaving(raw) - DiminishItemSaving(raw + 100);
		EXPECT_GT(gain, previous_gain) << "raw " << raw;
		previous_gain = gain;
	}
}

TEST(ItemSaving_Diminish, NeverReachesTheScale) {
	EXPECT_GT(DiminishItemSaving(-99999 * 100), -kItemSavingScale);
}

TEST(ItemSaving_Collect, TakesOnlyNegativeSavingApplies) {
	ItemSavings savings;
	EXPECT_TRUE(savings.Collect(EApply::kSavingStability, -30));
	EXPECT_FALSE(savings.Collect(EApply::kSavingStability, 20));   // штраф применяют как есть
	EXPECT_FALSE(savings.Collect(EApply::kAc, -10));                // защита -- не спас
	EXPECT_FALSE(savings.Collect(EApply::kHp, -10));
	EXPECT_EQ(-30, savings.Raw(ESaving::kStability));
}

TEST(ItemSaving_Collect, EachSavingHasItsOwnSum) {
	ItemSavings savings;
	savings.Collect(EApply::kSavingWill, -100);
	savings.Collect(EApply::kSavingCritical, -200);
	savings.Collect(EApply::kSavingStability, -300);
	savings.Collect(EApply::kSavingStability, -300);
	savings.Collect(EApply::kSavingReflex, -500);
	EXPECT_EQ(-100, savings.Raw(ESaving::kWill));
	EXPECT_EQ(-200, savings.Raw(ESaving::kCritical));
	EXPECT_EQ(-600, savings.Raw(ESaving::kStability));
	EXPECT_EQ(-500, savings.Raw(ESaving::kReflex));
}

TEST(ItemSaving_Apply, CompressedSumAddsToLinearRest) {
	test_utils::CharacterBuilder builder;
	builder.create_new();
	auto ch = builder.get();
	// Слава, бафы и штрафы к этому моменту уже лежат в спасе линейно.
	SetSave(ch.get(), ESaving::kStability, -150 + 20);
	SetSave(ch.get(), ESaving::kWill, 0);

	ItemSavings savings;
	savings.Collect(EApply::kSavingStability, -300);
	savings.Collect(EApply::kSavingStability, -300);
	savings.ApplyTo(ch.get());

	EXPECT_EQ(-130 - 360, GetSave(ch.get(), ESaving::kStability));
	EXPECT_EQ(0, GetSave(ch.get(), ESaving::kWill));
}

TEST(ItemSaving_Shown, DiminishedFlagForScoreAll) {
	// «счет все» красит цифру спаса, только когда убывающая отдача её реально срезала.
	test_utils::CharacterBuilder builder;
	builder.create_new();
	auto ch = builder.get();

	ItemSavings savings;
	savings.Collect(EApply::kSavingStability, -300);   // -300 -> -225: срезано
	savings.Collect(EApply::kSavingWill, -1);          // -1 -> 0: тоже срезано
	savings.ApplyTo(ch.get());

	EXPECT_TRUE(IsItemSavingDiminished(ch.get(), ESaving::kStability));
	EXPECT_TRUE(IsItemSavingDiminished(ch.get(), ESaving::kWill));
	EXPECT_FALSE(IsItemSavingDiminished(ch.get(), ESaving::kCritical));   // с вещей ничего
	EXPECT_FALSE(IsItemSavingDiminished(ch.get(), ESaving::kReflex));

	ItemSavings none;
	none.ApplyTo(ch.get());   // вещи сняли -- пересчёт гасит и признак
	EXPECT_FALSE(IsItemSavingDiminished(ch.get(), ESaving::kStability));
}

}  // namespace saving_item_diminishing_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
