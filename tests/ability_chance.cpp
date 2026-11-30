#include "gameplay/abilities/ability_chance.h"

#include <gtest/gtest.h>

using abilities::chance::ApplySkillCurve;
using abilities::chance::CalcChance;
using abilities::chance::CalcDefence;

namespace {

// Сила "держать строй" дружинника (умение/2 + ловкость/2 + надбавка способности) на пределе
// "спасти" 80 + 5 * перевоплощения: 10, 35 и 99 перевоплощений.
constexpr double kGuardRemort10 = 101.0;
constexpr double kGuardRemort35 = 202.0;
constexpr double kGuardRemort99 = 402.0;
// Итоговая реакция: Люцифер 97940 (50 уровень, ловкость 96, -300 в мире) и моб 50 уровня с
// ловкостью 50 и всеми спасбросками -400.
constexpr int kLuciferReflex = -358;
constexpr int kMinus400Reflex = -439;

} // namespace

// Отрицательный спасбросок дает половину модуля, ноль и положительный -- нулевую защиту.
TEST(AbilityChance, DefenceIsHalfOfNegativeSaving) {
	EXPECT_EQ(179, CalcDefence(kLuciferReflex));
	EXPECT_EQ(100, CalcDefence(-200));
	EXPECT_EQ(0, CalcDefence(0));
	EXPECT_EQ(0, CalcDefence(100));
	EXPECT_EQ(0, CalcDefence(-kLuciferReflex));
	EXPECT_EQ(0, CalcDefence(400));
}

TEST(AbilityChance, SkillCurveHasKneeAt200) {
	EXPECT_DOUBLE_EQ(200.0, ApplySkillCurve(200.0));
	EXPECT_DOUBLE_EQ(26.75, ApplySkillCurve(kGuardRemort10));
	EXPECT_NEAR(260.6, ApplySkillCurve(kGuardRemort99), 1e-9);
}

TEST(AbilityChance, GuardOnLucifer) {
	const int defence = CalcDefence(kLuciferReflex);
	EXPECT_EQ(20, CalcChance(kGuardRemort10, defence, 0.0));
	EXPECT_EQ(54, CalcChance(kGuardRemort35, defence, 0.0));
	EXPECT_EQ(66, CalcChance(kGuardRemort99, defence, 0.0));
}

TEST(AbilityChance, GuardOnMinus400Mob) {
	const int defence = CalcDefence(kMinus400Reflex);
	EXPECT_EQ(12, CalcChance(kGuardRemort10, defence, 0.0));
	EXPECT_EQ(46, CalcChance(kGuardRemort35, defence, 0.0));
	EXPECT_EQ(58, CalcChance(kGuardRemort99, defence, 0.0));
}

// Сильный моб мешает сильнее слабого -- прежний max(0, спасбросок) давал наоборот.
TEST(AbilityChance, StrongerSaveResistsMore) {
	EXPECT_GT(CalcChance(kGuardRemort35, CalcDefence(-39), 0.0),
			  CalcChance(kGuardRemort35, CalcDefence(kLuciferReflex), 0.0));
}

// Порез (+110 к силе) против здоровья сильного моба (-328): слабый не в нуле, 99 перевоплощений
// не абсолют.
TEST(AbilityChance, CuttingStaysInRange) {
	const int defence = CalcDefence(-328);
	EXPECT_EQ(55, CalcChance(193.0, defence, 0.0));
	EXPECT_EQ(72, CalcChance(442.0, defence, 0.0));
}

TEST(AbilityChance, ChanceStaysWithinLimits) {
	EXPECT_EQ(abilities::chance::kMaxChance, CalcChance(10000.0, 0, 10.0));
	EXPECT_EQ(abilities::chance::kMinChance, CalcChance(0.0, 1000, -10.0));
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
