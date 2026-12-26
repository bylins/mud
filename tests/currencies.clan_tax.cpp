// Налог в казну дружины задаёт тег <clan> валюты: tax_cap -- наибольший процент, который дружина
// может назначить (0 -- налога в этой валюте нет), tax -- процент новой дружины по умолчанию,
// tax_free -- суммы меньше этой не облагаются.
// Раньше предел был зашит в коде (50%), а новая дружина начинала с нуля.

#include <gtest/gtest.h>

#include "gameplay/economics/currencies.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include "shipped_cfg.h"

namespace {

using ClanTaxCurrencies = std::map<std::string, currencies::CurrencyInfoBuilder::ItemPtr>;

ClanTaxCurrencies BuildClanTaxCurrencies(const std::string &path) {
	parser_wrapper::DataNode doc(path);
	currencies::CurrencyInfoBuilder builder;
	ClanTaxCurrencies out;
	for (auto &node : doc.Children("currency")) {
		auto currency = builder.Build(node);
		EXPECT_TRUE(currency);
		if (currency) {
			const auto text_id = currency->GetTextId();
			out.emplace(text_id, std::move(currency));
		}
	}
	return out;
}

TEST(CurrencyClanTax, RealConfigTaxesKunasOnly) {
	REQUIRE_SHIPPED_CFG();
	// Старое поведение: куны -- предел 50%, новая дружина с нулём; прочие валюты налогом не облагаются.
	const auto all = BuildClanTaxCurrencies("cfg/economics/currencies.xml");
	ASSERT_FALSE(all.empty());
	for (const auto &[text_id, currency] : all) {
		EXPECT_EQ(currency->GetClanTax(), 0) << text_id;
		EXPECT_EQ(currency->GetClanTaxCap(), text_id == "kKuna" ? 50 : 0) << text_id;
		EXPECT_EQ(currency->GetClanTaxFree(), 100) << text_id;  // как и прежде: налог с сумм от сотни
	}
}

TEST(CurrencyClanTax, DefaultNeverExceedsCapAndCapDefaultsToZero) {
	const char *kSrc = "currencies_clan_tax_src.xml";
	{
		std::ofstream f(kSrc);
		f << R"(<currencies>)"
			 R"(<currency text_id="kKuna" vnum="0" mode="kEnabled">)"
			 R"(<permits give="1" obj="1" bank="1" transfer="1" transfer_other="1" transfer_tax="5" drop="100" />)"
			 R"(<clan tax="30" tax_cap="20" tax_free="500" />)"
			 R"(<flags locked="Y" /></currency>)"
			 R"(<currency text_id="kZlatnik" vnum="8" mode="kEnabled">)"
			 R"(<permits give="1" obj="1" bank="1" transfer="1" transfer_other="1" transfer_tax="5" drop="100" />)"
			 R"(<flags locked="N" /></currency>)"
			 R"(</currencies>)";
	}
	const auto all = BuildClanTaxCurrencies(kSrc);
	std::remove(kSrc);
	EXPECT_EQ(all.at("kKuna")->GetClanTaxCap(), 20);
	EXPECT_EQ(all.at("kKuna")->GetClanTax(), 20);     // по умолчанию не выше предела
	EXPECT_EQ(all.at("kZlatnik")->GetClanTaxCap(), 0);  // тега <clan> нет -- налога нет
	EXPECT_EQ(all.at("kZlatnik")->GetClanTax(), 0);
	EXPECT_EQ(all.at("kKuna")->GetClanTaxFree(), 500);
	EXPECT_EQ(all.at("kZlatnik")->GetClanTaxFree(), 100);  // атрибута нет -- сотня, как было
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
