// Part of Bylins http://www.mud.ru
// Unit tests for MobClassesLoader (Load/Reload with global_vars in XML)

#include "gameplay/classes/mob_classes_info.h"
#include "engine/db/global_objects.h"

#include <gtest/gtest.h>

// Tests that MobClassesLoader::Load and Reload correctly filter out the
// <global_vars> XML node and only process <mobclass> elements.
//
// Regression test for: reload mob_classes returning "Reloading was canceled -
// file damaged" because InfoContainer::Reload() (stop_on_error=true) treated
// the nullptr returned by the builder for <global_vars> as a parse error.

class MobClassesLoaderTest : public ::testing::Test {
protected:
	void SetUp() override {
		mob_classes::MobClassesLoader loader;
		// Initialize with kBoss data. May be a no-op if the global
		// InfoContainer was already initialized by a previous test run,
		// but Reload() below always replaces regardless.
		parser_wrapper::DataNode initial("data/mob_classes/test_initial.xml");
		loader.Load(initial);
	}
};

// After Load with test_initial.xml, global vars and kBoss should be present.
TEST_F(MobClassesLoaderTest, Load_SetsGlobalVarsAndMobClass) {
	EXPECT_EQ(20, mob_classes::GetLowLevelThreshold());
	EXPECT_EQ(3, mob_classes::GetRemortsPerDungeonDifficulty());
	EXPECT_EQ(7, mob_classes::GetBossAddRemorts());
	EXPECT_DOUBLE_EQ(4.0, mob_classes::GetRemortWeightInLevels());
	EXPECT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
}

// Reload with a different XML (test_updated.xml, kTrash only) should succeed.
// Before the fix, Reload() aborted due to <global_vars> returning nullptr from
// the builder, leaving the old data (kBoss) in place.
// After the fix, Reload() only passes <mobclass> nodes to the builder, so it
// succeeds and the container is replaced with the new data (kTrash, no kBoss).
TEST_F(MobClassesLoaderTest, Reload_WithGlobalVarsInXml_ReplacesData) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode updated("data/mob_classes/test_updated.xml");
	loader.Reload(updated);

	EXPECT_EQ(25, mob_classes::GetLowLevelThreshold());
	EXPECT_EQ(5, mob_classes::GetRemortsPerDungeonDifficulty());
	EXPECT_EQ(10, mob_classes::GetBossAddRemorts());
	EXPECT_DOUBLE_EQ(0.5, mob_classes::GetRemortWeightInLevels());
	EXPECT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));
	EXPECT_FALSE(MUD::MobClasses().IsKnown(EMobClass::kBoss));
}

// The old attribute format (<global_vars lvl_per_difficulty="99" boss_add_lvl="99"/>) is not read: the
// values stay as they were and the error log says the format changed.
TEST_F(MobClassesLoaderTest, Reload_OldGlobalVarsFormat_ValuesKept) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_initial.xml"));
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_old_global_vars.xml"));

	EXPECT_EQ(20, mob_classes::GetLowLevelThreshold());
	EXPECT_EQ(3, mob_classes::GetRemortsPerDungeonDifficulty());
	EXPECT_EQ(7, mob_classes::GetBossAddRemorts());
	EXPECT_DOUBLE_EQ(4.0, mob_classes::GetRemortWeightInLevels());
}

// The level-based names (lvl_per_dungeon_difficulty, boss_add_lvl) are not read as their remort-based
// replacements: levels must not silently turn into remorts. The values stay as they were.
TEST_F(MobClassesLoaderTest, Reload_OldGlobalVarNames_NotRead) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_initial.xml"));
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_old_global_names.xml"));

	EXPECT_EQ(3, mob_classes::GetRemortsPerDungeonDifficulty());
	EXPECT_EQ(7, mob_classes::GetBossAddRemorts());
}

// A parameter in the old format (low_increment, threshold_mort, increment) is a parse error, not a
// parameter with zero increments: the reload is canceled and the previous classes stay.
TEST_F(MobClassesLoaderTest, Reload_OldParamFormat_Refused) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_initial.xml"));
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_old_param_format.xml"));

	EXPECT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	EXPECT_FALSE(MUD::MobClasses().IsKnown(EMobClass::kTank));
}

// Skills take cap_percent now. A skill with the old base and increments must not be read as a zero share:
// the class is a parse error, and a reload keeps the classes already loaded.
TEST_F(MobClassesLoaderTest, Reload_OldSkillFormat_Refused) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_initial.xml"));
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_old_skill_format.xml"));

	EXPECT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	EXPECT_FALSE(MUD::MobClasses().IsKnown(EMobClass::kTank));
}

// MR / PR / AR live in <npc_resistances>. In <resistances> they must not be dropped silently: the class
// is a parse error.
TEST_F(MobClassesLoaderTest, Reload_NpcResistInResistances_Refused) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_initial.xml"));
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_old_npc_resist.xml"));

	EXPECT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	EXPECT_FALSE(MUD::MobClasses().IsKnown(EMobClass::kTank));
}

// <npc_resistances> is read into MR / PR / AR.
TEST_F(MobClassesLoaderTest, NpcResistances_Parsed) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_regular_zone_groups.xml"));
	const auto &trash = MUD::MobClasses()[EMobClass::kTrash];
	ASSERT_TRUE(trash.has_magic_resist);
	EXPECT_FLOAT_EQ(20, trash.magic_resist.base);
	EXPECT_FALSE(trash.has_physical_resist);
}

// <regular_zone_groups>: a missing mode is floor; an unknown group or mode is skipped, not read as floor.
// A file without the section enables no group.
TEST_F(MobClassesLoaderTest, RegularZoneGroups_Parsed) {
	using mob_classes::EGroupMode;
	using mob_classes::EParamGroup;
	using mob_classes::GetRegularZoneGroupMode;
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_regular_zone_groups.xml"));
	EXPECT_EQ(EGroupMode::kFloor, GetRegularZoneGroupMode(EParamGroup::kResistances));
	EXPECT_EQ(EGroupMode::kExact, GetRegularZoneGroupMode(EParamGroup::kNpcResistances));
	EXPECT_EQ(EGroupMode::kFloor, GetRegularZoneGroupMode(EParamGroup::kSavings));
	EXPECT_EQ(EGroupMode::kExact, GetRegularZoneGroupMode(EParamGroup::kSkills));
	EXPECT_EQ(EGroupMode::kFloor, GetRegularZoneGroupMode(EParamGroup::kSpells));
	EXPECT_FALSE(GetRegularZoneGroupMode(EParamGroup::kBaseStats));
	EXPECT_FALSE(GetRegularZoneGroupMode(EParamGroup::kCombatStats));
	EXPECT_FALSE(GetRegularZoneGroupMode(EParamGroup::kFeats));

	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_old_npc_resist.xml"));
	EXPECT_FALSE(GetRegularZoneGroupMode(EParamGroup::kResistances));
}

// The shipped cfg/mob_classes.xml is in the current format: every <mobclass> in it loads. A class that
// fails to parse (an old attribute, a typo) is dropped from the table, and its mobs would silently fall
// back to kUndefined or not be recalculated at all.
TEST_F(MobClassesLoaderTest, ShippedConfig_AllClassesLoad) {
	const std::string path = std::string(BYLINS_SOURCE_ROOT) + "/lib/cfg/mob_classes.xml";
	parser_wrapper::DataNode data(path);
	std::size_t classes = 0;
	for (const auto &node : data.Children("mobclass")) {
		(void) node;
		++classes;
	}
	ASSERT_GT(classes, 0u);

	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode(path));
	std::size_t loaded = 0;
	for (const auto &info : MUD::MobClasses()) {
		(void) info;
		++loaded;
	}
	EXPECT_EQ(classes, loaded);
}

// <savings> and <skills> are optional, like the other sections. A class without one of them must
// still read every section after it. Before the fix, the missing section moved the parser from
// <mobclass> up to the root, and the later sections were silently lost.
TEST_F(MobClassesLoaderTest, MissingSection_LaterSectionsStillParsed) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode data("data/mob_classes/test_missing_sections.xml");
	loader.Reload(data);

	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));
	const auto &no_savings = MUD::MobClasses()[EMobClass::kTrash];
	EXPECT_TRUE(no_savings.savings_map.empty());
	EXPECT_FLOAT_EQ(11, no_savings.base_stats_map.at(EBaseStat::kStr).base);
	EXPECT_FLOAT_EQ(12, no_savings.resists_map.at(EResist::kFire).base);
	ASSERT_TRUE(no_savings.has_hit_points);
	EXPECT_FLOAT_EQ(13, no_savings.hit_points.base);
	EXPECT_STREQ("TrashEng", no_savings.GetAbbr());
	EXPECT_FLOAT_EQ(17.5, no_savings.mob_skills_map.at(ESkill::kPunch).cap_percent);
	EXPECT_FLOAT_EQ(15, no_savings.mob_spells_map.at(ESpell::kCureLight).base);
	EXPECT_EQ(46, no_savings.mob_feats_map.at(EFeat::kBerserker));

	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	const auto &no_skills = MUD::MobClasses()[EMobClass::kBoss];
	EXPECT_FLOAT_EQ(21, no_skills.savings_map.at(ESaving::kWill).base);
	EXPECT_TRUE(no_skills.mob_skills_map.empty());
	EXPECT_FLOAT_EQ(25, no_skills.mob_spells_map.at(ESpell::kCureLight).base);
	EXPECT_EQ(56, no_skills.mob_feats_map.at(EFeat::kBerserker));
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
