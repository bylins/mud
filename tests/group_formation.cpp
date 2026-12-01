#include "gameplay/fight/group_formation.h"
#include "gameplay/abilities/ability_chance.h"

#include <gtest/gtest.h>

using group_formation::CalcCoverage;
using group_formation::CalcLeaderBonus;
using group_formation::Member;
using group_formation::PickSkirmisher;
using group_formation::Summarize;

namespace {

// Сила "десяцкого": лидерство около 100, 264 (хватает на группу из двадцати) и на пределе 99
// перевоплощений.
constexpr double kWeakLeader = 80.0;
constexpr double kMiddleLeader = 177.0;
constexpr double kHighLeader = 362.0;

Member Skirmisher(bool is_guard) {
	Member member;
	member.in_formation = true;
	member.is_guard = is_guard;
	return member;
}

Member Behind() {
	return Member{};
}

// Группа из двадцати: guards дружинников и others прочих строевиков, остальные за спиной.
std::vector<Member> GroupOf20(int guards, int others) {
	std::vector<Member> members;
	for (int i = 0; i < guards; ++i) {
		members.push_back(Skirmisher(true));
	}
	for (int i = 0; i < others; ++i) {
		members.push_back(Skirmisher(false));
	}
	while (members.size() < 20) {
		members.push_back(Behind());
	}
	return members;
}

} // namespace

TEST(GroupFormation, LeaderGivesSmallShift) {
	EXPECT_NEAR(-2.4, CalcLeaderBonus(kWeakLeader), 0.05);
	EXPECT_NEAR(4.4, CalcLeaderBonus(kMiddleLeader), 0.05);
	EXPECT_NEAR(7.9, CalcLeaderBonus(kHighLeader), 0.05);

	const int defence = abilities::chance::CalcDefence(-358);
	EXPECT_EQ(52, abilities::chance::CalcChance(202.0, defence, CalcLeaderBonus(kWeakLeader)));
	EXPECT_EQ(62, abilities::chance::CalcChance(202.0, defence, CalcLeaderBonus(kHighLeader)));
}

// Один дружинник группу из двадцати не закрывает, второй и полутанки поднимают покрытие.
TEST(GroupFormation, CoverageGrowsWithFormation) {
	EXPECT_EQ(31, CalcCoverage(Summarize(GroupOf20(1, 0))));
	EXPECT_EQ(66, CalcCoverage(Summarize(GroupOf20(2, 0))));
	EXPECT_EQ(100, CalcCoverage(Summarize(GroupOf20(2, 3))));
	EXPECT_EQ(33, CalcCoverage(Summarize(GroupOf20(0, 2))));
}

// Надбавка строя растет с числом строевиков в клетке: +15 одному и +9 за каждого следующего.
TEST(GroupFormation, FormationBonusGrowsWithLine) {
	EXPECT_DOUBLE_EQ(0.0, group_formation::CalcFormationBonus(0));
	EXPECT_DOUBLE_EQ(15.0, group_formation::CalcFormationBonus(1));
	EXPECT_DOUBLE_EQ(24.0, group_formation::CalcFormationBonus(2));
	EXPECT_DOUBLE_EQ(42.0, group_formation::CalcFormationBonus(4));
}

// Одинокий строевик против сильного моба (реакция -239, защита 119): дружинник на 35, 70 и 99
// перевоплощениях (сила 202, 326, 402) и богатырь на 35 (194). На обычном мобе (защита 19) у 99
// перевоплощений потолок, на сильном -- нет.
TEST(GroupFormation, SingleSkirmisherRoll) {
	const int strong = abilities::chance::CalcDefence(-239);
	const double bonus = group_formation::CalcFormationBonus(1);
	EXPECT_EQ(81, abilities::chance::CalcChance(202.0, strong, bonus));
	EXPECT_EQ(89, abilities::chance::CalcChance(326.0, strong, bonus));
	EXPECT_EQ(93, abilities::chance::CalcChance(402.0, strong, bonus));
	EXPECT_EQ(79, abilities::chance::CalcChance(194.0, strong, bonus));
	EXPECT_EQ(abilities::chance::kMaxChance, abilities::chance::CalcChance(402.0, abilities::chance::CalcDefence(-39), bonus));
}

// Полный строй на Люцифере (реакция -358, защита 179): дружинники 70 и 30 перевоплощений (сила
// 326 и 181) и два витязя по 30 (177), лидер 70 перевоплощений с лидерством на пределе (сила 290).
// С лидером все четверо бросают потолок 95%, без лидера самый слабый -- 88%.
TEST(GroupFormation, FullLineOnLucifer) {
	const int lucifer = abilities::chance::CalcDefence(-358);
	const double line = group_formation::CalcFormationBonus(4);
	const double leader = CalcLeaderBonus(290.0);
	for (const double strength : {326.0, 181.0, 177.0}) {
		EXPECT_EQ(abilities::chance::kMaxChance, abilities::chance::CalcChance(strength, lucifer, line + leader)) << strength;
	}
	EXPECT_EQ(88, abilities::chance::CalcChance(177.0, lucifer, line));
	EXPECT_EQ(100, CalcCoverage(Summarize(GroupOf20(2, 2))));
}

// Покрытие одно на всех за спиной: в нем нет ни имени, ни запаса жизни.
TEST(GroupFormation, EveryoneBehindIsEqual) {
	const auto formation = Summarize(GroupOf20(1, 2));
	EXPECT_EQ(12, formation.capacity);
	EXPECT_EQ(17, formation.behind);
	EXPECT_EQ(70, CalcCoverage(formation));
}

TEST(GroupFormation, SkirmishersAndProtectedAreNotBehind) {
	EXPECT_FALSE(group_formation::IsBehind(Skirmisher(true)));
	Member protectee;
	protectee.personally_protected = true;
	EXPECT_FALSE(group_formation::IsBehind(protectee));
	Member horse;
	horse.excluded = true;
	EXPECT_FALSE(group_formation::IsBehind(horse));
	EXPECT_TRUE(group_formation::IsBehind(Behind()));
}

// Прикрытый "прикрыть" не занимает строй: богатырь в строю закрывает свои 3 и его сверху.
TEST(GroupFormation, ProtecteeFreesCapacity) {
	std::vector<Member> members{Skirmisher(false), Behind(), Behind(), Behind(), Behind()};
	EXPECT_EQ(75, CalcCoverage(Summarize(members)));
	members[4].personally_protected = true;
	EXPECT_EQ(100, CalcCoverage(Summarize(members)));
}

TEST(GroupFormation, EveryoneInFormationCoversNobody) {
	std::vector<Member> members{Skirmisher(true), Skirmisher(false)};
	EXPECT_EQ(0, CalcCoverage(Summarize(members)));
}

TEST(GroupFormation, NoFormationCoversNobody) {
	std::vector<Member> members{Behind(), Behind()};
	EXPECT_EQ(0, CalcCoverage(Summarize(members)));
}

// Принимает удар строевик с весом по емкости: дружинник вдвое чаще прочего.
TEST(GroupFormation, PickIsWeightedByCapacity) {
	std::vector<Member> members{Behind(), Skirmisher(false), Skirmisher(true)};
	const auto formation = Summarize(members);
	ASSERT_EQ(9, formation.capacity);
	for (int roll = 1; roll <= 3; ++roll) {
		EXPECT_EQ(1, PickSkirmisher(members, formation, roll)) << roll;
	}
	for (int roll = 4; roll <= 9; ++roll) {
		EXPECT_EQ(2, PickSkirmisher(members, formation, roll)) << roll;
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
