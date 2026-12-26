// Проверка флагов стадий заклинания против секций его действий -- issue #4220.
//
// kDeathAura грузилась с kMagAffects без <affects>, kAuraOfEvil -- с kMagManual без обработчика:
// обе творились и ничего не делали, а загрузчик молчал. Теперь он пишет такие расхождения в лог
// (FindStageFlagMismatches), в обе стороны, но конфиг не отвергает.

#include <gtest/gtest.h>

#include "gameplay/magic/spells_info.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <fstream>
#include <set>
#include <string>
#include "shipped_cfg.h"

namespace {

const char *kSpellSrc = "spells_stage_flags_src.xml";

// Одно заклинание из строки XML (содержимое <spell>), разобранное настоящим билдером.
spells::SpellInfoBuilder::ItemPtr ParseOne(const std::string &spell_xml) {
	{
		std::ofstream f(kSpellSrc);
		f << "<spells>" << spell_xml << "</spells>";
	}
	parser_wrapper::DataNode doc(kSpellSrc);
	spells::SpellInfoBuilder builder;
	spells::SpellInfoBuilder::ItemPtr result;
	for (auto &node : doc.Children("spell")) {
		result = builder.Build(node);
	}
	std::remove(kSpellSrc);
	return result;
}

// Секции в том виде, в каком они лежат в боевом конфиге: урезанные парсер действий не принимает.
const std::string kDamage =
	R"(<damage saving="kReflex"><amount min="0" beta="4.6" weight="1" /></damage>)";
const std::string kAffects =
	R"(<affects saving="kWill" resist="kImmunity"><duration base="4" skill_divisor="13" min="4" max="0" />)"
	R"(<affect id="kBlind" /></affects>)";

std::vector<std::string> Check(const std::string &spell_xml) {
	const auto spell = ParseOne(spell_xml);
	EXPECT_TRUE(spell);
	return spell ? spells::FindStageFlagMismatches(*spell) : std::vector<std::string>{};
}

TEST(SpellStageFlags, MatchingFlagsAndSectionsAreQuiet) {
	EXPECT_TRUE(Check(R"(<spell id="kMagicMissile" mode="kEnabled"><flags val="kMagDamage|kMagAffects" />)"
					  R"(<talent_actions><action>)" + kDamage + kAffects + R"(</action></talent_actions></spell>)").empty());
}

TEST(SpellStageFlags, FlagWithoutSectionIsReported) {
	// Как у kDeathAura: kMagAffects, а <affects> нет ни в одном действии.
	const auto out = Check(R"(<spell id="kDeathAura" mode="kEnabled"><flags val="kMagGroups|kMagAffects" />)"
						   R"(<talent_actions><action><area><targets min="1" max="-1" /></area></action>)"
						   R"(</talent_actions></spell>)");
	ASSERT_EQ(out.size(), 1u);
	EXPECT_NE(out[0].find("kMagAffects"), std::string::npos);
	EXPECT_NE(out[0].find("<affects>"), std::string::npos);
}

TEST(SpellStageFlags, ManualFlagWithoutHandlerIsReported) {
	// Как у kAuraOfEvil: kMagManual, а действий нет вовсе.
	const auto out = Check(R"(<spell id="kAuraOfEvil" mode="kEnabled"><flags val="kMagManual" /></spell>)");
	ASSERT_EQ(out.size(), 1u);
	EXPECT_NE(out[0].find("<manual_cast>"), std::string::npos);
}

TEST(SpellStageFlags, SectionInFirstActionWithoutFlagIsReported) {
	const auto out = Check(R"(<spell id="kAcidArrow" mode="kEnabled"><flags val="kMagDamage" />)"
						   R"(<talent_actions><action>)" + kDamage + kAffects + R"(</action></talent_actions></spell>)");
	ASSERT_EQ(out.size(), 1u);
	EXPECT_NE(out[0].find("never runs"), std::string::npos);
	EXPECT_NE(out[0].find("kMagAffects"), std::string::npos);
}

TEST(SpellStageFlags, ManualHandlerCoversEverything) {
	// Ручной обработчик сам решает, что делать с секциями: ни флаг без секции, ни секция без флага.
	EXPECT_TRUE(Check(R"(<spell id="kHolystrike" mode="kEnabled"><flags val="kMagManual|kMagPoints" />)"
					  R"(<talent_actions><action>)" + kDamage
					  + R"(<manual_cast handler="SpellHolystrike" /></action></talent_actions></spell>)").empty());
}

TEST(SpellStageFlags, RoomSpellSectionsNeedNoFlag) {
	// Комнатный путь читает секции сам.
	EXPECT_TRUE(Check(R"(<spell id="kRoomLight" mode="kEnabled"><flags val="kMagRoom" />)"
					  R"(<talent_actions><action>)" + kAffects + R"(</action></talent_actions></spell>)").empty());
}

TEST(SpellStageFlags, ServiceAndDisabledSpellsAreSkipped) {
	EXPECT_TRUE(Check(R"(<spell id="kHide" mode="kService"><flags val="kMagManual" /></spell>)").empty());
	EXPECT_TRUE(Check(R"(<spell id="kSneak" mode="kDisabled"><flags val="kMagManual" /></spell>)").empty());
	EXPECT_FALSE(Check(R"(<spell id="kCamouflage" mode="kTesting"><flags val="kMagManual" /></spell>)").empty());
}

TEST(SpellStageFlags, RealConfigReportsOnlyKnownSpells) {
	REQUIRE_SHIPPED_CFG();
	// Боевой cfg/spells.xml после чистки #4220: расхождений нет. Появилось -- значит, заклинание
	// творится и молча не делает части работы.
	parser_wrapper::DataNode doc(std::string("cfg/spells.xml"));
	spells::SpellInfoBuilder builder;
	std::set<std::string> reported;
	for (auto &node : doc.Children("spell")) {
		const auto spell = builder.Build(node);
		ASSERT_TRUE(spell);
		if (!spells::FindStageFlagMismatches(*spell).empty()) {
			reported.insert(NAME_BY_ITEM<ESpell>(spell->GetId()));
		}
	}
	// Пусто: каждое творимое заклинание делает то, что обещают его флаги.
	EXPECT_TRUE(reported.empty()) << "first: " << (reported.empty() ? "" : *reported.begin());
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
