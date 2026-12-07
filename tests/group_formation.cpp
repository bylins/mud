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

// Ловит только строевик, у которого в хватке есть место под этого моба.
TEST(GroupFormation, CatchOnlyWithFreeGrip) {
	std::vector<Member> members{Behind(), Skirmisher(false), Skirmisher(true)};
	members[2].takes_grip = false;
	const auto formation = Summarize(members);
	EXPECT_EQ(9, formation.capacity);
	EXPECT_EQ(3, group_formation::CalcCatchCapacity(members, formation));
	for (int roll = 1; roll <= 3; ++roll) {
		EXPECT_EQ(1, PickSkirmisher(members, formation, roll)) << roll;
	}
	members[1].takes_grip = false;
	EXPECT_EQ(0, group_formation::CalcCatchCapacity(members, formation));
	EXPECT_EQ(-1, PickSkirmisher(members, formation, 1));
}

// ---- Хватка ----

using group_formation::AssignGrip;
using group_formation::CalcGripCapacity;
using group_formation::ChooseSwitchOptions;
using group_formation::ESwitchStep;
using group_formation::GripHolder;
using group_formation::SwitchCandidate;

namespace {

GripHolder InLine(bool is_guard) {
	GripHolder holder;
	holder.in_formation = true;
	holder.is_guard = is_guard;
	return holder;
}

SwitchCandidate Candidate(bool caster, int attackers, bool takes_grip = false) {
	SwitchCandidate candidate;
	candidate.caster = caster;
	candidate.weight = caster ? group_formation::kCasterSwitchWeight : group_formation::kGuardSwitchWeight;
	candidate.attackers = attackers;
	candidate.takes_grip = takes_grip;
	return candidate;
}

} // namespace

TEST(FormationGrip, Capacity) {
	EXPECT_EQ(4, CalcGripCapacity(InLine(true)));
	EXPECT_EQ(2, CalcGripCapacity(InLine(false)));
	EXPECT_EQ(1, CalcGripCapacity(GripHolder{}));
	GripHolder knocked = InLine(true);
	knocked.able = false;
	EXPECT_EQ(0, CalcGripCapacity(knocked));
	GripHolder stunned_outside;
	stunned_outside.able = false;
	EXPECT_EQ(0, CalcGripCapacity(stunned_outside));
}

TEST(FormationGrip, Weight) {
	EXPECT_EQ(1, group_formation::CalcGripWeight(false, false));
	EXPECT_EQ(2, group_formation::CalcGripWeight(false, true));
	EXPECT_EQ(3, group_formation::CalcGripWeight(true, false));
	EXPECT_EQ(3, group_formation::CalcGripWeight(true, true));
}

// Дружинник держит четверых, кто дерется дольше; пятый и шестой лишние.
TEST(FormationGrip, GuardHoldsFourOldest) {
	const std::vector<int> weights{1, 1, 1, 1, 1, 1};
	const auto held = AssignGrip(weights, InLine(true));
	EXPECT_EQ((std::vector<bool>{true, true, true, true, false, false}), held);
	EXPECT_EQ(4, group_formation::CalcGripUsed(weights, held));
}

// Тяжелые: два "танка" занимают всю хватку дружинника; босс и "танк" не влезают вдвоем,
// но обычный моб после них еще влезает в оставшееся место.
TEST(FormationGrip, HeavyMobsTakeMorePlaces) {
	EXPECT_EQ((std::vector<bool>{true, true, false}), AssignGrip({2, 2, 1}, InLine(true)));
	EXPECT_EQ((std::vector<bool>{true, false, true}), AssignGrip({3, 2, 1}, InLine(true)));
	// Витязь (2 места) босса не держит вовсе, а двоих обычных -- да.
	EXPECT_EQ((std::vector<bool>{false, true, true}), AssignGrip({3, 1, 1}, InLine(false)));
}

// Вне строя боец держит ровно одного -- самого давнего, любого веса.
TEST(FormationGrip, OutsideLineHoldsOneOfAnyWeight) {
	EXPECT_EQ((std::vector<bool>{true, false}), AssignGrip({3, 1}, GripHolder{}));
	EXPECT_EQ((std::vector<bool>{true}), AssignGrip({2}, GripHolder{}));
	EXPECT_TRUE(AssignGrip({}, GripHolder{}).empty());
	GripHolder down;
	down.able = false;
	EXPECT_EQ((std::vector<bool>{false, false}), AssignGrip({1, 1}, down));
}

TEST(FormationGrip, HeldSwitchChanceByIntelligence) {
	EXPECT_EQ(10, group_formation::CalcHeldSwitchChance(5));
	EXPECT_EQ(15, group_formation::CalcHeldSwitchChance(10));
	EXPECT_EQ(15, group_formation::CalcHeldSwitchChance(29));
	EXPECT_EQ(20, group_formation::CalcHeldSwitchChance(30));
	EXPECT_EQ(25, group_formation::CalcHeldSwitchChance(40));
	EXPECT_EQ(25, group_formation::CalcHeldSwitchChance(100));
}

// Давка: 15% упустить за каждого моба на держащем сверх первого, после броска строя.
TEST(FormationGrip, HolderRollWeakensWithLoad) {
	EXPECT_EQ(0, group_formation::CalcGripLoadPenalty(0));
	EXPECT_EQ(0, group_formation::CalcGripLoadPenalty(1));
	EXPECT_EQ(45, group_formation::CalcGripLoadPenalty(4));
	EXPECT_EQ(100, group_formation::CalcGripLoadPenalty(20));
	EXPECT_TRUE(group_formation::HoldsUnderLoad(1, 1));
	EXPECT_FALSE(group_formation::HoldsUnderLoad(3, 30));
	EXPECT_TRUE(group_formation::HoldsUnderLoad(3, 31));
}

// Давка проходит мимо потолка 95%: дружинник (сила 202) против реакции гаутов (-189) с пятью в
// строю упирается в 95, и только давка отличает одного моба на нем от четырех.
TEST(FormationGrip, HolderKeepChanceBelowCap) {
	const int defence = abilities::chance::CalcDefence(-189);
	const int chance = abilities::chance::CalcChance(202.0, defence, group_formation::CalcFormationBonus(5));
	ASSERT_EQ(95, chance);
	EXPECT_NEAR(95.0, group_formation::CalcHolderKeepChance(chance, 1), 0.01);
	EXPECT_NEAR(80.75, group_formation::CalcHolderKeepChance(chance, 2), 0.01);
	EXPECT_NEAR(66.5, group_formation::CalcHolderKeepChance(chance, 3), 0.01);
	EXPECT_NEAR(52.25, group_formation::CalcHolderKeepChance(chance, 4), 0.01);
}

// Шаг 1: на бойцов, которых никто не бьет, с весом по классу; свободный кастер ждет, пока есть
// свободный боец.
TEST(FormationGrip, UnattackedFighterFirstWeightedByClass) {
	SwitchCandidate ranger = Candidate(false, 0);
	ranger.weight = group_formation::CalcSwitchWeight(ECharClass::kRanger);
	const std::vector<SwitchCandidate> candidates{Candidate(false, 0), Candidate(true, 0), ranger};
	const auto options = ChooseSwitchOptions(candidates, 5, false);
	EXPECT_EQ(ESwitchStep::kUnattacked, options.step);
	EXPECT_EQ((std::vector<int>{0, 2}), options.candidates);
	EXPECT_EQ((std::vector<int>{16, 14}), options.weights);
	EXPECT_EQ(0, options.Pick(16));
	EXPECT_EQ(2, options.Pick(17));
}

// Кастер -- цель, только если нет бойца, которого никто не бьет. Идет он к кастеру раньше, чем к
// строевику с местом: так строй успевает его перехватить (ловит только тот, у кого есть место).
TEST(FormationGrip, CasterOnlyWhenNoFreeFighter) {
	const std::vector<SwitchCandidate> free_fighter{Candidate(true, 0), Candidate(false, 0)};
	EXPECT_EQ(ESwitchStep::kUnattacked, ChooseSwitchOptions(free_fighter, 5, true).step);
	const std::vector<SwitchCandidate> fighters_busy{Candidate(true, 0), Candidate(false, 1, true), Candidate(true, 0)};
	const auto options = ChooseSwitchOptions(fighters_busy, 5, true);
	EXPECT_EQ(ESwitchStep::kUnattackedCaster, options.step);
	EXPECT_EQ((std::vector<int>{0, 2}), options.candidates);
	EXPECT_EQ((std::vector<int>{10, 10}), options.weights);
	const std::vector<SwitchCandidate> casters_busy{Candidate(true, 1), Candidate(false, 1, true)};
	EXPECT_EQ(ESwitchStep::kFreeGrip, ChooseSwitchOptions(casters_busy, 5, true).step);
}

// Прорыв: 5% в раунд, на любого другого из группы с весом по классу -- и на занятых, и на кастеров.
TEST(FormationGrip, Breakthrough) {
	EXPECT_TRUE(group_formation::IsBreakthrough(1));
	EXPECT_TRUE(group_formation::IsBreakthrough(5));
	EXPECT_FALSE(group_formation::IsBreakthrough(6));
	const std::vector<SwitchCandidate> candidates{Candidate(true, 3), Candidate(false, 4)};
	const auto options = group_formation::ChooseBreakthroughOptions(candidates);
	EXPECT_EQ(ESwitchStep::kBreakthrough, options.step);
	EXPECT_EQ((std::vector<int>{0, 1}), options.candidates);
	EXPECT_EQ((std::vector<int>{10, 16}), options.weights);
	EXPECT_EQ(ESwitchStep::kStay, group_formation::ChooseBreakthroughOptions({}).step);
}

// Малая группа (до 12 своих в клетке): каждый в строю держит на место больше; вне строя -- нет.
TEST(FormationGrip, SmallGroupHoldsOneMore) {
	GripHolder guard = InLine(true);
	guard.small_group = true;
	EXPECT_EQ(5, CalcGripCapacity(guard));
	GripHolder other = InLine(false);
	other.small_group = true;
	EXPECT_EQ(3, CalcGripCapacity(other));
	GripHolder outside;
	outside.small_group = true;
	EXPECT_EQ(1, CalcGripCapacity(outside));
}

// Богатырь и витязь держат босса, только если он у них первый и больше они никого не держат.
TEST(FormationGrip, WarriorHoldsBossAlone) {
	GripHolder paladine = InLine(false);
	paladine.holds_boss_alone = true;
	EXPECT_EQ((std::vector<bool>{true, false, false}), AssignGrip({3, 1, 1}, paladine));
	EXPECT_EQ((std::vector<bool>{true, true, false}), AssignGrip({1, 1, 3}, paladine));
	// Охотник и кузнец босса не держат.
	EXPECT_EQ((std::vector<bool>{false, true, true}), AssignGrip({3, 1, 1}, InLine(false)));
}

TEST(FormationGrip, SwitchWeightByClass) {
	using group_formation::CalcSwitchWeight;
	EXPECT_EQ(16, CalcSwitchWeight(ECharClass::kGuard));
	EXPECT_EQ(15, CalcSwitchWeight(ECharClass::kWarrior));
	EXPECT_EQ(15, CalcSwitchWeight(ECharClass::kPaladine));
	EXPECT_EQ(14, CalcSwitchWeight(ECharClass::kRanger));
	EXPECT_EQ(14, CalcSwitchWeight(ECharClass::kVigilant));
	for (const auto cls : {ECharClass::kAssasine, ECharClass::kThief, ECharClass::kMerchant, ECharClass::kMagus}) {
		EXPECT_EQ(12, CalcSwitchWeight(cls)) << static_cast<int>(cls);
	}
	for (const auto cls : {ECharClass::kSorcerer, ECharClass::kConjurer, ECharClass::kWizard,
						   ECharClass::kCharmer, ECharClass::kNecromancer}) {
		EXPECT_EQ(10, CalcSwitchWeight(cls)) << static_cast<int>(cls);
	}
}

// Волхв -- кастер: на свободного идут с весом 1,2, но на шаг "лишнего" к нему не идут.
TEST(FormationGrip, MagusSkipsOverflowStep) {
	SwitchCandidate magus = Candidate(true, 0);
	magus.weight = group_formation::CalcSwitchWeight(ECharClass::kMagus);
	const auto free = ChooseSwitchOptions({magus, Candidate(true, 0)}, 5, false);
	EXPECT_EQ((std::vector<int>{12, 10}), free.weights);
	magus.attackers = 1;
	EXPECT_EQ(ESwitchStep::kStay, ChooseSwitchOptions({magus}, 5, false).step);
}

// Шаг 2: всех бьют -- на строевика со свободным местом, поровну.
TEST(FormationGrip, ThenSkirmisherWithFreeGrip) {
	const std::vector<SwitchCandidate> candidates{Candidate(true, 1), Candidate(false, 1, true), Candidate(false, 3)};
	const auto options = ChooseSwitchOptions(candidates, 5, true);
	EXPECT_EQ(ESwitchStep::kFreeGrip, options.step);
	EXPECT_EQ((std::vector<int>{1}), options.candidates);
}

// Шаг 3 только для лишнего: на бойца, на котором хотя бы на два моба меньше; кастер -- никогда.
TEST(FormationGrip, OverflowGoesToLessCrowdedFighterOnly) {
	const std::vector<SwitchCandidate> candidates{Candidate(true, 1), Candidate(false, 2), Candidate(false, 4)};
	const auto options = ChooseSwitchOptions(candidates, 5, false);
	EXPECT_EQ(ESwitchStep::kLessCrowded, options.step);
	EXPECT_EQ((std::vector<int>{1}), options.candidates);

	// Удержанному шаг "лишнего" не положен.
	EXPECT_EQ(ESwitchStep::kStay, ChooseSwitchOptions(candidates, 5, true).step);
	// Разница в одного моба -- не повод переходить: так лишние не мечутся между равными.
	EXPECT_EQ(ESwitchStep::kStay, ChooseSwitchOptions({Candidate(false, 4)}, 5, false).step);
}

// Моб без цели не остается: если уйти некуда, выбор пуст и моб бьет прежнюю цель.
TEST(FormationGrip, NowhereToGoMeansStay) {
	const auto alone = ChooseSwitchOptions({}, 9, false);
	EXPECT_EQ(ESwitchStep::kStay, alone.step);
	EXPECT_TRUE(alone.candidates.empty());
	EXPECT_EQ(0, alone.TotalWeight());
	EXPECT_EQ(-1, alone.Pick(1));
	const auto only_casters = ChooseSwitchOptions({Candidate(true, 1), Candidate(true, 2)}, 9, false);
	EXPECT_EQ(ESwitchStep::kStay, only_casters.step);
}

// Моб с флагом "игнорирует строй" (и чармис) в хватку не попадает: мест не занимает, не удерживается.
TEST(FormationGrip, IgnoresFormationStaysOutOfGrip) {
	EXPECT_TRUE(group_formation::TakesPartInGrip(false, false));
	EXPECT_FALSE(group_formation::TakesPartInGrip(false, true));
	EXPECT_FALSE(group_formation::TakesPartInGrip(true, false));
	// Босс с флагом и четверо обычных на дружиннике: в хватку идут только обычные, все четверо удержаны.
	struct Mob {
		int weight;
		bool ignores_formation;
	};
	const std::vector<Mob> on_guard{{3, true}, {1, false}, {1, false}, {1, false}, {1, false}};
	std::vector<int> weights;
	for (const auto &mob : on_guard) {
		if (group_formation::TakesPartInGrip(false, mob.ignores_formation)) {
			weights.push_back(mob.weight);
		}
	}
	EXPECT_EQ((std::vector<bool>{true, true, true, true}), AssignGrip(weights, InLine(true)));
}

// Вариант А: умного удержанного моба ведет прежняя смена цели; лишних и неумных -- хватка.
TEST(FormationGrip, SmartHeldMobUsesClassicSwitch) {
	EXPECT_TRUE(group_formation::UsesClassicSwitch(30, true));
	EXPECT_TRUE(group_formation::UsesClassicSwitch(50, true));
	EXPECT_FALSE(group_formation::UsesClassicSwitch(29, true));
	EXPECT_FALSE(group_formation::UsesClassicSwitch(50, false));
	EXPECT_FALSE(group_formation::UsesClassicSwitch(10, false));
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
