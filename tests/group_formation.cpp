#include "gameplay/fight/group_formation.h"

#include <gtest/gtest.h>

using group_formation::AssignCover;
using group_formation::CalcChance;
using group_formation::CalcDefence;
using group_formation::CalcLeaderBonus;
using group_formation::Member;
using group_formation::kNoCover;

namespace {

// Сила "держать строй" дружинника (умение/2 + ловкость/2 + надбавка способности) на пределе
// "спасти" 80 + 5 * перевоплощения: 10, 35 и 99 перевоплощений.
constexpr double kGuardRemort10 = 101.0;
constexpr double kGuardRemort35 = 202.0;
constexpr double kGuardRemort99 = 402.0;
// Сила "десяцкого": лидерство около 100, 264 (хватает на группу из двадцати) и на пределе 99
// перевоплощений.
constexpr double kWeakLeader = 80.0;
constexpr double kMiddleLeader = 177.0;
constexpr double kHighLeader = 362.0;
// Итоговая реакция: Люцифер 97940 (50 уровень, ловкость 96, -300 в мире) и моб 50 уровня с
// ловкостью 50 и всеми спасбросками -400.
constexpr int kLuciferReflex = -358;
constexpr int kMinus400Reflex = -439;

Member Skirmisher(bool is_guard, int rescue, int max_hp = 1000) {
	Member member;
	member.in_formation = true;
	member.is_guard = is_guard;
	member.rescue = rescue;
	member.max_hp = max_hp;
	return member;
}

Member Behind(int max_hp) {
	Member member;
	member.max_hp = max_hp;
	return member;
}

} // namespace

TEST(GroupFormation, DefenceIgnoresSavingSign) {
	EXPECT_DOUBLE_EQ(179.0, CalcDefence(kLuciferReflex));
	EXPECT_DOUBLE_EQ(179.0, CalcDefence(-kLuciferReflex));
	EXPECT_DOUBLE_EQ(0.0, CalcDefence(0));
}

TEST(GroupFormation, SkillCurveHasKneeAt200) {
	EXPECT_DOUBLE_EQ(200.0, group_formation::ApplySkillCurve(200.0));
	EXPECT_DOUBLE_EQ(26.75, group_formation::ApplySkillCurve(kGuardRemort10));
	EXPECT_NEAR(260.6, group_formation::ApplySkillCurve(kGuardRemort99), 1e-9);
}

TEST(GroupFormation, GuardChanceOnLucifer) {
	const double defence = CalcDefence(kLuciferReflex);
	EXPECT_EQ(20, CalcChance(kGuardRemort10, defence, 0.0));
	EXPECT_EQ(54, CalcChance(kGuardRemort35, defence, 0.0));
	EXPECT_EQ(66, CalcChance(kGuardRemort99, defence, 0.0));
}

TEST(GroupFormation, GuardChanceOnMinus400Mob) {
	const double defence = CalcDefence(kMinus400Reflex);
	EXPECT_EQ(11, CalcChance(kGuardRemort10, defence, 0.0));
	EXPECT_EQ(46, CalcChance(kGuardRemort35, defence, 0.0));
	EXPECT_EQ(58, CalcChance(kGuardRemort99, defence, 0.0));
}

TEST(GroupFormation, LeaderGivesSmallShift) {
	EXPECT_NEAR(-2.4, CalcLeaderBonus(kWeakLeader), 0.05);
	EXPECT_NEAR(4.4, CalcLeaderBonus(kMiddleLeader), 0.05);
	EXPECT_NEAR(7.9, CalcLeaderBonus(kHighLeader), 0.05);

	const double defence = CalcDefence(kLuciferReflex);
	EXPECT_EQ(52, CalcChance(kGuardRemort35, defence, CalcLeaderBonus(kWeakLeader)));
	EXPECT_EQ(62, CalcChance(kGuardRemort35, defence, CalcLeaderBonus(kHighLeader)));
}

TEST(GroupFormation, ChanceStaysWithinLimits) {
	EXPECT_EQ(group_formation::kMaxChance, CalcChance(10000.0, 0.0, 10.0));
	EXPECT_EQ(group_formation::kMinChance, CalcChance(0.0, 1000.0, -10.0));
}

TEST(GroupFormation, PyramidFillsGuardsFirstThenOthers) {
	std::vector<Member> members;
	members.push_back(Skirmisher(false, 900));	// 0: богатырь с лучшим "спасти" -- все равно после дружинников
	members.push_back(Skirmisher(true, 300));	// 1: второй дружинник
	members.push_back(Skirmisher(true, 500));	// 2: первый дружинник
	for (int hp = 100; hp <= 1300; hp += 100) {
		members.push_back(Behind(hp));			// 3..15: тринадцать за спиной, хрупкие раньше
	}
	const auto cover = AssignCover(members);

	for (int i = 3; i <= 8; ++i) {
		EXPECT_EQ(2, cover[i]) << i;
	}
	for (int i = 9; i <= 14; ++i) {
		EXPECT_EQ(1, cover[i]) << i;
	}
	EXPECT_EQ(0, cover[15]);
	EXPECT_EQ(kNoCover, cover[0]);
	EXPECT_EQ(kNoCover, cover[1]);
	EXPECT_EQ(kNoCover, cover[2]);
}

TEST(GroupFormation, ShortageLeavesSturdiestUncovered) {
	std::vector<Member> members;
	members.push_back(Skirmisher(true, 400));
	for (int hp = 100; hp <= 1000; hp += 100) {
		members.push_back(Behind(hp));
	}
	const auto cover = AssignCover(members);

	for (int i = 1; i <= 6; ++i) {
		EXPECT_EQ(0, cover[i]) << i;
	}
	for (int i = 7; i <= 10; ++i) {
		EXPECT_EQ(kNoCover, cover[i]) << i;
	}
}

TEST(GroupFormation, NonGuardCoversThree) {
	std::vector<Member> members;
	members.push_back(Skirmisher(false, 400));
	for (int hp = 100; hp <= 500; hp += 100) {
		members.push_back(Behind(hp));
	}
	const auto cover = AssignCover(members);

	EXPECT_EQ(0, cover[1]);
	EXPECT_EQ(0, cover[2]);
	EXPECT_EQ(0, cover[3]);
	EXPECT_EQ(kNoCover, cover[4]);
	EXPECT_EQ(kNoCover, cover[5]);
}

TEST(GroupFormation, ProtectedAndAnimalsTakeNoPlace) {
	std::vector<Member> members;
	members.push_back(Skirmisher(false, 400));
	Member protectee = Behind(50);
	protectee.personally_protected = true;
	members.push_back(protectee);
	Member horse = Behind(60);
	horse.excluded = true;
	members.push_back(horse);
	members.push_back(Behind(100));
	members.push_back(Behind(200));
	members.push_back(Behind(300));
	const auto cover = AssignCover(members);

	EXPECT_EQ(kNoCover, cover[1]);
	EXPECT_EQ(kNoCover, cover[2]);
	EXPECT_EQ(0, cover[3]);
	EXPECT_EQ(0, cover[4]);
	EXPECT_EQ(0, cover[5]);
}

TEST(GroupFormation, EqualRescueSturdierGoesFirst) {
	std::vector<Member> members;
	members.push_back(Skirmisher(true, 400, 2000));
	members.push_back(Skirmisher(true, 400, 3000));
	members.push_back(Behind(100));
	const auto cover = AssignCover(members);

	EXPECT_EQ(1, cover[2]);
}

TEST(GroupFormation, EveryoneInFormationCoversNobody) {
	std::vector<Member> members;
	members.push_back(Skirmisher(true, 400));
	members.push_back(Skirmisher(false, 300));
	const auto cover = AssignCover(members);

	EXPECT_EQ(kNoCover, cover[0]);
	EXPECT_EQ(kNoCover, cover[1]);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
