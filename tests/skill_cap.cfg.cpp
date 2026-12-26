// The <skill_cap> block of cfg/skills.xml: every value has a default equal to the number once hardcoded,
// and a wrong value keeps its default and is reported.

#include <gtest/gtest.h>

#include "gameplay/skills/skill_cap.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <fstream>
#include <string>
#include "shipped_cfg.h"

namespace {

const char *kSkillCapSrc = "skill_cap_cfg_test.xml";

parser_wrapper::DataNode ParseSkillsXml(const std::string &xml) {
	{
		std::ofstream f(kSkillCapSrc);
		f << xml;
	}
	parser_wrapper::DataNode doc(kSkillCapSrc);
	std::remove(kSkillCapSrc);
	return doc;
}

skill_cap::SkillCapCfg ParseCfg(const std::string &xml, std::vector<std::string> &errors) {
	return skill_cap::Parse(ParseSkillsXml(xml), errors);
}

class SkillCapCfgTest : public ::testing::Test {
 protected:
	void TearDown() override {
		skill_cap::Load(ParseSkillsXml("<skills/>"));
	}
};

TEST_F(SkillCapCfgTest, NoBlockKeepsTheDefaults) {
	std::vector<std::string> errors;
	const auto cfg = ParseCfg("<skills/>", errors);
	EXPECT_TRUE(errors.empty());
	EXPECT_EQ(cfg.start, 80);
	EXPECT_EQ(cfg.remort_increment, 5);
	EXPECT_EQ(cfg.full_level, 30);
	EXPECT_DOUBLE_EQ(cfg.penalty_percent, 5.0);
	EXPECT_DOUBLE_EQ(cfg.bonus_percent_per_level, 0.2);
	EXPECT_DOUBLE_EQ(cfg.bonus_max_percent, 5.0);
	EXPECT_EQ(cfg.bonus_limit, skill_cap::EBonusLimit::kRemortCap);
	EXPECT_EQ(cfg.legacy_base, 10);
	EXPECT_EQ(cfg.legacy_step, 9);
	EXPECT_EQ(cfg.legacy_period, 10);
}

TEST_F(SkillCapCfgTest, ShippedBlockHasTheDefaults) {
	REQUIRE_SHIPPED_CFG();
	std::vector<std::string> errors;
	const auto cfg = skill_cap::Parse(parser_wrapper::DataNode(std::string("cfg/skills.xml")), errors);
	EXPECT_TRUE(errors.empty()) << errors.front();
	EXPECT_EQ(cfg.start, 80);
	EXPECT_EQ(cfg.remort_increment, 5);
	EXPECT_EQ(cfg.full_level, 30);
	EXPECT_DOUBLE_EQ(cfg.penalty_percent, 5.0);
	EXPECT_EQ(cfg.legacy_step, 9);
}

TEST_F(SkillCapCfgTest, ValuesAreRead) {
	std::vector<std::string> errors;
	const auto cfg = ParseCfg(
		R"(<skills><skill_cap start="60" remort_increment="10" full_level="25">)"
		R"(<wisdom penalty_percent="0.5" bonus_percent_per_level="0.1" bonus_max_percent="3" bonus_limit="kLevelCap">)"
		R"(<legacy_requirement base="12" step="8" period="5"/>)"
		R"(</wisdom></skill_cap></skills>)", errors);
	EXPECT_TRUE(errors.empty());
	EXPECT_EQ(cfg.start, 60);
	EXPECT_EQ(cfg.remort_increment, 10);
	EXPECT_EQ(cfg.full_level, 25);
	EXPECT_DOUBLE_EQ(cfg.penalty_percent, 0.5);
	EXPECT_DOUBLE_EQ(cfg.bonus_percent_per_level, 0.1);
	EXPECT_DOUBLE_EQ(cfg.bonus_max_percent, 3.0);
	EXPECT_EQ(cfg.bonus_limit, skill_cap::EBonusLimit::kLevelCap);
	EXPECT_EQ(cfg.legacy_base, 12);
	EXPECT_EQ(cfg.legacy_step, 8);
	EXPECT_EQ(cfg.legacy_period, 5);
}

TEST_F(SkillCapCfgTest, WrongValueKeepsItsDefault) {
	std::vector<std::string> errors;
	const auto cfg = ParseCfg(
		R"(<skills><skill_cap start="abc" full_level="0">)"
		R"(<wisdom penalty_percent="5x" bonus_limit="kSomewhere"><legacy_requirement period="0"/></wisdom>)"
		R"(</skill_cap></skills>)", errors);
	EXPECT_EQ(errors.size(), 5u);
	EXPECT_EQ(cfg.start, 80);
	EXPECT_EQ(cfg.full_level, 30);
	EXPECT_DOUBLE_EQ(cfg.penalty_percent, 5.0);
	EXPECT_EQ(cfg.bonus_limit, skill_cap::EBonusLimit::kRemortCap);
	EXPECT_EQ(cfg.legacy_period, 10);
}

TEST_F(SkillCapCfgTest, RemortCapUsesTheLoadedValues) {
	EXPECT_EQ(skill_cap::RemortCap(2), 90);
	skill_cap::Load(ParseSkillsXml(R"(<skills><skill_cap start="60" remort_increment="10"/></skills>)"));
	EXPECT_EQ(skill_cap::RemortCap(3), 90);
}

} // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
