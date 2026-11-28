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
