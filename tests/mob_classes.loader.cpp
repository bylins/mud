// Part of Bylins http://www.mud.ru
// Unit tests for MobClassesLoader (Load/Reload with global_vars in XML)

#include "gameplay/classes/mob_classes_info.h"
#include "engine/db/global_objects.h"
#include "engine/olc/vedun/enum_registry.h"
#include "engine/olc/vedun/scheme.h"
#include "utils/utils_string.h"

#include <gtest/gtest.h>

#include <set>
#include "shipped_cfg.h"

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

// The share for unlisted skills is <skills other_cap_percent="...">. The old kUndefined skill line must not
// be dropped silently (the mob's other skills would stop being recalculated): the class is a parse error.
TEST_F(MobClassesLoaderTest, Reload_OtherSkillsAsUndefinedSkill_Refused) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_initial.xml"));
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_old_other_skill.xml"));

	EXPECT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	EXPECT_FALSE(MUD::MobClasses().IsKnown(EMobClass::kTank));
}

// The charges for unlisted spells are <other_spells .../>. The old kUndefined spell line must not be dropped
// silently: the class is a parse error.
TEST_F(MobClassesLoaderTest, Reload_OtherSpellsAsUndefinedSpell_Refused) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_initial.xml"));
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_old_other_spell.xml"));

	EXPECT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	EXPECT_FALSE(MUD::MobClasses().IsKnown(EMobClass::kTank));
}

// The charges for unlisted spells are read from <other_spells> and are not a listed spell.
TEST_F(MobClassesLoaderTest, OtherSpells_Parsed) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_regular_zone_groups.xml"));
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));
	const auto &trash = MUD::MobClasses()[EMobClass::kTrash];
	ASSERT_TRUE(trash.other_spells);
	EXPECT_DOUBLE_EQ(2, trash.other_spells->base);
	EXPECT_FALSE(trash.mob_spells_map.contains(ESpell::kUndefined));
}

// The share for unlisted skills is read from <skills other_cap_percent="..."> and is not a listed skill.
TEST_F(MobClassesLoaderTest, OtherSkills_Parsed) {
	mob_classes::MobClassesLoader loader;
	loader.Reload(parser_wrapper::DataNode("data/mob_classes/test_initial.xml"));
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	const auto &boss = MUD::MobClasses()[EMobClass::kBoss];
	ASSERT_TRUE(boss.other_skills);
	EXPECT_DOUBLE_EQ(87.5, boss.other_skills->cap_percent);
	EXPECT_FALSE(boss.mob_skills_map.contains(ESkill::kUndefined));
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
	REQUIRE_SHIPPED_CFG();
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

// ---- Vedun editor ("vedun mobclass") ----

// The shipped file has no problem the editor would refuse: otherwise no edit of it could be saved.
TEST_F(MobClassesLoaderTest, Vedun_ShippedConfig_Valid) {
	REQUIRE_SHIPPED_CFG();
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode doc(std::string(BYLINS_SOURCE_ROOT) + "/lib/cfg/mob_classes.xml");
	const auto result = loader.Validate(doc);
	EXPECT_TRUE(result.ok) << result.error;
}

// The dry run changes nothing: the files have other global values and group modes, and the live ones stay.
TEST_F(MobClassesLoaderTest, Vedun_Validate_DoesNotApply) {
	using mob_classes::EGroupMode;
	using mob_classes::EParamGroup;
	using mob_classes::GetRegularZoneGroupMode;
	mob_classes::MobClassesLoader loader;
	ASSERT_EQ(EGroupMode::kExact, GetRegularZoneGroupMode(EParamGroup::kResistances));
	parser_wrapper::DataNode updated("data/mob_classes/test_updated.xml");
	EXPECT_TRUE(loader.Validate(updated).ok);
	parser_wrapper::DataNode groups("data/mob_classes/test_regular_zone_groups.xml");   // resistances: floor
	(void) loader.Validate(groups);
	EXPECT_EQ(20, mob_classes::GetLowLevelThreshold());
	EXPECT_EQ(EGroupMode::kExact, GetRegularZoneGroupMode(EParamGroup::kResistances));
}

// Whatever the loader would log or drop a class for refuses the save, with the place named.
TEST_F(MobClassesLoaderTest, Vedun_Validate_RefusesBrokenClass) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode doc("data/mob_classes/test_old_skill_format.xml");
	const auto result = loader.Validate(doc);
	EXPECT_FALSE(result.ok);
	EXPECT_NE(std::string::npos, result.error.find("kTank")) << result.error;
}

TEST_F(MobClassesLoaderTest, Vedun_Validate_RefusesUnknownGroup) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode doc("data/mob_classes/test_regular_zone_groups.xml");
	const auto result = loader.Validate(doc);
	EXPECT_FALSE(result.ok);
	EXPECT_NE(std::string::npos, result.error.find("no_such_group")) << result.error;
}

TEST_F(MobClassesLoaderTest, Vedun_Validate_RefusesOldGlobalVars) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode doc("data/mob_classes/test_old_global_vars.xml");
	EXPECT_FALSE(loader.Validate(doc).ok);
}

// Two classes with one id: the loader would keep the first and drop the second without a word.
TEST_F(MobClassesLoaderTest, Vedun_Validate_RefusesDuplicateClass) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode doc("data/mob_classes/test_updated.xml");
	auto duplicate = doc.AddChild("mobclass");
	duplicate.SetValue("id", "kTrash");
	const auto result = loader.Validate(doc);
	EXPECT_FALSE(result.ok);
	EXPECT_NE(std::string::npos, result.error.find("kTrash")) << result.error;
}

// A child added in the editor starts empty. Saving it unfilled is refused with the missing attribute named,
// not with an empty message.
TEST_F(MobClassesLoaderTest, Vedun_Validate_NamesMissingAttribute) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode doc("data/mob_classes/test_updated.xml");
	auto skills = loader.FindElementNode(doc, "kTrash");
	ASSERT_TRUE(skills.GoToChild("skills"));
	auto skill = skills.AddChild("skill");
	auto result = loader.Validate(doc);
	EXPECT_FALSE(result.ok);
	EXPECT_NE(std::string::npos, result.error.find("<skill> without id")) << result.error;

	skill.SetValue("id", "kKick");
	result = loader.Validate(doc);
	EXPECT_FALSE(result.ok);
	EXPECT_NE(std::string::npos, result.error.find("<skill> without cap_percent")) << result.error;

	skill.SetValue("cap_percent", "50");
	result = loader.Validate(doc);
	EXPECT_TRUE(result.ok) << result.error;
}

// Root sections are found by tag name, classes by id; ids resolve case-insensitively.
TEST_F(MobClassesLoaderTest, Vedun_FindAndCanonicalId) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode doc("data/mob_classes/test_updated.xml");
	EXPECT_STREQ("global_vars", loader.FindElementNode(doc, "global_vars").GetName());
	EXPECT_STREQ("regular_zone_groups", loader.FindElementNode(doc, "regular_zone_groups").GetName());
	EXPECT_STREQ("kTrash", loader.FindElementNode(doc, "kTrash").GetValue("id"));
	EXPECT_TRUE(loader.FindElementNode(doc, "kTank").IsEmpty());
	EXPECT_TRUE(loader.FindElementNode(doc, "cleaning_rules").IsEmpty());

	EXPECT_EQ("cleaning_rules", loader.CanonicalElementId("CLEANING_RULES"));
	EXPECT_EQ("kTank", loader.CanonicalElementId("ktank"));
	EXPECT_EQ("", loader.CanonicalElementId("kNoSuchClass"));
}

// A missing section or class is created empty and is then found where the editor looks for it.
TEST_F(MobClassesLoaderTest, Vedun_CreateElement) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode doc("data/mob_classes/test_updated.xml");
	EXPECT_FALSE(loader.CreateElementNode(doc, "kTank").IsEmpty());
	EXPECT_FALSE(loader.CreateElementNode(doc, "cleaning_rules").IsEmpty());
	EXPECT_STREQ("kTank", loader.FindElementNode(doc, "kTank").GetValue("id"));
	EXPECT_STREQ("cleaning_rules", loader.FindElementNode(doc, "cleaning_rules").GetName());
	const auto result = loader.Validate(doc);
	EXPECT_TRUE(result.ok) << result.error;
}

namespace {

// Every tag of the shipped file below `node` has a scheme definition, every attribute on it is declared,
// and every enum / flag-set value is a member of its registered list. Problems go to `problems`.
void CheckSchemeCoverage(const vedun::Scheme &scheme, parser_wrapper::DataNode node,
						 const std::string &parent, std::vector<std::string> &problems) {
	const auto &registry = vedun::EnumRegistry::Instance();
	const std::string name = node.GetName();
	const auto *tag = scheme.FindTag(name, parent);
	if (tag == nullptr) {
		problems.push_back("no <tag> for <" + parent + "> <" + name + ">");
		return;
	}
	if (!parent.empty()) {
		const auto *parent_tag = scheme.FindTag(parent);
		if (parent_tag != nullptr && parent_tag->FindChild(name) == nullptr) {
			problems.push_back("<" + parent + "> does not list child <" + name + ">");
		}
	}
	for (const auto &[key, value] : node.Attributes()) {
		const auto *attr = tag->FindAttr(key);
		if (attr == nullptr) {
			problems.push_back("<" + name + "> attribute " + key + " is not declared");
			continue;
		}
		if (attr->type == vedun::FieldType::kEnum && !registry.ValueOf(attr->enum_type, value)) {
			problems.push_back("<" + name + " " + key + "=\"" + value + "\"> is not in " + attr->enum_type);
		}
		if (attr->type == vedun::FieldType::kFlagset) {
			for (const auto &token : utils::Split(value, '|')) {
				if (!registry.ValueOf(attr->enum_type, token)) {
					problems.push_back("<" + name + " " + key + "> token " + token + " is not in " + attr->enum_type);
				}
			}
		}
	}
	for (const auto &child : node.Children()) {
		CheckSchemeCoverage(scheme, child, name, problems);
	}
}

} // namespace

// The Vedun scheme of mob_classes.xml covers the shipped file: every tag, attribute and value. A tag the
// scheme does not know can't be added in the editor, and an attribute it does not declare edits as plain
// text; a value outside its list means the list (or the file) is wrong.
TEST(MobClassesScheme, CoversShippedConfig) {
	REQUIRE_SHIPPED_CFG();
	vedun::RegisterEditorEnums();
	const std::string root = std::string(BYLINS_SOURCE_ROOT) + "/lib/cfg/";
	const auto scheme = vedun::LoadScheme(root + "mob_classes.scheme");
	ASSERT_FALSE(scheme.Empty());

	std::vector<std::string> problems;
	parser_wrapper::DataNode doc(root + "mob_classes.xml");
	CheckSchemeCoverage(scheme, doc, "", problems);
	for (const auto &problem : problems) {
		ADD_FAILURE() << problem;
	}
}

// The shipped file configures every role: a role without its <mobclass> silently falls back to kUndefined.
TEST(MobClassesShipped, EveryRoleHasClass) {
	REQUIRE_SHIPPED_CFG();
	const std::string root = std::string(BYLINS_SOURCE_ROOT) + "/lib/cfg/";
	parser_wrapper::DataNode doc(root + "mob_classes.xml");
	std::set<std::string> ids;
	for (const auto &node : doc.Children("mobclass")) {
		ids.insert(node.GetValue("id"));
	}
	for (auto role = EMobClass::kUndefined; role < EMobClass::kTotal; ++role) {
		EXPECT_TRUE(ids.contains(NAME_BY_ITEM(role))) << NAME_BY_ITEM(role);
	}
}

// Every list the scheme names is registered, and every child it offers has its own <tag>: otherwise the
// editor would add a child it then can't edit.
TEST(MobClassesScheme, EnumsRegisteredAndChildrenDefined) {
	REQUIRE_SHIPPED_CFG();
	vedun::RegisterEditorEnums();
	const auto &registry = vedun::EnumRegistry::Instance();
	const auto scheme = vedun::LoadScheme(std::string(BYLINS_SOURCE_ROOT) + "/lib/cfg/mob_classes.scheme");
	for (const auto &[key, tag] : scheme.Tags()) {
		for (const auto &attr : tag.attrs) {
			if (!attr.enum_type.empty()) {
				EXPECT_TRUE(registry.Known(attr.enum_type)) << key << " " << attr.name << ": " << attr.enum_type;
			}
		}
		for (const auto &child : tag.children) {
			EXPECT_NE(nullptr, scheme.FindTag(child.tag, tag.name)) << key << " child " << child.tag;
		}
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
