// Part of Bylins http://www.mud.ru
// Unit tests for ApplyMobParams: recalculating one mob by its mob classes (cfg/mob_classes.xml).

#include "gameplay/classes/recalc_mob_params_by_vnum.h"
#include "gameplay/classes/mob_autobalance.h"
#include "gameplay/classes/mob_classes_info.h"
#include "gameplay/classes/mob_cleaning_rules.h"
#include "gameplay/skills/skills_info.h"
#include "gameplay/affects/affect_data.h"
#include "engine/db/db.h"
#include "engine/entities/zone.h"
#include "gameplay/mechanics/saving.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/entities/mob_limits.h"
#include "engine/db/global_objects.h"
#include "gameplay/core/constants.h"
#include "gameplay/mechanics/dungeons.h"
#include "gameplay/mechanics/heal_efficiency.h"

#include <gtest/gtest.h>

namespace {

constexpr ZoneVnum kRegularZone = 100;
constexpr ZoneVnum kDungeonZone = 30001;

CharData::shared_ptr MakeMob() {
	auto mob = std::make_shared<CharData>();
	mob->SetNpcAttribute(true);
	mob->player_specials = player_special_data::s_for_mobiles;
	mob->set_rnum(-1);   // прототипа в памяти нет
	mob->SetFlag(EMobFlag::kNpc);
	mob->in_room = kNowhere;
	mob->set_level(10);
	return mob;
}

void LoadClasses(const char *path) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode data(path);
	loader.Reload(data);
}

} // namespace

// Прототип моба стоит в kNowhere (нулевая комната), и GetSkill туда заглядывает. В тестах мира нет,
// поэтому кладём на время теста пустую нулевую комнату и потом убираем.
class MobClassesRecalc : public ::testing::Test {
	std::size_t saved_world_size_ = world.size();

 protected:
	void SetUp() override {
		if (world.empty()) {
			world.push_back(new RoomData());
		}
	}

	void TearDown() override {
		while (world.size() > saved_world_size_) {
			delete world.back();
			world.pop_back();
		}
	}
};

// test_initial.xml has kBoss only. A mob without roles is recalculated as kTrash, and that class is not
// there, so the mob must stay exactly as it was. Before the fix it got a new level, lost its flags,
// skills and spells, got the worst possible saves and the kTrash role.
TEST_F(MobClassesRecalc, NoClassForAnyRole_MobUnchanged) {
	LoadClasses("data/mob_classes/test_initial.xml");
	ASSERT_FALSE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));

	auto mob = MakeMob();
	SetSave(mob.get(), ESaving::kCritical, 7);
	mob->SetFlag(EMobFlag::kNoBash);

	EXPECT_FALSE(ApplyMobParams(mob.get(), kRegularZone, 30, 10, 0));

	EXPECT_EQ(10, GetRealLevel(mob.get()));
	EXPECT_EQ(7, GetSave(mob.get(), ESaving::kCritical));
	EXPECT_TRUE(mob->IsFlagged(EMobFlag::kNoBash));
	EXPECT_FALSE(mob->get_role(RoleBit(EMobClass::kTrash)));
}

// In test_missing_sections.xml kBoss configures the will save only. The will save gets the class
// value; the other saves keep the mob's own modifiers instead of becoming the worst possible.
TEST_F(MobClassesRecalc, SavesNotInClass_KeepMobValues) {
	LoadClasses("data/mob_classes/test_missing_sections.xml");
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	SetSave(mob.get(), ESaving::kWill, 3);
	SetSave(mob.get(), ESaving::kCritical, 7);
	SetSave(mob.get(), ESaving::kStability, 8);
	SetSave(mob.get(), ESaving::kReflex, 9);

	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 10, 0));

	// The boss keeps level 30 and gets boss_add_remorts 10 on top of its 10 remorts; the will save is flat.
	EXPECT_EQ(30, GetRealLevel(mob.get()));
	EXPECT_EQ(20, mob->get_remort());
	EXPECT_EQ(21, CalcSaving(mob.get(), mob.get(), ESaving::kWill, false));
	EXPECT_EQ(7, GetSave(mob.get(), ESaving::kCritical));
	EXPECT_EQ(8, GetSave(mob.get(), ESaving::kStability));
	EXPECT_EQ(9, GetSave(mob.get(), ESaving::kReflex));
}

// test_over_limits.xml sets every value far outside the mob limits. The recalc must cut them to
// mob_limits.h, the same ranges OLC and the loaders use. Before the fix luck, initiative, cast
// success, hitroll and the damage percent were taken as is, the resists were cut to 95, and spell
// charges wrapped around in the ubyte (1000 -> 232).
TEST_F(MobClassesRecalc, ValuesOutOfLimits_Clamped) {
	LoadClasses("data/mob_classes/test_over_limits.xml");
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kTrash), true);

	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 10, 0));

	EXPECT_EQ(mob_limits::kBaseStat.max, mob->GetInbornStr());
	EXPECT_EQ(mob_limits::kResistance.max, GET_RESIST(mob, EResist::kFire));
	EXPECT_EQ(mob_limits::kSpecialResist.max, GET_MR(mob));
	EXPECT_EQ(mob_limits::kLuck.max, GET_LUCK(mob));
	EXPECT_EQ(mob_limits::kInitiative.min, GET_INITIATIVE(mob));
	EXPECT_EQ(mob_limits::kCastSuccess.max, GET_CAST_SUCCESS(mob));
	EXPECT_EQ(mob_limits::kHitroll.max, GET_HR(mob));
	EXPECT_EQ(mob_limits::kDamagePercent.max, mob->add_abils.percent_physdam_add);
	EXPECT_EQ(mob_limits::kSize.max, GET_SIZE(mob));
	EXPECT_EQ(mob_limits::kSpellCharges.max, GET_SPELL_MEM(mob, ESpell::kCureLight));
}

// A breathing mob with two roles: kBoss gives 10 dice, kTrash 5. The best of the roles is 10, cut
// once to 8. Before the fix the cut ran inside the role loop: kBoss set 10 and cut it to 8, kTrash
// lost to 8 and cut it again to 6. The dice size of 1 was cut to 0, leaving no melee damage at all.
TEST_F(MobClassesRecalc, BreathingMob_DiceCutOnce) {
	LoadClasses("data/mob_classes/test_breath_dice.xml");
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	mob->SetFlag(EMobFlag::kFireBreath);

	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));

	EXPECT_EQ(8, GET_NDD(mob));
	EXPECT_EQ(1, GET_SDD(mob));
}

// The same classes without breathing: no cut.
TEST_F(MobClassesRecalc, NotBreathingMob_DiceNotCut) {
	LoadClasses("data/mob_classes/test_breath_dice.xml");

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->set_role(RoleBit(EMobClass::kTrash), true);

	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));

	EXPECT_EQ(10, GET_NDD(mob));
	EXPECT_EQ(1, GET_SDD(mob));
}

// kBoss comes first and does not set luck; kTrash sets 50. The mob's own luck of 150 must not
// take part: the class value replaces it. Before the fix kBoss used up the "first pass", and kTrash's
// 50 then lost to the mob's own 150. Hitroll is set by both roles: the best one (20) wins. Damroll is
// set by neither and stays the mob's own.
TEST_F(MobClassesRecalc, MobOwnValue_NotInCompetition) {
	LoadClasses("data/mob_classes/test_role_order.xml");

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	GET_LUCK(mob) = 150;
	GET_HR(mob) = 100;
	GET_DR(mob) = 7;

	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));

	EXPECT_EQ(50, GET_LUCK(mob));
	EXPECT_EQ(20, GET_HR(mob));
	EXPECT_EQ(7, GET_DR(mob));
}

// A difficulty step adds remorts_per_dungeon_difficulty remorts (10 in the test file), not levels. The
// experience is counted by the player's level and those remorts: 10 + 10 * 24 + 10 * 5 + 2 * 10 = 320.
TEST_F(MobClassesRecalc, Difficulty_AddsRemorts) {
	LoadClasses("data/mob_classes/test_exp_difficulty.xml");

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kDungeonZone, 30, 0, 1));
	EXPECT_EQ(30, GetRealLevel(mob.get()));
	EXPECT_EQ(10, mob->get_remort());
	EXPECT_EQ(320, mob->get_exp());
}

// A negative difficulty takes remorts away, but not below zero. Player level 6, remorts 5, difficulty -1:
// remorts 0, experience 10 + 10 * 5 = 60 by the player's level; the mob itself gets the dungeon floor 15.
TEST_F(MobClassesRecalc, NegativeDifficulty_RemortsNotBelowZero) {
	LoadClasses("data/mob_classes/test_exp_difficulty.xml");

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kDungeonZone, 6, 5, -1));
	EXPECT_EQ(15, GetRealLevel(mob.get()));
	EXPECT_EQ(0, mob->get_remort());
	EXPECT_EQ(60, mob->get_exp());
}

// Remorts no longer add levels: the mob keeps its level and gets the remorts. Difficulty counts only in a
// dungeon: a regular zone has none, whatever was passed. The class experience (kExp) is applied only in a
// dungeon: a regular zone mob keeps the experience its zone gives.
TEST_F(MobClassesRecalc, Remorts_DifficultyAndExpOnlyInDungeon) {
	LoadClasses("data/mob_classes/test_exp_difficulty.xml");

	auto regular = MakeMob();
	regular->set_role(RoleBit(EMobClass::kTrash), true);
	regular->set_exp(123);
	EXPECT_TRUE(ApplyMobParams(regular.get(), kRegularZone, 30, 5, 1));
	EXPECT_EQ(30, GetRealLevel(regular.get()));
	EXPECT_EQ(5, regular->get_remort());
	EXPECT_EQ(123, regular->get_exp());

	auto dungeon = MakeMob();
	dungeon->set_role(RoleBit(EMobClass::kTrash), true);
	EXPECT_TRUE(ApplyMobParams(dungeon.get(), kDungeonZone, 30, 5, 1));
	// remorts 5 + 1 * 10; experience 10 + 10 * 24 + 10 * 5 + 2 * 15
	EXPECT_EQ(30, GetRealLevel(dungeon.get()));
	EXPECT_EQ(15, dungeon->get_remort());
	EXPECT_EQ(330, dungeon->get_exp());
}

// The parameter formula (test_formula.xml): luck base 10, +1 per low level and +4 per high level (above
// 25); a remort adds 0.5, plus 0.1 per low level and 0.2 per high level.
TEST_F(MobClassesRecalc, Formula_LowAndHighLevels_Remorts) {
	LoadClasses("data/mob_classes/test_formula.xml");

	const auto luck = [](int level, int remorts) {
		auto mob = MakeMob();
		mob->set_role(RoleBit(EMobClass::kTrash), true);
		EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, level, remorts, 0));
		return GET_LUCK(mob);
	};
	EXPECT_EQ(10, luck(1, 0));
	EXPECT_EQ(10 + 24, luck(25, 0));
	EXPECT_EQ(10 + 24 + 4 * 5, luck(30, 0));
	// 54 + 10 * (0.5 + 0.1 * 24 + 0.2 * 5)
	EXPECT_EQ(54 + 39, luck(30, 10));
	// 19 + 10 * (0.5 + 0.1 * 9)
	EXPECT_EQ(19 + 14, luck(10, 10));
	EXPECT_EQ(10 + 5, luck(1, 10));
}

// issue #4486: a class sets the mob's incoming heal efficiency, in percent. Below the 100% limit (low
// levels, where the formula goes negative) the mob heals like a player.
TEST_F(MobClassesRecalc, HealEfficiency_ByLevel) {
	LoadClasses("data/mob_classes/test_heal_efficiency.xml");

	const auto percent = [](int level) {
		auto mob = MakeMob();
		mob->set_role(RoleBit(EMobClass::kTrash), true);
		EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, level, 0, 0));
		return heal_efficiency::Percent(mob.get());
	};
	EXPECT_EQ(100, percent(1));
	EXPECT_EQ(100, percent(12));
	EXPECT_EQ(600, percent(25));
	EXPECT_EQ(1000, percent(30));
}

// In a regular zone the group is floor: a mob that heals better than its class keeps its own value. A
// dungeon sets exactly the table (and its mobs are at least level 15).
TEST_F(MobClassesRecalc, HealEfficiency_FloorInRegularZone_ExactInDungeon) {
	LoadClasses("data/mob_classes/test_heal_efficiency.xml");

	auto regular = MakeMob();
	regular->set_role(RoleBit(EMobClass::kTrash), true);
	regular->add_abils.heal_efficiency_add = 2000;
	EXPECT_TRUE(ApplyMobParams(regular.get(), kRegularZone, 25, 0, 0));
	EXPECT_EQ(2100, heal_efficiency::Percent(regular.get()));

	auto dungeon = MakeMob();
	dungeon->set_role(RoleBit(EMobClass::kTrash), true);
	dungeon->add_abils.heal_efficiency_add = 2000;
	EXPECT_TRUE(ApplyMobParams(dungeon.get(), kDungeonZone, 10, 0, 0));
	// -323.08 + 38.4615 * 14 = 215.4
	EXPECT_EQ(215, heal_efficiency::Percent(dungeon.get()));
}

// A class without <heal_efficiency> leaves the mob's own value alone.
TEST_F(MobClassesRecalc, HealEfficiency_ClassWithoutIt_MobKeepsOwn) {
	LoadClasses("data/mob_classes/test_heal_efficiency.xml");

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->add_abils.heal_efficiency_add = -30;
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(70, heal_efficiency::Percent(mob.get()));
}

// A half written in decimals rounds as written: 0.7 + 0.7 * 14 = 10.5 gives 11, although in binary the sum
// is 10.4999... A file converted from the old formula (base / 30 per level) hits such halves often.
TEST_F(MobClassesRecalc, Formula_DecimalHalfRoundsUp) {
	LoadClasses("data/mob_classes/test_formula.xml");

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 15, 0, 0));
	EXPECT_EQ(11, GET_HR(mob));
}

// The effective level of a mob is level + remorts * remort_weight_in_levels; abilities (backstab, kick,
// blink, dodge counts...) use it. A player keeps the real level: player formulas do not change.
TEST_F(MobClassesRecalc, EffectiveLevel_MobAddsRemorts_PlayerUnchanged) {
	LoadClasses("data/mob_classes/test_formula.xml");   // weight 1
	auto mob = MakeMob();
	mob->set_level(30);
	mob->set_remort(15);
	EXPECT_EQ(45, GetEffectiveLevel(mob.get()));

	auto player = std::make_shared<CharData>();
	player->set_level(20);
	player->set_remort(15);
	ASSERT_FALSE(player->IsNpc());
	EXPECT_EQ(GetRealLevel(player.get()), GetEffectiveLevel(player.get()));

	LoadClasses("data/mob_classes/test_updated.xml");   // weight 0.5: 30 + 7.5, rounded
	EXPECT_EQ(38, GetEffectiveLevel(mob.get()));
}

// A feat comes at an effective level (level + remorts * remort_weight_in_levels), here 40: level 30 with
// 10 remorts gets it, with 9 does not. A feat the mob had but the class gives only later is taken away
// in a dungeon; a regular zone takes nothing away, even in the exact mode.
TEST_F(MobClassesRecalc, Feat_ByEffectiveLevel) {
	LoadClasses("data/mob_classes/test_formula.xml");

	auto with = MakeMob();
	with->set_role(RoleBit(EMobClass::kTrash), true);
	EXPECT_TRUE(ApplyMobParams(with.get(), kRegularZone, 30, 10, 0));
	EXPECT_TRUE(with->HaveFeat(EFeat::kBerserker));

	auto without = MakeMob();
	without->set_role(RoleBit(EMobClass::kTrash), true);
	EXPECT_TRUE(ApplyMobParams(without.get(), kRegularZone, 30, 9, 0));
	EXPECT_FALSE(without->HaveFeat(EFeat::kBerserker));

	auto dungeon = MakeMob();
	dungeon->set_role(RoleBit(EMobClass::kTrash), true);
	dungeon->SetFeat(EFeat::kBerserker);
	EXPECT_TRUE(ApplyMobParams(dungeon.get(), kDungeonZone, 30, 9, 0));
	EXPECT_FALSE(dungeon->HaveFeat(EFeat::kBerserker));

	auto regular = MakeMob();
	regular->set_role(RoleBit(EMobClass::kTrash), true);
	regular->SetFeat(EFeat::kBerserker);
	EXPECT_TRUE(ApplyMobParams(regular.get(), kRegularZone, 30, 9, 0));
	EXPECT_TRUE(regular->HaveFeat(EFeat::kBerserker));
}

// kUndefined is the fallback class: a role without its own class is recalculated by it. A kTrash mob
// (no kTrash class) gets the fallback luck 77 instead of being skipped.
TEST_F(MobClassesRecalc, RoleWithoutClass_UsesFallbackClass) {
	LoadClasses("data/mob_classes/test_fallback_class.xml");
	ASSERT_FALSE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kDungeonZone, 30, 0, 0));
	EXPECT_EQ(77, GET_LUCK(mob));
}

// With several roles the fallback takes part like any class: kBoss gives luck 50 and hitroll 20,
// kTank falls back to kUndefined with luck 77. The best of each wins.
TEST_F(MobClassesRecalc, FallbackClass_CompetesWithOwnClasses) {
	LoadClasses("data/mob_classes/test_fallback_class.xml");

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->set_role(RoleBit(EMobClass::kTank), true);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kDungeonZone, 30, 0, 0));
	EXPECT_EQ(77, GET_LUCK(mob));
	EXPECT_EQ(20, GET_HR(mob));
}

// show mobclass finds kUndefined by name; an unknown name is "not found" (nullopt), not kUndefined.
TEST_F(MobClassesRecalc, FindMobClassByName_FindsFallbackClass) {
	LoadClasses("data/mob_classes/test_fallback_class.xml");
	auto god = MakeMob();

	const auto found = FindAvailableMobClassId(god.get(), "Undefined");
	ASSERT_TRUE(found);
	EXPECT_EQ(EMobClass::kUndefined, *found);
	EXPECT_FALSE(FindAvailableMobClassId(god.get(), "NoSuchClass"));
}

// Cleaning rules (<cleaning_rules> in mob_classes.xml) set and remove skills, so the skills table must be
// loaded: without it SetSkill does nothing.
class MobCleaningRules : public MobClassesRecalc {
 protected:
	void SetUp() override {
		MobClassesRecalc::SetUp();
		parser_wrapper::DataNode skills(std::string("cfg/skills.xml"));
		MUD::Skills().Reload(skills.Children("skill"));
		LoadClasses("data/mob_classes/test_cleaning_rules.xml");
	}

	static CharData::shared_ptr RecalcTrash(ZoneVnum zone_vnum) {
		auto mob = MakeMob();
		mob->set_role(RoleBit(EMobClass::kTrash), true);
		EXPECT_TRUE(ApplyMobParams(mob.get(), zone_vnum, 30, 0, 0));
		return mob;
	}
};

// Broken rules are skipped, the unknown section is ignored, the rest is read.
TEST_F(MobCleaningRules, Parse) {
	const auto &rules = mob_classes::GetCleaningRules();
	ASSERT_EQ(5u, rules.everywhere.size());
	ASSERT_EQ(1u, rules.dungeon.size());
	ASSERT_EQ(1u, rules.regular_zone.size());

	const auto &hold = rules.everywhere[1];
	EXPECT_EQ((std::vector<ESpell>{ESpell::kHold, ESpell::kMassHold}), hold.if_spells);
	EXPECT_EQ((std::vector<ESkill>{ESkill::kHammer, ESkill::kBash}), hold.remove_skills);
	EXPECT_EQ(10, rules.everywhere[3].cap_value);
}

// A file without <cleaning_rules> means no rules, also on reload.
TEST_F(MobCleaningRules, NoSection_NoRules) {
	LoadClasses("data/mob_classes/test_initial.xml");
	const auto &rules = mob_classes::GetCleaningRules();
	EXPECT_TRUE(rules.everywhere.empty());
	EXPECT_TRUE(rules.dungeon.empty());
	EXPECT_TRUE(rules.regular_zone.empty());
}

// The kTrash class gives skills and spells straight from the class, so before the fix none of the
// hardcoded rules fired for it: they lived in the branch for spells missing from the class.
TEST_F(MobCleaningRules, EverywhereRules_AppliedToClassSkillsAndSpells) {
	const auto mob = RecalcTrash(kRegularZone);

	EXPECT_EQ(0, GET_SPELL_MEM(mob.get(), ESpell::kPowerHold));
	EXPECT_EQ(5, GET_SPELL_MEM(mob.get(), ESpell::kHold));
	EXPECT_EQ(0, GetTrainedSkill(mob.get(), ESkill::kHammer));
	EXPECT_EQ(0, GetTrainedSkill(mob.get(), ESkill::kBash));
	EXPECT_EQ(5, GET_SPELL_MEM(mob.get(), ESpell::kGroupHeal));
	EXPECT_EQ(0, GET_SPELL_MEM(mob.get(), ESpell::kHeal));
	EXPECT_EQ(0, GET_SPELL_MEM(mob.get(), ESpell::kCureLight));
	EXPECT_EQ(10, GetTrainedSkill(mob.get(), ESkill::kPunctual));
	// if_skill and if_spell together: the mob has kKick but no kBlindness.
	EXPECT_EQ(50, GetTrainedSkill(mob.get(), ESkill::kKick));
	// The rule with the misspelled condition is skipped instead of firing unconditionally.
	EXPECT_EQ(50, GetTrainedSkill(mob.get(), ESkill::kPunch));
}

// The "has spells" flag follows the charges left after cleaning. kBoss gives only kPowerHold, which the
// rules remove; before the fix the flag stayed on for a mob without a single spell.
TEST_F(MobCleaningRules, HaveSpellFlag_FollowsChargesAfterCleaning) {
	EXPECT_TRUE(RecalcTrash(kRegularZone)->mob_specials.have_spell);

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->mob_specials.have_spell = true;
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(0, GET_SPELL_MEM(mob.get(), ESpell::kPowerHold));
	EXPECT_FALSE(mob->mob_specials.have_spell);
}

TEST_F(MobCleaningRules, ZoneSections) {
	const auto regular = RecalcTrash(kRegularZone);
	EXPECT_EQ(0, GET_SPELL_MEM(regular.get(), ESpell::kFireball));
	EXPECT_EQ(5, GET_SPELL_MEM(regular.get(), ESpell::kCureCritic));

	const auto dungeon = RecalcTrash(kDungeonZone);
	EXPECT_EQ(5, GET_SPELL_MEM(dungeon.get(), ESpell::kFireball));
	EXPECT_EQ(0, GET_SPELL_MEM(dungeon.get(), ESpell::kCureCritic));
}

// Arguments of the recalc (trigger field recalczone and command пересчитатьзону). atoi turned "abc"
// into 0 and "5x" into 5; now every argument must be a whole number.
TEST(RecalcZoneArgs, Parse) {
	std::string error;
	const auto args = ParseRecalcZoneArgs({"30001", " 5", "30 ", "-1"}, error);
	ASSERT_TRUE(args) << error;
	EXPECT_EQ(30001, args->zone_vnum);
	EXPECT_EQ(5, args->remorts);
	EXPECT_EQ(30, args->player_level);
	EXPECT_EQ(-1, args->difficulty);

	EXPECT_FALSE(ParseRecalcZoneArgs({"30001", "5", "30"}, error));
	EXPECT_FALSE(ParseRecalcZoneArgs({"abc", "5", "30", "1"}, error));
	EXPECT_NE(std::string::npos, error.find("abc"));
	EXPECT_FALSE(ParseRecalcZoneArgs({"30001", "5x", "30", "1"}, error));
	EXPECT_FALSE(ParseRecalcZoneArgs({"30001", "", "30", "1"}, error));
	EXPECT_FALSE(ParseRecalcZoneArgs({"30001", "-1", "30", "1"}, error));
	// Mob remorts go up to the players' limit, 150.
	EXPECT_TRUE(ParseRecalcZoneArgs({"30001", "150", "30", "1"}, error));
	EXPECT_FALSE(ParseRecalcZoneArgs({"30001", "151", "30", "1"}, error));
	EXPECT_FALSE(ParseRecalcZoneArgs({"30001", "5", "0", "1"}, error));
	EXPECT_FALSE(ParseRecalcZoneArgs({"30001", "5", "101", "1"}, error));
}

// A zone below the dungeons, or a zone that does not exist, is refused with a reason and not touched.
// The zone lookup needs a non-empty zone table, as in the game, so one regular zone is put there.
TEST(RecalcZoneArgs, RefusedZones) {
	const auto saved_size = zone_table.size();
	ZoneData zone;
	zone.vnum = 100;
	zone_table.push_back(std::move(zone));

	std::string error;
	EXPECT_FALSE(RecalcAndResetZone({100, 5, 30, 1}, error));
	EXPECT_NE(std::string::npos, error.find("данж"));
	error.clear();
	EXPECT_FALSE(RecalcAndResetZone({39999, 5, 30, 1}, error));
	EXPECT_NE(std::string::npos, error.find("39999"));

	zone_table.resize(saved_size);
}

// Zone autobalancing: a zone with the autobalance flag gets a balanced copy of each mob prototype,
// recalculated by the mob classes with the mob's remorts pulled into the zone's range. The prototype --
// the mob as the zone author wrote it -- never changes; loaded mobs copy the balanced one.
class MobAutobalance : public MobClassesRecalc {
	IndexData *saved_index_ = mob_index;
	CharData *saved_proto_ = mob_proto;
	MobRnum saved_top_ = top_of_mobt;
	std::size_t saved_zones_ = zone_table.size();
	std::vector<IndexData> index_{IndexData(10050)};
	std::unique_ptr<CharData[]> proto_{new CharData[1]};

 protected:
	ZoneData *zone_{nullptr};
	CharData &proto() { return proto_[0]; }
	ZoneRnum zone_rnum() const { return index_[0].zone; }

	void SetUp() override {
		MobClassesRecalc::SetUp();
		while (world.size() < 2) {
			world.push_back(new RoomData());
		}
		LoadClasses("data/mob_classes/test_autobalance.xml");

		ZoneData zone;
		zone.vnum = 100;
		zone.autobalance = true;
		zone.autobalance_remort_min = 5;
		zone.autobalance_remort_max = 10;
		zone_table.push_back(std::move(zone));
		zone_ = &zone_table.back();

		index_[0].zone = static_cast<int>(zone_table.size() - 1);
		mob_index = index_.data();
		mob_proto = proto_.get();
		top_of_mobt = 0;

		auto &p = proto();
		p.SetNpcAttribute(true);
		p.player_specials = player_special_data::s_for_mobiles;
		p.set_rnum(0);
		p.SetFlag(EMobFlag::kNpc);
		p.in_room = kNowhere;
		p.set_level(10);
		p.set_remort(0);
		p.set_role(RoleBit(EMobClass::kTrash), true);
		GET_LUCK(&p) = 3;
		mob_autobalance::RebuildAll();
	}

	void TearDown() override {
		// The balanced copies are global: drop this test's copy before the tables go back.
		zone_->autobalance = false;
		mob_autobalance::RebuildAll();
		mob_index = saved_index_;
		mob_proto = saved_proto_;
		top_of_mobt = saved_top_;
		zone_table.resize(saved_zones_);
		MobClassesRecalc::TearDown();
	}

	// What ReadMobile does: copy the balanced prototype if there is one, else the prototype.
	static CharData::shared_ptr Load() {
		const CharData *balanced = mob_autobalance::FindBalancedProto(0);
		auto mob = std::make_shared<CharData>(balanced ? *balanced : mob_proto[0]);
		mob->set_rnum(0);
		return mob;
	}
};

// Remorts 0 are pulled up to the zone minimum 5: luck 10 + 9 + 2 * 5 = 29. The prototype keeps
// the author's luck 3 and level 10.
TEST_F(MobAutobalance, BalancedCopy_PrototypeUntouched) {
	ASSERT_EQ(1u, mob_autobalance::Count());
	const CharData *balanced = mob_autobalance::FindBalancedProto(0);
	ASSERT_NE(nullptr, balanced);
	EXPECT_EQ(29, GET_LUCK(balanced));
	EXPECT_EQ(10, GET_SPELL_MEM(balanced, ESpell::kCureLight));

	EXPECT_EQ(3, GET_LUCK(&proto()));
	EXPECT_EQ(0, GET_SPELL_MEM(&proto(), ESpell::kCureLight));
	EXPECT_EQ(10, proto().GetLevel());
}

// A loaded mob copies the balanced values.
TEST_F(MobAutobalance, LoadedMob_CopiesBalanced) {
	const auto mob = Load();
	EXPECT_EQ(29, GET_LUCK(mob));
	EXPECT_EQ(10, GET_SPELL_MEM(mob.get(), ESpell::kCureLight));
	EXPECT_EQ(5, mob->get_remort());
}

// Remorts above the range are pulled down to the zone maximum 10: 10 + 9 + 2 * 10 = 39.
TEST_F(MobAutobalance, RemortsClampedToZoneRange) {
	proto().set_remort(30);
	mob_autobalance::RebuildMob(0);
	EXPECT_EQ(39, GET_LUCK(Load()));
}

// A zone without the flag has no balanced copies: its mobs load as they are.
TEST_F(MobAutobalance, ZoneWithoutFlag_MobAsIs) {
	zone_->autobalance = false;
	mob_autobalance::RebuildZone(zone_rnum());
	EXPECT_EQ(nullptr, mob_autobalance::FindBalancedProto(0));
	EXPECT_EQ(0u, mob_autobalance::Count());
	EXPECT_EQ(3, GET_LUCK(Load()));
}

// A regular zone keeps the author's level: the dungeon floor of 15 does not apply.
TEST_F(MobAutobalance, LowLevelMob_KeepsItsLevel) {
	proto().set_level(3);
	mob_autobalance::RebuildMob(0);
	EXPECT_EQ(3, GetRealLevel(Load().get()));
}

// The balanced copy follows the prototype only when rebuilt: a changed prototype (medit) is picked up
// by RebuildMob, and a changed zone range by RebuildZone.
TEST_F(MobAutobalance, Rebuild_PicksUpChanges) {
	proto().set_level(30);
	EXPECT_EQ(29, GET_LUCK(Load()));
	mob_autobalance::RebuildMob(0);
	EXPECT_EQ(10 + 29 + 2 * 5, GET_LUCK(Load()));

	zone_->autobalance_remort_min = 10;
	zone_->autobalance_remort_max = 10;
	mob_autobalance::RebuildZone(zone_rnum());
	EXPECT_EQ(10 + 29 + 2 * 10, GET_LUCK(Load()));
}

// Recalculating the affects resets a mob's add_abils from its prototype. For an autobalanced mob that is
// the balanced copy: the luck stays 29 instead of falling back to 3.
TEST_F(MobAutobalance, AffectTotal_KeepsBalancedValues) {
	const auto mob = Load();
	mob->in_room = 1;
	affect_total(mob.get());
	EXPECT_EQ(29, GET_LUCK(mob));
}

// Spell charges refill up to the balanced charges, not to the prototype's.
TEST_F(MobAutobalance, SpellRefill_UsesBalancedCharges) {
	const auto mob = Load();
	EXPECT_EQ(10, GET_SPELL_MEM(&mob_autobalance::GetProtoFor(mob.get()), ESpell::kCureLight));
}

// A boss always gets the top of the zone's range, whatever its own remorts, and boss_add_remorts 5 on top:
// remorts 15 at its own level 10, luck 10 + 9 + 2 * 15 = 49.
TEST_F(MobAutobalance, Boss_GetsMaxRemortsAndBossRemorts) {
	proto().set_role(RoleBit(EMobClass::kBoss), true);
	mob_autobalance::RebuildMob(0);
	auto mob = Load();
	EXPECT_EQ(10, GetRealLevel(mob.get()));
	EXPECT_EQ(15, mob->get_remort());
	EXPECT_EQ(49, GET_LUCK(mob));

	proto().set_remort(7);
	mob_autobalance::RebuildMob(0);
	EXPECT_EQ(49, GET_LUCK(Load()));
}

// The balanced copy is capped at level 30, the last mortal level: a level-45 prototype gets a level-30 copy,
// luck 10 + 29 + 2 * 5 = 49. The prototype keeps the author's level.
TEST_F(MobAutobalance, Level_CappedAt30) {
	proto().set_level(45);
	mob_autobalance::RebuildMob(0);
	const auto mob = Load();
	EXPECT_EQ(30, GetRealLevel(mob.get()));
	EXPECT_EQ(49, GET_LUCK(mob));
	EXPECT_EQ(45, proto().GetLevel());
}

// Remorts with the boss bonus are clamped to the mob limit, 150 like the players': 148 + 5 = 153 -> 150.
// The test file has a kTrash class only, so the boss is recalculated by its kTrash role.
TEST_F(MobAutobalance, Remorts_ClampedToMobLimit) {
	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 10, 148, 0));
	EXPECT_EQ(mob_limits::kRemort.max, mob->get_remort());
	EXPECT_EQ(150, mob->get_remort());
}

// A mob flagged for manual balance gets no balanced copy, even in an autobalanced zone: it loads as the
// author wrote it.
TEST_F(MobAutobalance, ManualBalance_MobAsIs) {
	proto().SetFlag(EMobFlag::kManualBalance);
	mob_autobalance::RebuildMob(0);
	EXPECT_EQ(nullptr, mob_autobalance::FindBalancedProto(0));
	const auto mob = Load();
	EXPECT_EQ(3, GET_LUCK(mob));
	EXPECT_EQ(10, GetRealLevel(mob.get()));
}

// Raised undead and other allies are not the zone's mobs: they always use the author's prototype.
TEST_F(MobAutobalance, UncountedInstance_UsesPrototype) {
	auto mob = std::make_shared<CharData>(proto());
	mob->SetUncountedInstance(true);
	EXPECT_EQ(&proto(), &mob_autobalance::GetProtoFor(mob.get()));
	mob->in_room = 1;
	affect_total(mob.get());
	EXPECT_EQ(3, GET_LUCK(mob));
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :

// Skills from <skills> are a share of the skill cap without wisdom: skill_cap::LevelCap, that is
// (80 + 5 * remorts) * level / 30 with the level no higher than 30, then the cap of the skill itself.
// Base stats repeat a player's: the formula is rounded down, and a class cap (max) stops it.
class MobClassBaseStats : public MobClassesRecalc {
 protected:
	void SetUp() override {
		MobClassesRecalc::SetUp();
		LoadClasses("data/mob_classes/test_base_stats.xml");
	}

	static CharData::shared_ptr Recalc(int remorts) {
		auto mob = MakeMob();
		mob->set_role(RoleBit(EMobClass::kTrash), true);
		EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 20, remorts, 0));
		return mob;
	}
};

// 10 + 0.7 * 3 = 12.1 and 10 + 0.7 * 5 = 13.5: down, to 12 and 13 (to the nearest, 13.5 would be 14).
// A whole value stays whole: 10 + 0.7 * 10 = 17, not 16 from a binary 16.999...
TEST_F(MobClassBaseStats, RoundedDown) {
	EXPECT_EQ(12, Recalc(3)->GetInbornDex());
	EXPECT_EQ(13, Recalc(5)->GetInbornDex());
	EXPECT_EQ(17, Recalc(10)->GetInbornDex());
}

// 20 + 1.7 * 5 = 28.5 -> 28; 20 + 1.7 * 10 = 37, but max is 30.
TEST_F(MobClassBaseStats, StopsAtMax) {
	EXPECT_EQ(28, Recalc(5)->GetInbornStr());
	EXPECT_EQ(30, Recalc(10)->GetInbornStr());
}

// Other parameters still round to the nearest: 10 + 0.5 * 5 = 12.5 -> 13.
TEST_F(MobClassBaseStats, OtherParamsRoundToNearest) {
	EXPECT_EQ(13, GET_RESIST(Recalc(5).get(), EResist::kFire));
}

class MobClassSkills : public MobClassesRecalc {
 protected:
	void SetUp() override {
		MobClassesRecalc::SetUp();
		parser_wrapper::DataNode skills(std::string("cfg/skills.xml"));
		MUD::Skills().Reload(skills.Children("skill"));
		LoadClasses("data/mob_classes/test_skills.xml");
	}

	static CharData::shared_ptr Recalc(int level, int remorts) {
		auto mob = MakeMob();
		mob->set_role(RoleBit(EMobClass::kTrash), true);
		EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, level, remorts, 0));
		return mob;
	}
};

// Level 25 with 10 remorts: the cap is 130 * 25 / 30 = 108. kPunch 70% is 75.6, rounded to 76; kBash
// 100% is the whole 108. The class adds the skills the mob did not have.
TEST_F(MobClassSkills, ShareOfLevelCap) {
	const auto mob = Recalc(25, 10);
	EXPECT_EQ(76, GetTrainedSkill(mob.get(), ESkill::kPunch));
	EXPECT_EQ(108, GetTrainedSkill(mob.get(), ESkill::kBash));
}

// Above level 30 the cap does not grow on: level 40 without remorts gets the cap of level 30, 80.
TEST_F(MobClassSkills, LevelAboveFullLevel_CapOfFullLevel) {
	EXPECT_EQ(80, GetTrainedSkill(Recalc(40, 0).get(), ESkill::kBash));
}

// 300% of 130 is 390, but kSteal itself goes no higher than 200 (cfg/skills.xml).
TEST_F(MobClassSkills, SkillOwnCap) {
	EXPECT_EQ(200, GetTrainedSkill(Recalc(30, 10).get(), ESkill::kSteal));
}

// A zero share gives no skill.
TEST_F(MobClassSkills, ZeroShare_NoSkill) {
	EXPECT_EQ(0, GetTrainedSkill(Recalc(30, 10).get(), ESkill::kKick));
}

// The mob's own skill the class does not list gets the kUndefined share: 50% of 80 at level 30.
TEST_F(MobClassSkills, MobOwnSkill_GetsUndefinedShare) {
	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	SetSkill(mob.get(), ESkill::kHammer, 5);
	ASSERT_EQ(5, GetTrainedSkill(mob.get(), ESkill::kHammer));
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(40, GetTrainedSkill(mob.get(), ESkill::kHammer));
}

// own_min_percent raises a weak skill of the prototype: kBash 5 becomes 75% of 80 = 60.
TEST_F(MobClassSkills, OwnMinPercent_RaisesWeakOwnSkill) {
	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kHealer), true);
	SetSkill(mob.get(), ESkill::kBash, 5);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(60, GetTrainedSkill(mob.get(), ESkill::kBash));
}

// It is a lower bound, not a value: kBash 70 stays 70 even though skills are recalculated exactly.
TEST_F(MobClassSkills, OwnMinPercent_KeepsStrongOwnSkill) {
	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kHealer), true);
	SetSkill(mob.get(), ESkill::kBash, 70);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(70, GetTrainedSkill(mob.get(), ESkill::kBash));
}

// A listed skill the prototype has keeps its class share: kPunch 20% is 16, the bound (60) does not
// touch it (#4428). The bound adds nothing the prototype did not have.
TEST_F(MobClassSkills, OwnMinPercent_ListedOwnSkillKeepsClassShare_NoNewSkills) {
	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kHealer), true);
	SetSkill(mob.get(), ESkill::kPunch, 5);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(16, GetTrainedSkill(mob.get(), ESkill::kPunch));
	EXPECT_EQ(0, GetTrainedSkill(mob.get(), ESkill::kBash));

	auto other = MakeMob();
	other->set_role(RoleBit(EMobClass::kHealer), true);
	EXPECT_TRUE(ApplyMobParams(other.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(16, GetTrainedSkill(other.get(), ESkill::kPunch));
}

// In a dungeon the skills are wiped first, but the prototype's ones come back at the bound.
TEST_F(MobClassSkills, OwnMinPercent_Dungeon) {
	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kHealer), true);
	SetSkill(mob.get(), ESkill::kBash, 5);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kDungeonZone, 30, 0, 0));
	EXPECT_EQ(60, GetTrainedSkill(mob.get(), ESkill::kBash));
}

// Two roles give a skill: the larger share wins (kTank 90% over kTrash 70%), 72 of 80.
TEST_F(MobClassSkills, SeveralRoles_LargerShare) {
	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	mob->set_role(RoleBit(EMobClass::kTank), true);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(72, GetTrainedSkill(mob.get(), ESkill::kPunch));
}

// A regular zone (autobalance) recalculates only the groups of <regular_zone_groups>, in their mode, and
// removes nothing; a dungeon recalculates everything exactly. test_regular_zone_groups.xml at level 30
// without remorts: the skill cap is 80.
class MobRegularZoneGroups : public MobClassesRecalc {
 protected:
	void SetUp() override {
		MobClassesRecalc::SetUp();
		parser_wrapper::DataNode skills(std::string("cfg/skills.xml"));
		MUD::Skills().Reload(skills.Children("skill"));
		LoadClasses("data/mob_classes/test_regular_zone_groups.xml");
	}

	static CharData::shared_ptr MakeTrash() {
		auto mob = MakeMob();
		mob->set_role(RoleBit(EMobClass::kTrash), true);
		return mob;
	}
};

// combat_stats and feats are not listed, base_stats has a broken mode: the mob keeps its own values.
TEST_F(MobRegularZoneGroups, GroupsNotListed_Untouched) {
	auto mob = MakeTrash();
	GET_LUCK(mob) = 7;
	mob->set_str(11);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(7, GET_LUCK(mob));
	EXPECT_EQ(11, mob->GetInbornStr());
	EXPECT_FALSE(mob->HaveFeat(EFeat::kBerserker));

	auto dungeon = MakeTrash();
	GET_LUCK(dungeon) = 7;
	EXPECT_TRUE(ApplyMobParams(dungeon.get(), kDungeonZone, 30, 0, 0));
	EXPECT_EQ(40, GET_LUCK(dungeon));
	EXPECT_EQ(50, dungeon->GetInbornStr());
	EXPECT_TRUE(dungeon->HaveFeat(EFeat::kBerserker));
}

// Floor: the mob's own better resist stays, a worse one is raised to the table.
TEST_F(MobRegularZoneGroups, Floor_KeepsBetterOwnValue) {
	auto mob = MakeTrash();
	GET_RESIST(mob, EResist::kFire) = 50;
	GET_RESIST(mob, EResist::kAir) = 10;
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(50, GET_RESIST(mob, EResist::kFire));
	EXPECT_EQ(30, GET_RESIST(mob, EResist::kAir));
}

// Exact: the table value even when the mob's own is better.
TEST_F(MobRegularZoneGroups, Exact_SetsTableValue) {
	auto mob = MakeTrash();
	GET_MR(mob) = 90;
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(20, GET_MR(mob));
}

// Saves are better when smaller: floor keeps a full save below the table's 10 and lifts one above it.
TEST_F(MobRegularZoneGroups, Floor_SavesSmallerIsBetter) {
	auto probe = MakeTrash();
	probe->set_level(30);
	const int basic = CalcSaving(probe.get(), probe.get(), ESaving::kWill, false);

	auto good = MakeTrash();
	SetSave(good.get(), ESaving::kWill, 5 - basic);
	EXPECT_TRUE(ApplyMobParams(good.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(5, CalcSaving(good.get(), good.get(), ESaving::kWill, false));

	auto bad = MakeTrash();
	SetSave(bad.get(), ESaving::kWill, 50 - basic);
	EXPECT_TRUE(ApplyMobParams(bad.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(10, CalcSaving(bad.get(), bad.get(), ESaving::kWill, false));
}

// Skills exact: the class skill and the mob's own skills (kUndefined 25%) get exactly their share, also
// when the mob had more. The class adds kPunch the mob did not have.
TEST_F(MobRegularZoneGroups, SkillsExact) {
	auto mob = MakeTrash();
	SetSkill(mob.get(), ESkill::kHammer, 5);
	SetSkill(mob.get(), ESkill::kKick, 70);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(40, GetTrainedSkill(mob.get(), ESkill::kPunch));
	EXPECT_EQ(20, GetTrainedSkill(mob.get(), ESkill::kHammer));
	EXPECT_EQ(20, GetTrainedSkill(mob.get(), ESkill::kKick));
}

// Spells floor: nothing is wiped. The mob's own spell keeps its larger charges, a smaller one is raised
// to kUndefined, and the class adds its spell.
TEST_F(MobRegularZoneGroups, SpellsFloor_NothingRemoved) {
	auto mob = MakeTrash();
	SET_SPELL_MEM(mob.get(), ESpell::kFireball, 9);
	SET_SPELL_MEM(mob.get(), ESpell::kBlindness, 1);
	EXPECT_TRUE(ApplyMobParams(mob.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(9, GET_SPELL_MEM(mob.get(), ESpell::kFireball));
	EXPECT_EQ(2, GET_SPELL_MEM(mob.get(), ESpell::kBlindness));
	EXPECT_EQ(3, GET_SPELL_MEM(mob.get(), ESpell::kCureLight));

	auto dungeon = MakeTrash();
	SET_SPELL_MEM(dungeon.get(), ESpell::kFireball, 9);
	EXPECT_TRUE(ApplyMobParams(dungeon.get(), kDungeonZone, 30, 0, 0));
	EXPECT_EQ(2, GET_SPELL_MEM(dungeon.get(), ESpell::kFireball));
}

// The changes written in code (flags, extra attacks, armour, the roles) are made only in a dungeon.
TEST_F(MobRegularZoneGroups, CodeChanges_OnlyInDungeon) {
	auto prepare = [](CharData *mob) {
		mob->SetFlag(EMobFlag::kNoBash);
		mob->mob_specials.extra_attack = 3;
		GET_ARMOUR(mob) = 15;
		SetSkill(mob, ESkill::kBackstab, 10);
	};

	auto regular = MakeTrash();
	prepare(regular.get());
	EXPECT_TRUE(ApplyMobParams(regular.get(), kRegularZone, 30, 0, 0));
	EXPECT_TRUE(regular->IsFlagged(EMobFlag::kNoBash));
	EXPECT_EQ(3, regular->mob_specials.extra_attack);
	EXPECT_EQ(15, GET_ARMOUR(regular));
	EXPECT_FALSE(regular->get_role(RoleBit(EMobClass::kRogue)));

	auto dungeon = MakeTrash();
	prepare(dungeon.get());
	EXPECT_TRUE(ApplyMobParams(dungeon.get(), kDungeonZone, 30, 0, 0));
	EXPECT_FALSE(dungeon->IsFlagged(EMobFlag::kNoBash));
	EXPECT_EQ(1, dungeon->mob_specials.extra_attack);
	EXPECT_EQ(0, GET_ARMOUR(dungeon));
	EXPECT_TRUE(dungeon->get_role(RoleBit(EMobClass::kRogue)));
}

// A mob without roles is recalculated by kTrash in both places, but only a dungeon writes the role.
TEST_F(MobRegularZoneGroups, NoRoles_TrashRoleWrittenOnlyInDungeon) {
	auto regular = MakeMob();
	GET_RESIST(regular, EResist::kAir) = 10;
	EXPECT_TRUE(ApplyMobParams(regular.get(), kRegularZone, 30, 0, 0));
	EXPECT_EQ(30, GET_RESIST(regular, EResist::kAir));
	EXPECT_FALSE(regular->get_role(RoleBit(EMobClass::kTrash)));

	auto dungeon = MakeMob();
	EXPECT_TRUE(ApplyMobParams(dungeon.get(), kDungeonZone, 30, 0, 0));
	EXPECT_TRUE(dungeon->get_role(RoleBit(EMobClass::kTrash)));
}

// Roles are written to the world as a bit string at least kSavedRoleWidth (9) long: a mob without the
// newer roles is saved exactly as before, one with them gets the longer string. Both read back the same.
TEST(MobRoles, SavedStringKeepsOldWidth) {
	CharData::role_t boss;
	boss.set(RoleBit(EMobClass::kBoss));
	EXPECT_EQ("000000001", CharData::RoleToString(boss));
	EXPECT_EQ("000000000", CharData::RoleToString(CharData::role_t()));

	CharData::role_t hybrid = boss;
	hybrid.set(RoleBit(EMobClass::kMageFighter));
	EXPECT_EQ("10000000001", CharData::RoleToString(hybrid));

	EXPECT_EQ(boss, CharData::role_t(CharData::RoleToString(boss)));
	EXPECT_EQ(hybrid, CharData::role_t(CharData::RoleToString(hybrid)));
}

// Every role has a display name (stat, medit, liblist, DG %mob.role% print by bit number), and that
// name is the class token -- the same as in mob_classes.xml and Lua ch.roles (#4428).
TEST(MobRoles, EveryRoleHasDisplayName) {
	ASSERT_EQ(static_cast<std::size_t>(MOB_ROLE_COUNT), npc_role_types.size());
	for (auto role = EMobClass::kBoss; role < EMobClass::kTotal; ++role) {
		EXPECT_EQ(NAME_BY_ITEM<EMobClass>(role), npc_role_types.at(RoleBit(role)));
	}
}

// перебалансировать -- только для обычной зоны: данж отказывается до поиска зоны, и ничего не трогается.
TEST(RebalanceZone, RefusesDungeon) {
	std::string error;
	EXPECT_FALSE(RebalanceZone(dungeons::kZoneStartDungeons, error));
	EXPECT_NE(std::string::npos, error.find("данж"));
}
