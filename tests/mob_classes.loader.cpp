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
	EXPECT_EQ(3, mob_classes::GetLvlPerDungeonDifficulty());
	EXPECT_EQ(7, mob_classes::GetBossAddLvl());
	EXPECT_EQ(4, mob_classes::GetRemortWeightInLevels());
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

	EXPECT_EQ(5, mob_classes::GetLvlPerDungeonDifficulty());
	EXPECT_EQ(10, mob_classes::GetBossAddLvl());
	EXPECT_EQ(2, mob_classes::GetRemortWeightInLevels());
	EXPECT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));
	EXPECT_FALSE(MUD::MobClasses().IsKnown(EMobClass::kBoss));
}

// The old attribute format (<global_vars lvl_per_difficulty="99" boss_add_lvl="99"/>) is not read: the
// values stay as they were and the error log says the format changed.
TEST_F(MobClassesLoaderTest, Reload_OldGlobalVarsFormat_ValuesKept) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_initial.xml"));
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_old_global_vars.xml"));

	EXPECT_EQ(3, mob_classes::GetLvlPerDungeonDifficulty());
	EXPECT_EQ(7, mob_classes::GetBossAddLvl());
	EXPECT_EQ(4, mob_classes::GetRemortWeightInLevels());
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
	EXPECT_EQ(11, no_savings.base_stats_map.at(EBaseStat::kStr).base);
	EXPECT_EQ(12, no_savings.resists_map.at(EResist::kFire).base);
	ASSERT_TRUE(no_savings.has_hit_points);
	EXPECT_EQ(13, no_savings.hit_points.base);
	EXPECT_STREQ("TrashEng", no_savings.GetAbbr());
	EXPECT_EQ(14, no_savings.mob_skills_map.at(ESkill::kPunch).base);
	EXPECT_EQ(15, no_savings.mob_spells_map.at(ESpell::kCureLight).base);
	EXPECT_EQ(16, no_savings.mob_feats_map.at(EFeat::kBerserker));

	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	const auto &no_skills = MUD::MobClasses()[EMobClass::kBoss];
	EXPECT_EQ(21, no_skills.savings_map.at(ESaving::kWill).base);
	EXPECT_TRUE(no_skills.mob_skills_map.empty());
	EXPECT_EQ(25, no_skills.mob_spells_map.at(ESpell::kCureLight).base);
	EXPECT_EQ(26, no_skills.mob_feats_map.at(EFeat::kBerserker));
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
