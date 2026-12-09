// #4339: the skill cap from wisdom. Under proportional stat growth (points_buy) only the top start stat
// grows +1 per remort, so the legacy requirement (about +0.9 wisdom per remort) found a huge wisdom
// shortage in, say, a warrior and pushed the cap down to a negative number. Now the remort system says
// how much wisdom is due: what the character would have had, created with the class's most wisdom.

#include <gtest/gtest.h>

#include "engine/db/global_objects.h"
#include "engine/entities/char_player.h"   // START_STATS_TOTAL
#include "gameplay/classes/pc_classes_info.h"
#include "gameplay/core/genchar.h"
#include "gameplay/core/remort.h"
#include "gameplay/skills/skill_cap.h"
#include "gameplay/skills/skills.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <fstream>
#include <string>

namespace {

const char *kWisdomCapRemortSrc = "wisdom_cap_remort.xml";

// The <skill_cap> parameters from a <skills> document.
void LoadSkillCapCfg(const std::string &xml) {
	{
		std::ofstream f(kWisdomCapRemortSrc);
		f << xml;
	}
	parser_wrapper::DataNode doc(kWisdomCapRemortSrc);
	std::remove(kWisdomCapRemortSrc);
	skill_cap::Load(doc);
}

void LoadRemortCfg(const std::string &xml) {
	{
		std::ofstream f(kWisdomCapRemortSrc);
		f << xml;
	}
	parser_wrapper::DataNode doc(kWisdomCapRemortSrc);
	std::remove(kWisdomCapRemortSrc);
	remort::RemortLoader().Load(doc);
}

class WisdomCap : public ::testing::Test {
 protected:
	static void SetUpTestSuite() {
		// Reload, not Load: a second Init of the container is ignored.
		parser_wrapper::DataNode doc(std::string("cfg/classes/pc_classes.xml"));
		classes::ClassesLoader().Reload(doc);
	}

	void TearDown() override {
		LoadRemortCfg("<remort/>");   // the defaults: legacy stat growth
		LoadSkillCapCfg("<skills/>");
	}

	// Level 30; skill cap at remort 50 is 80 + 5 * 50 = 330.
	// A real Player: plain CharData (the test builder's) keeps no start stats.
	CharData::shared_ptr Warrior(int remort, int wis) {
		auto ch = std::make_shared<Player>();
		ch->player_specials = std::make_shared<player_special_data>();
		ch->set_class(ECharClass::kWarrior);
		ch->set_level(30);
		ch->set_wis(wis);
		ch->set_remort(remort);
		// a warrior who put the points into strength: strength is the top start stat
		const int start[START_STATS_TOTAL] = {25, 20, 10, 10, 20, 10};   // str dex int wis con cha
		for (int i = 0; i < START_STATS_TOTAL; ++i) {
			ch->set_start_stat(i, start[i]);
		}
		return ch;
	}
};

TEST_F(WisdomCap, ExpectedWisdomFollowsTheTopStartStat) {
	LoadRemortCfg(R"(<remort><system points_buy="true"/></remort>)");
	// wisdom raised to the warrior's gen_max 15; strength 25 stays the top stat:
	// floor((25 + 50) * 15 / 25) = 45
	EXPECT_EQ(remort::ExpectedBaseStat(Warrior(50, 30).get(), EBaseStat::kWis), 45);

	LoadRemortCfg("<remort/>");
	// legacy: gen_max + remort
	EXPECT_EQ(remort::ExpectedBaseStat(Warrior(50, 30).get(), EBaseStat::kWis), 65);
}

TEST_F(WisdomCap, ProportionalGrowthNoLongerSinksTheCap) {
	LoadRemortCfg(R"(<remort><system points_buy="true"/></remort>)");
	// the warrior's real wisdom at remort 50 is floor(75 * 10 / 25) = 30; 15 short of 45 -> -75%
	EXPECT_EQ(CalcSkillWisdomCap(Warrior(50, 30).get()), 82);
}

TEST_F(WisdomCap, WornWisdomRemovesThePenalty) {
	LoadRemortCfg(R"(<remort><system points_buy="true"/></remort>)");
	auto ch = Warrior(50, 30);
	ch->set_wis_add(15);
	EXPECT_EQ(CalcSkillWisdomCap(ch.get()), 330);
	ch->set_wis_add(40);   // the bonus for extra wisdom never goes above the remort cap
	EXPECT_EQ(CalcSkillWisdomCap(ch.get()), 330);
}

TEST_F(WisdomCap, SkillsUpToTheNoviceThresholdTrainWithoutPenalty) {
	LoadRemortCfg(R"(<remort><system points_buy="true"/></remort>)");
	// 35 short: -175% would be below zero; the cap stops at 75
	EXPECT_EQ(CalcSkillWisdomCap(Warrior(50, 10).get()), 75);

	// a low level cap is not raised to 75 either: level 3 gives 330 * 3 / 30 = 33
	auto ch = Warrior(50, 10);
	ch->set_level(3);
	EXPECT_EQ(CalcSkillWisdomCap(ch.get()), 33);
}

TEST_F(WisdomCap, LegacySystemKeepsItsFormula) {
	LoadRemortCfg("<remort/>");
	// requirement min(10 + 50 / 10 * 9, 100) = 55; 5 short -> -25%
	EXPECT_EQ(CalcSkillWisdomCap(Warrior(50, 50).get()), 247);
	// the novice threshold holds under the legacy growth too
	EXPECT_EQ(CalcSkillWisdomCap(Warrior(50, 10).get()), 75);
}

TEST_F(WisdomCap, ParametersComeFromSkillsXml) {
	LoadRemortCfg("<remort/>");
	LoadSkillCapCfg(
		R"(<skills><skill_cap start="100" remort_increment="2" full_level="20">)"
		R"(<wisdom penalty_percent="0.5"><legacy_requirement base="20" step="1" period="1"/></wisdom>)"
		R"(</skill_cap></skills>)");
	// remort cap 100 + 2 * 50 = 200; level 30 of full_level 20 -> 200 * 30 / 20 = 300 before wisdom;
	// requirement 20 + 50 = 70, wisdom 50 -> 20 short at 0.5% each = -10% -> 270
	EXPECT_EQ(CalcSkillWisdomCap(Warrior(50, 50).get()), 270);
}

TEST_F(WisdomCap, BonusLimitAtTheLevelCap) {
	LoadRemortCfg(R"(<remort><system points_buy="true"/></remort>)");
	auto ch = Warrior(50, 30);
	ch->set_level(28);
	ch->set_wis_add(25);   // 10 extra points: +50% of the level cap 330 * 28 / 30 = 308
	EXPECT_EQ(CalcSkillWisdomCap(ch.get()), 330);   // kRemortCap (default)
	LoadSkillCapCfg(R"(<skills><skill_cap><wisdom bonus_limit="kLevelCap"/></skill_cap></skills>)");
	EXPECT_EQ(CalcSkillWisdomCap(ch.get()), 308);
}

} // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
