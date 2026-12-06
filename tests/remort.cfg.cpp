// cfg/remort.xml: the loader keeps the defaults for whatever is missing or wrong, and the Vedun dry-run
// (RemortLoader::Validate) refuses a file with a wrong value, so a bad edit is never saved.

#include <gtest/gtest.h>

#include "gameplay/core/remort.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <fstream>
#include <string>

namespace {

const char *kRemortCfgSrc = "remort_cfg_test.xml";

parser_wrapper::DataNode ParseRemortXml(const std::string &xml) {
	{
		std::ofstream f(kRemortCfgSrc);
		f << xml;
	}
	parser_wrapper::DataNode doc(kRemortCfgSrc);
	std::remove(kRemortCfgSrc);
	return doc;
}

// Validate's error text, or "" when the file is accepted.
std::string RemortValidateError(const std::string &xml) {
	auto doc = ParseRemortXml(xml);
	const auto result = remort::RemortLoader().Validate(doc);
	return result.ok ? "" : result.error;
}

// The loader writes a process-wide config: put the defaults back after a test changes it.
class RemortCfgTest : public ::testing::Test {
 protected:
	void TearDown() override {
		remort::RemortLoader().Load(ParseRemortXml("<remort/>"));
	}
};

TEST_F(RemortCfgTest, ShippedConfigIsValid) {
	parser_wrapper::DataNode doc("cfg/remort.xml");
	const auto result = remort::RemortLoader().Validate(doc);
	EXPECT_TRUE(result.ok) << result.error;
}

TEST_F(RemortCfgTest, EmptyFileKeepsTheDefaults) {
	remort::RemortLoader().Load(ParseRemortXml("<remort/>"));
	EXPECT_FALSE(remort::IsPointsBuy());
	EXPECT_EQ(remort::CalcSkillCap(0), 80);
	EXPECT_EQ(remort::CalcSkillCap(2), 90);
	EXPECT_EQ(remort::RemortHp(), 10);
	EXPECT_EQ(remort::RemortMoves(), 82);
	EXPECT_TRUE(remort::IsObligatoryResetDue(9));
	EXPECT_FALSE(remort::IsObligatoryResetDue(10));
	EXPECT_FALSE(remort::IsObligatoryResetDue(6));
}

TEST_F(RemortCfgTest, ValuesAreRead) {
	remort::RemortLoader().Load(ParseRemortXml(
		R"(<remort>)"
		R"(<system points_buy="true"/>)"
		R"(<abilities_reset stop_obligatory_reset="4" period="2"/>)"
		R"(<skill_cap start_cap="60" increment="10"/>)"
		R"(<hp val="20"/><moves val="100"/>)"
		R"(</remort>)"));
	EXPECT_TRUE(remort::IsPointsBuy());
	EXPECT_EQ(remort::CalcSkillCap(3), 90);
	EXPECT_EQ(remort::RemortHp(), 20);
	EXPECT_EQ(remort::RemortMoves(), 100);
	EXPECT_TRUE(remort::IsObligatoryResetDue(4));
	EXPECT_FALSE(remort::IsObligatoryResetDue(3));
}

TEST_F(RemortCfgTest, WrongValueKeepsItsDefault) {
	remort::RemortLoader().Load(ParseRemortXml(
		R"(<remort><skill_cap start_cap="abc" increment="-1"/><hp val="0"/></remort>)"));
	EXPECT_EQ(remort::CalcSkillCap(1), 85);
	EXPECT_EQ(remort::RemortHp(), 10);
}

TEST_F(RemortCfgTest, ValidateAcceptsAGoodFile) {
	EXPECT_EQ(RemortValidateError(
		R"(<remort>)"
		R"(<system points_buy="N"/>)"
		R"(<abilities_reset stop_obligatory_reset="9" period="0"/>)"
		R"(<prices increment_percent="30">)"
		R"(<price remort="1" currency="kKuna" amount="0"/>)"
		R"(</prices>)"
		R"(</remort>)"), "");
}

TEST_F(RemortCfgTest, ValidateRefusesWrongNumbers) {
	EXPECT_NE(RemortValidateError(R"(<remort><skill_cap start_cap="x"/></remort>)").find("not a number"),
			  std::string::npos);
	EXPECT_NE(RemortValidateError(R"(<remort><hp val="0"/></remort>)").find("must be"), std::string::npos);
	EXPECT_NE(RemortValidateError(R"(<remort><abilities_reset period="-1"/></remort>)"), "");
	EXPECT_NE(RemortValidateError(R"(<remort><prices increment_percent="-5"/></remort>)"), "");
}

TEST_F(RemortCfgTest, ValidateRefusesBadPrices) {
	EXPECT_NE(RemortValidateError(
		R"(<remort><prices><price currency="kKuna" amount="10"/></prices></remort>)").find("required"),
		std::string::npos);
	EXPECT_NE(RemortValidateError(
		R"(<remort><prices><price remort="0" currency="kKuna" amount="10"/></prices></remort>)"), "");
	EXPECT_NE(RemortValidateError(
		R"(<remort><prices>)"
		R"(<price remort="2" currency="kKuna" amount="0"/><price remort="2" currency="kKuna" amount="0"/>)"
		R"(</prices></remort>)").find("twice"),
		std::string::npos);
	EXPECT_NE(RemortValidateError(
		R"(<remort><prices><price remort="3" amount="10"/></prices></remort>)").find("without a currency"),
		std::string::npos);
	EXPECT_NE(RemortValidateError(
		R"(<remort><prices><price remort="3" currency="kKuna" amount="-1"/></prices></remort>)"), "");
}

TEST_F(RemortCfgTest, UnknownCurrencyMattersOnlyWhenPricesAreOn) {
	// A switched-off table is a draft and charges nothing; switched on, an unknown currency would block
	// that remort, so the editor refuses it.
	EXPECT_EQ(RemortValidateError(
		R"(<remort><prices disabled="Y"><price remort="3" currency="kNoSuchCoin" amount="10"/></prices></remort>)"),
		"");
	EXPECT_NE(RemortValidateError(
		R"(<remort><prices disabled="N"><price remort="3" currency="kNoSuchCoin" amount="10"/></prices></remort>)")
		.find("unknown currency"),
		std::string::npos);
}

TEST_F(RemortCfgTest, SectionsAreTheEditableElements) {
	const remort::RemortLoader loader;
	EXPECT_EQ(loader.EditableWhat(), "remort");
	const auto elements = loader.ListElements();
	ASSERT_EQ(elements.size(), 6u);
	EXPECT_EQ(elements.front().id, "system");
	EXPECT_EQ(elements.back().id, "prices");
	EXPECT_EQ(loader.CanonicalElementId("skill_cap"), "skill_cap");
	EXPECT_EQ(loader.CanonicalElementId("price"), "");

	auto doc = ParseRemortXml(R"(<remort><hp val="10"/><moves val="82"/></remort>)");
	auto moves = loader.FindElementNode(doc, "moves");
	ASSERT_TRUE(moves);
	EXPECT_STREQ(moves.GetValue("val"), "82");
	EXPECT_FALSE(loader.FindElementNode(doc, "prices"));
}

} // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
