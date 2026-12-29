// Цена перевоплощения, потеря при смерти и однократный пересчет перевоплощений
// (cfg/experience_table.xml: remort_surcharge, death_loss, remort_conversion).

#include <gtest/gtest.h>

#include "gameplay/core/experience.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <fstream>
#include <string>

namespace experience_remort_rework_test {

const char *kCfgSrc = "experience_remort_rework_src.xml";

// Множители перевоплощений как в lib.template/cfg: 1/1 ... 1/0.05, всего 16.
const char *kCoefficients =
	R"(<remort_coefficients>)"
	R"(<coefficient remort="0" numerator="1.0" denominator="1"/>)"
	R"(<coefficient remort="1" numerator="1.0" denominator="0.9"/>)"
	R"(<coefficient remort="2" numerator="1.0" denominator="0.8"/>)"
	R"(<coefficient remort="3" numerator="1.0" denominator="0.7"/>)"
	R"(<coefficient remort="4" numerator="1.0" denominator="0.6"/>)"
	R"(<coefficient remort="5" numerator="1.0" denominator="0.5"/>)"
	R"(<coefficient remort="6" numerator="1.0" denominator="0.4"/>)"
	R"(<coefficient remort="7" numerator="1.0" denominator="0.3"/>)"
	R"(<coefficient remort="8" numerator="1.0" denominator="0.2"/>)"
	R"(<coefficient remort="9" numerator="1.0" denominator="0.1"/>)"
	R"(<coefficient remort="10" numerator="1.0" denominator="0.09"/>)"
	R"(<coefficient remort="11" numerator="1.0" denominator="0.08"/>)"
	R"(<coefficient remort="12" numerator="1.0" denominator="0.07"/>)"
	R"(<coefficient remort="13" numerator="1.0" denominator="0.06"/>)"
	R"(<coefficient remort="14" numerator="1.0" denominator="0.05"/>)"
	R"(<coefficient remort="15" numerator="1.0" denominator="0.05"/>)"
	R"(</remort_coefficients>)"
	R"(<level_exp_tables><level_table id="kWarriorTable">)"
	R"(<level_exp level="0" exp="0"/><level_exp level="1" exp="1"/>)"
	R"(</level_table></level_exp_tables>)";

const char *kNewRules =
	R"(<remort_surcharge>)"
	R"(<band from="12" to="30" step="0.01"/>)"
	R"(<band from="31" to="60" step="0.03"/>)"
	R"(<band from="61" to="150" step="0.06"/>)"
	R"(</remort_surcharge>)"
	R"(<death_loss from="30" base="6" step="0.05"/>)"
	R"(<remort_conversion enabled="N" protect="30" glory_per_remort="280" glory_round="100"/>)";

void LoadTable(const std::string &extra) {
	std::ofstream f(kCfgSrc);
	f << "<experience_table>" << kCoefficients << extra << "</experience_table>";
	f.close();
	parser_wrapper::DataNode doc(kCfgSrc);
	experience::ExperienceTableLoader().Load(doc);
	std::remove(kCfgSrc);
}

}  // namespace experience_remort_rework_test

using namespace experience_remort_rework_test;

// Без новых разделов все как раньше.
TEST(ExperienceRemortRework, WithoutSectionsNothingChanges) {
	LoadTable("");
	EXPECT_DOUBLE_EQ(1.0, experience::RemortSurcharge(50));
	EXPECT_DOUBLE_EQ(1.0, experience::KillExpRemortDivisor(17));
	EXPECT_DOUBLE_EQ(1.5, experience::KillExpRemortDivisor(18));
	EXPECT_DOUBLE_EQ(3.0, experience::DeathLossDivisor(0));
	EXPECT_DOUBLE_EQ(5.0, experience::DeathLossDivisor(12));
	EXPECT_DOUBLE_EQ(6.0, experience::DeathLossDivisor(70));
	EXPECT_EQ(99, experience::ConvertRemort(99));
}

TEST(ExperienceRemortRework, SurchargeBands) {
	LoadTable(kNewRules);
	EXPECT_DOUBLE_EQ(1.0, experience::RemortSurcharge(11));
	EXPECT_NEAR(1.01, experience::RemortSurcharge(12), 1e-9);
	EXPECT_NEAR(1.19, experience::RemortSurcharge(30), 1e-9);
	EXPECT_NEAR(2.09, experience::RemortSurcharge(60), 1e-9);
	EXPECT_NEAR(4.37, experience::RemortSurcharge(98), 1e-9);
	// потолок 150: последняя полоса тянется дальше 99-го
	EXPECT_NEAR(5.69, experience::RemortSurcharge(120), 1e-9);
	EXPECT_NEAR(7.43, experience::RemortSurcharge(149), 1e-9);
}

TEST(ExperienceRemortRework, DeathLossLine) {
	LoadTable(kNewRules);
	EXPECT_DOUBLE_EQ(3.0, experience::DeathLossDivisor(4));
	EXPECT_DOUBLE_EQ(4.0, experience::DeathLossDivisor(5));
	EXPECT_DOUBLE_EQ(6.0, experience::DeathLossDivisor(29));
	EXPECT_DOUBLE_EQ(6.0, experience::DeathLossDivisor(30));
	EXPECT_NEAR(7.0, experience::DeathLossDivisor(50), 1e-9);
	EXPECT_NEAR(8.0, experience::DeathLossDivisor(70), 1e-9);
	EXPECT_NEAR(9.0, experience::DeathLossDivisor(90), 1e-9);
	EXPECT_NEAR(9.45, experience::DeathLossDivisor(99), 1e-9);
	EXPECT_NEAR(12.0, experience::DeathLossDivisor(150), 1e-9);
}

TEST(ExperienceRemortRework, ConversionKeepsUpTo30) {
	LoadTable(kNewRules);
	for (int r = 0; r <= 30; ++r) {
		EXPECT_EQ(r, experience::ConvertRemort(r));
	}
}

TEST(ExperienceRemortRework, ConversionAbove30) {
	LoadTable(kNewRules);
	EXPECT_EQ(30, experience::ConvertRemort(31));
	EXPECT_EQ(34, experience::ConvertRemort(35));
	EXPECT_EQ(38, experience::ConvertRemort(40));
	EXPECT_EQ(45, experience::ConvertRemort(50));
	EXPECT_EQ(52, experience::ConvertRemort(60));
	EXPECT_EQ(58, experience::ConvertRemort(70));
	EXPECT_EQ(64, experience::ConvertRemort(80));
	EXPECT_EQ(69, experience::ConvertRemort(90));
	EXPECT_EQ(74, experience::ConvertRemort(99));
}

TEST(ExperienceRemortRework, ConversionGloryRoundsToHundreds) {
	LoadTable(kNewRules);
	EXPECT_EQ(0, experience::RemortConversionGlory(0));
	EXPECT_EQ(300, experience::RemortConversionGlory(1));   // 280
	EXPECT_EQ(600, experience::RemortConversionGlory(2));   // 560
	EXPECT_EQ(1400, experience::RemortConversionGlory(5));  // 1400
	EXPECT_EQ(1700, experience::RemortConversionGlory(6));  // 1680
	EXPECT_EQ(3400, experience::RemortConversionGlory(12)); // 3360
	EXPECT_EQ(7000, experience::RemortConversionGlory(25)); // 7000
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
