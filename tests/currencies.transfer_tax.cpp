// Налог с банковского перевода берётся из конфига валюты: transfer_tax процентов, но не меньше
// transfer_tax_min. Раньше в коде были зашиты 5% и минимум 5 кун, а конфиг не читался вовсе.

#include <gtest/gtest.h>

#include "gameplay/economics/currencies.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <string>

namespace {

using Currencies = std::map<std::string, currencies::CurrencyInfoBuilder::ItemPtr>;

Currencies Build(const std::string &path) {
	parser_wrapper::DataNode doc(path);
	currencies::CurrencyInfoBuilder builder;
	Currencies out;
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

Currencies BuildFrom(const std::string &xml) {
	const char *kSrc = "currencies_transfer_tax_src.xml";
	{
		std::ofstream f(kSrc);
		f << "<currencies>" << xml << "</currencies>";
	}
	auto out = Build(kSrc);
	std::remove(kSrc);
	return out;
}

TEST(CurrencyTransferTax, RealConfigKeepsTheOldKunaTax) {
	// Конфиг даёт кунам те же 5% с минимумом 5, что были зашиты в коде.
	const auto all = Build("cfg/economics/currencies.xml");
	const auto &kuna = *all.at("kKuna");
	EXPECT_EQ(kuna.GetTransferTax(1), 5);
	EXPECT_EQ(kuna.GetTransferTax(100), 5);
	EXPECT_EQ(kuna.GetTransferTax(119), 5);
	EXPECT_EQ(kuna.GetTransferTax(1000), 50);
}

TEST(CurrencyTransferTax, PercentAndMinimumComeFromConfig) {
	const auto all = BuildFrom(
		R"(<currency text_id="kZlatnik" vnum="8" mode="kEnabled">)"
		R"(<permits give="1" obj="1" bank="1" transfer="1" transfer_other="1" transfer_tax="25" transfer_tax_min="40" drop="100" clan_tax="25" />)"
		R"(<flags locked="N" /></currency>)"
		R"(<currency text_id="kNogata" vnum="7" mode="kEnabled">)"
		R"(<permits give="1" obj="1" bank="1" transfer="1" transfer_other="1" transfer_tax="10" transfer_tax_min="0" drop="100" clan_tax="25" />)"
		R"(<flags locked="N" /></currency>)");
	const auto &zlatnik = *all.at("kZlatnik");
	EXPECT_EQ(zlatnik.GetTransferTax(100), 40);    // 25 меньше минимума
	EXPECT_EQ(zlatnik.GetTransferTax(1000), 250);
	const auto &nogata = *all.at("kNogata");
	EXPECT_EQ(nogata.GetTransferTax(5), 0);        // минимум 0 -- мелочь переводится без налога
	EXPECT_EQ(nogata.GetTransferTax(100), 10);
}

TEST(CurrencyTransferTax, MinimumDefaultsToFiveAndIsNeverNegative) {
	const auto all = BuildFrom(
		R"(<currency text_id="kZlatnik" vnum="8" mode="kEnabled">)"
		R"(<permits give="1" obj="1" bank="1" transfer="1" transfer_other="1" transfer_tax="5" drop="100" clan_tax="25" />)"
		R"(<flags locked="N" /></currency>)"
		R"(<currency text_id="kNogata" vnum="7" mode="kEnabled">)"
		R"(<permits give="1" obj="1" bank="1" transfer="1" transfer_other="1" transfer_tax="0" transfer_tax_min="-10" drop="100" clan_tax="25" />)"
		R"(<flags locked="N" /></currency>)");
	EXPECT_EQ(all.at("kZlatnik")->GetTransferTax(10), 5);   // атрибута нет -- минимум 5
	EXPECT_EQ(all.at("kNogata")->GetTransferTax(10), 0);    // отрицательный минимум срезан до 0
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
