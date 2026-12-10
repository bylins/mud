// Число и название валюты: "25464 очка славы", а не "очки" (на 2-4 бралось множественное число
// для всех валют). Существительное после 2-4 стоит в родительном единственного; у женского рода
// прилагательное перед ним -- во множественном ("3 медные гривны"), поэтому женский род берет
// именительный множественного, средний и мужской -- родительный единственного.

#include <gtest/gtest.h>

#include "gameplay/economics/currencies.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <fstream>
#include <string>

namespace {

const char *kNamesSrc = "currencies_name_with_amount_msg.xml";
const char *kCurrenciesSrc = "currencies_name_with_amount_src.xml";

void WriteName(std::ofstream &f, const char *id, const char *gender, const char *sg_nom, const char *sg_gen,
			   const char *pl_nom, const char *pl_gen) {
	f << "<msg_sheaf id=\"" << id << "\"><name gender=\"" << gender << "\" search=\"" << id << "\">"
	  << "<singular><case id=\"kNom\" val=\"" << sg_nom << "\"/><case id=\"kGen\" val=\"" << sg_gen << "\"/>"
	  << "<case id=\"kDat\" val=\"-\"/><case id=\"kAcc\" val=\"" << sg_nom << "\"/><case id=\"kIns\" val=\"-\"/>"
	  << "<case id=\"kPre\" val=\"-\"/></singular>"
	  << "<plural><case id=\"kNom\" val=\"" << pl_nom << "\"/><case id=\"kGen\" val=\"" << pl_gen << "\"/>"
	  << "<case id=\"kDat\" val=\"-\"/><case id=\"kAcc\" val=\"" << pl_nom << "\"/><case id=\"kIns\" val=\"-\"/>"
	  << "<case id=\"kPre\" val=\"-\"/></plural></name></msg_sheaf>";
}

class CurrencyNameWithAmount : public ::testing::Test {
 protected:
	void SetUp() override {
		{
			std::ofstream f(kNamesSrc);
			f << "<currency_msg>";
			WriteName(f, "kGlory", "kNeutral", "очко славы", "очка славы", "очки славы", "очков славы");
			WriteName(f, "kCopperGrivna", "kFemale", "медная гривна", "медной гривны", "медные гривны", "медных гривен");
			WriteName(f, "kMagicIce", "kMale", "осколок волшебного льда", "осколка волшебного льда",
					  "осколки волшебного льда", "осколков волшебного льда");
			f << "</currency_msg>";
		}
		{
			std::ofstream f(kCurrenciesSrc);
			f << "<currencies>"
				 "<currency text_id=\"kGlory\" vnum=\"1\" mode=\"kEnabled\"><flags locked=\"N\"/></currency>"
				 "<currency text_id=\"kCopperGrivna\" vnum=\"2\" mode=\"kEnabled\"><flags locked=\"N\"/></currency>"
				 "<currency text_id=\"kMagicIce\" vnum=\"3\" mode=\"kEnabled\"><flags locked=\"N\"/></currency>"
				 "</currencies>";
		}
		currencies::CurrencyNamesLoader().Load(parser_wrapper::DataNode(kNamesSrc));
	}

	void TearDown() override {
		std::remove(kNamesSrc);
		std::remove(kCurrenciesSrc);
	}

	static std::string Name(const std::string &text_id, long amount) {
		parser_wrapper::DataNode doc(kCurrenciesSrc);
		currencies::CurrencyInfoBuilder builder;
		for (auto &node : doc.Children("currency")) {
			const auto currency = builder.Build(node);
			if (currency && currency->GetTextId() == text_id) {
				return currency->GetNameWithAmount(amount, grammar::ECase::kNom);
			}
		}
		return "<no currency>";
	}
};

TEST_F(CurrencyNameWithAmount, Neutral) {
	EXPECT_EQ(Name("kGlory", 1), "очко славы");
	EXPECT_EQ(Name("kGlory", 3), "очка славы");
	EXPECT_EQ(Name("kGlory", 25464), "очка славы");
	EXPECT_EQ(Name("kGlory", 5), "очков славы");
	EXPECT_EQ(Name("kGlory", 12), "очков славы");
	EXPECT_EQ(Name("kGlory", 21), "очко славы");
}

TEST_F(CurrencyNameWithAmount, Female) {
	EXPECT_EQ(Name("kCopperGrivna", 1), "медная гривна");
	EXPECT_EQ(Name("kCopperGrivna", 3), "медные гривны");
	EXPECT_EQ(Name("kCopperGrivna", 14), "медных гривен");
	EXPECT_EQ(Name("kCopperGrivna", 22), "медные гривны");
}

TEST_F(CurrencyNameWithAmount, Male) {
	EXPECT_EQ(Name("kMagicIce", 2), "осколка волшебного льда");
	EXPECT_EQ(Name("kMagicIce", 49), "осколков волшебного льда");
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
