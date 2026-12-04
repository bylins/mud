// Какой валютой может быть номинал предмета-денег -- issue #4296.
//
// OLC предлагал зашитый список «0 куны, 1 слава, 2 гривны, 3 снежинки», а в предмет писал номер
// как внум валюты. По конфигу 3 -- бронзовые гривны, снежинки -- 9, так что «снежинки» давали
// гривны; слава в списке была, хотя предметом она быть не должна, а прочих валют не было вовсе.
// Теперь и список, и проверка ввода идут от currencies::CanBeMoneyObject по настоящему конфигу.

#include <gtest/gtest.h>

#include "gameplay/economics/currencies.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <string>

namespace {

std::map<std::string, bool> Verdicts(const std::string &path) {
	parser_wrapper::DataNode doc(path);
	currencies::CurrencyInfoBuilder builder;
	std::map<std::string, bool> out;
	for (auto &node : doc.Children("currency")) {
		const auto currency = builder.Build(node);
		EXPECT_TRUE(currency);
		if (currency) {
			out[currency->GetTextId()] = currencies::CanBeMoneyObject(*currency);
		}
	}
	return out;
}

TEST(CurrencyMoneyObject, RealConfigAllowsEverythingButGlory) {
	const auto verdicts = Verdicts("cfg/economics/currencies.xml");
	ASSERT_FALSE(verdicts.empty());
	for (const auto &[text_id, allowed] : verdicts) {
		EXPECT_EQ(allowed, text_id != "kGlory") << text_id;
	}
	// Ровно та валюта, на которой споткнулся #4296, и та, что оказалась под её номером.
	EXPECT_TRUE(verdicts.at("kSnowflake"));
	EXPECT_TRUE(verdicts.at("kBronzeGrivna"));
	EXPECT_TRUE(verdicts.at("kKuna"));
}

TEST(CurrencyMoneyObject, DisabledCurrencyIsNotOffered) {
	const char *kSrc = "currencies_money_object_src.xml";
	{
		std::ofstream f(kSrc);
		f << R"(<currencies>)"
			 R"(<currency text_id="kSnowflake" vnum="9" mode="kDisabled"><flags locked="N" /></currency>)"
			 R"(<currency text_id="kZlatnik" vnum="8" mode="kTesting"><flags locked="N" /></currency>)"
			 R"(</currencies>)";
	}
	const auto verdicts = Verdicts(kSrc);
	std::remove(kSrc);
	EXPECT_FALSE(verdicts.at("kSnowflake"));
	EXPECT_TRUE(verdicts.at("kZlatnik"));
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
