// Vedun editor: the value descriptions of cfg/messages/ru/vedun_help.xml.

#include <gtest/gtest.h>

#include "engine/olc/vedun/enum_registry.h"
#include "engine/olc/vedun/vedun_help.h"
#include "utils/parser_wrapper.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace {

parser_wrapper::DataNode Doc(const std::string &xml) {
	const char *path = "vedun_help_test.xml";
	std::ofstream(path) << xml;
	return parser_wrapper::DataNode(std::filesystem::path(path));
}

vedun::SchemeSet TestSchemes() {
	const char *path = "vedun_help_test.scheme";
	std::ofstream(path) << R"(<scheme>
		<tag name="spell"><attr name="id" type="id"/><child tag="action"/></tag>
		<tag name="action"><attr name="target" type="string"/><child tag="element"/></tag>
		<tag name="element" parent="action"><attr name="val" type="string"/></tag>
	</scheme>)";
	vedun::SchemeSet set;
	set["spells"].push_back(vedun::LoadScheme(path));
	return set;
}

// Every .scheme of the repo, by stem (the data file's stem). The repo's configs are in lib.template:
// lib/cfg belongs to the world repository and is not there on a fresh checkout.
vedun::SchemeSet RepoSchemes() {
	vedun::SchemeSet set;
	const auto root = std::filesystem::path(BYLINS_SOURCE_ROOT) / "lib.template" / "cfg";
	for (const auto &entry : std::filesystem::recursive_directory_iterator(root)) {
		if (entry.path().extension() == ".scheme") {
			set[entry.path().stem().string()].push_back(vedun::LoadScheme(entry.path()));
		}
	}
	return set;
}

bool Mentions(const std::vector<std::string> &problems, const std::string &what) {
	for (const auto &p : problems) {
		if (p.find(what) != std::string::npos) {
			return true;
		}
	}
	return false;
}

}  // namespace

TEST(VedunHelp, FindsListAndValueTexts) {
	vedun::HelpTexts help;
	help.Load(Doc(R"(<vedun_help>
		<list id="EAffFlag" val="Flags">
			<item id="kAfBattledec" val="Rounds"/>
			<item id="kAfCurable" val=""/>
		</list>
	</vedun_help>)"));
	ASSERT_NE(help.Find("EAffFlag", "kAfBattledec"), nullptr);
	EXPECT_EQ(*help.Find("EAffFlag", "kAfBattledec"), "Rounds");
	EXPECT_EQ(help.Find("EAffFlag", "kAfCurable"), nullptr);   // an empty text is no text
	EXPECT_EQ(help.Find("EAffFlag", "kAfNoSuch"), nullptr);
	EXPECT_EQ(help.Find("ENoList", "kAfBattledec"), nullptr);
	ASSERT_NE(help.ListDesc("EAffFlag"), nullptr);
	EXPECT_EQ(*help.ListDesc("EAffFlag"), "Flags");
}

TEST(VedunHelp, CheckReportsStaleAndBrokenEntries) {
	const auto problems = vedun::CheckHelp(Doc(R"(<vedun_help>
		<list id="ENoSuchList"><item id="kX" val="x"/></list>
		<list id="EAffFlag">
			<item id="kAfBattledec" val="ok"/>
			<item id="kAfBattledec" val="again"/>
			<item id="kAfRenamedAway" val="stale"/>
			<item id="kAfCurable" val=""/>
		</list>
	</vedun_help>)"), {});
	EXPECT_TRUE(Mentions(problems, "ENoSuchList"));
	EXPECT_TRUE(Mentions(problems, "described twice"));
	EXPECT_TRUE(Mentions(problems, "kAfRenamedAway"));
	EXPECT_TRUE(Mentions(problems, "has no text"));
	EXPECT_EQ(problems.size(), 4u);
}

TEST(VedunHelp, TagTextsFallBackFromScopedToSharedSection) {
	vedun::HelpTexts help;
	help.Load(Doc(R"(<vedun_help>
		<scheme id="spells">
			<tag id="action" val="Spell action"><attr id="target" val="Who"/></tag>
			<tag id="element" parent="action" val="Action element"/>
		</scheme>
		<scheme id="*">
			<tag id="element" val="Any element"><attr id="val" val="Element value"/></tag>
		</scheme>
	</vedun_help>)"));
	ASSERT_NE(help.TagText("spells", "element", "action"), nullptr);
	EXPECT_EQ(*help.TagText("spells", "element", "action"), "Action element");
	ASSERT_NE(help.TagText("spells", "element", "other"), nullptr);
	EXPECT_EQ(*help.TagText("spells", "element", "other"), "Any element");
	ASSERT_NE(help.AttrText("spells", "element", "action", "val"), nullptr);   // from "*"
	EXPECT_EQ(*help.AttrText("spells", "element", "action", "val"), "Element value");
	ASSERT_NE(help.AttrText("spells", "action", "spell", "target"), nullptr);
	EXPECT_EQ(help.AttrText("spells", "action", "spell", "nosuch"), nullptr);
	EXPECT_EQ(help.TagText("affects", "action", "spell"), nullptr);
}

TEST(VedunHelp, CheckReportsTagsAndAttrsTheSchemeLacks) {
	const auto problems = vedun::CheckHelp(Doc(R"(<vedun_help>
		<scheme id="nosuch"><tag id="x" val="x"/></scheme>
		<scheme id="spells">
			<tag id="action" val="ok"><attr id="target" val="ok"/><attr id="gone" val="stale"/></tag>
			<tag id="element" val="wrong scope"/>
			<tag id="element" parent="action" val="ok"><attr id="val" val=""/></tag>
			<tag id="action" val="again"/>
		</scheme>
		<scheme id="*"><tag id="element" val="any scope is fine"/><tag id="nowhere" val="x"/></scheme>
	</vedun_help>)"), TestSchemes());
	EXPECT_TRUE(Mentions(problems, "nosuch"));
	EXPECT_TRUE(Mentions(problems, "'gone' is not in the scheme"));
	EXPECT_TRUE(Mentions(problems, "spells: <element>: the scheme defines no such tag"));
	EXPECT_TRUE(Mentions(problems, "'val' has no text"));
	EXPECT_TRUE(Mentions(problems, "<action>: described twice"));
	EXPECT_TRUE(Mentions(problems, "*: <nowhere>"));
	EXPECT_EQ(problems.size(), 6u);
}

// The shipped file must name only real lists and members: when a flag is renamed or removed, its
// description has to go with it (CLAUDE.md, "Vedun value help").
TEST(VedunHelp, ShippedHelpMatchesTheEditorLists) {
	const auto path = std::filesystem::path(BYLINS_SOURCE_ROOT) / "lib.template" / "cfg" / "messages" / "ru"
		/ "vedun_help.xml";
	parser_wrapper::DataNode doc(path);
	ASSERT_FALSE(doc.IsEmpty()) << path;
	for (const auto &problem : vedun::CheckHelp(doc, RepoSchemes())) {
		ADD_FAILURE() << problem;
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
