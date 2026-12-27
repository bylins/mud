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
	</vedun_help>)"));
	EXPECT_TRUE(Mentions(problems, "ENoSuchList"));
	EXPECT_TRUE(Mentions(problems, "described twice"));
	EXPECT_TRUE(Mentions(problems, "kAfRenamedAway"));
	EXPECT_TRUE(Mentions(problems, "has no text"));
	EXPECT_EQ(problems.size(), 4u);
}

// The shipped file must name only real lists and members: when a flag is renamed or removed, its
// description has to go with it (CLAUDE.md, "Vedun value help").
TEST(VedunHelp, ShippedHelpMatchesTheEditorLists) {
	const auto path = std::filesystem::path(BYLINS_SOURCE_ROOT) / "lib" / "cfg" / "messages" / "ru" / "vedun_help.xml";
	parser_wrapper::DataNode doc(path);
	ASSERT_FALSE(doc.IsEmpty()) << path;
	for (const auto &problem : vedun::CheckHelp(doc)) {
		ADD_FAILURE() << problem;
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
