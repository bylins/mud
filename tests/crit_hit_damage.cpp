// Урон критического удара -- issue #4283.
//
// С декабря 2022 года сопротивление здоровью применялось к исходному урону, а удвоенный затирался:
// tmpdam = ApplyResist(victim, kVitality, dam); dam = max(dam, tmpdam) -- всегда dam, и крит прибавки
// не давал. Теперь крит удваивает урон с потолком в 1/8 максимума жизни жертвы, а сопротивление
// здоровью режет только прибавку.

#include <gtest/gtest.h>

#include "gameplay/mechanics/damage.h"
#include "engine/entities/char_data.h"
#include "utils/utils.h"

namespace {

CharData::shared_ptr MakeVictim(int max_hit, int vitality_resist) {
	auto mob = std::make_shared<CharData>();
	mob->SetNpcAttribute(true);
	mob->player_specials = player_special_data::s_for_mobiles;
	mob->set_rnum(-1);
	mob->SetFlag(EMobFlag::kNpc);
	mob->set_max_hit(max_hit);
	GET_RESIST(mob, EResist::kVitality) = vitality_resist;
	return mob;
}

TEST(CritHitDamage, DoublesWithoutResist) {
	const auto victim = MakeVictim(10000, 0);
	EXPECT_EQ(CritHitDamage(victim.get(), 100), 200);
}

TEST(CritHitDamage, CappedAtEighthOfMaxHit) {
	const auto victim = MakeVictim(1200, 0);   // потолок 150
	EXPECT_EQ(CritHitDamage(victim.get(), 100), 150);
}

TEST(CritHitDamage, NeverBelowNormalHit) {
	// Потолок ниже обычного удара -- прибавки нет, но и урон не режется.
	const auto victim = MakeVictim(400, 0);    // потолок 50
	EXPECT_EQ(CritHitDamage(victim.get(), 100), 100);
}

TEST(CritHitDamage, ResistCutsOnlyTheBonus) {
	// Сопротивление 200 у моба срезает 100..150% -- прибавку целиком, но не сам удар.
	const auto victim = MakeVictim(10000, 200);
	EXPECT_EQ(CritHitDamage(victim.get(), 100), 100);
}

TEST(CritHitDamage, NegativeResistGrowsTheBonus) {
	// Отрицательное сопротивление (уязвимость) прибавку увеличивает: -50 -> x1.5.
	const auto victim = MakeVictim(10000, -50);
	EXPECT_EQ(CritHitDamage(victim.get(), 100), 250);
}

TEST(CritHitDamage, PartialResistKeepsPartOfTheBonus) {
	// 50: срез 25..50% прибавки (бросок), удар 100 + прибавка 50..75.
	const auto victim = MakeVictim(10000, 50);
	for (int i = 0; i < 50; ++i) {
		const int dam = CritHitDamage(victim.get(), 100);
		EXPECT_GE(dam, 150);
		EXPECT_LE(dam, 175);
	}
}

} // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
