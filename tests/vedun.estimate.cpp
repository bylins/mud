// Vedun "e) estimate": the numbers come from the same functions the cast stages use.

#include <gtest/gtest.h>

#include "char.utilities.hpp"
#include "engine/entities/char_data.h"
#include "gameplay/affects/affect_contants.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/magic/action_estimate.h"
#include "gameplay/magic/magic.h"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/mechanics/weather.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace vedun_estimate_test {

// The XML as a loaded node. The file is only needed while it loads, so it is removed at once.
parser_wrapper::DataNode Doc(const std::string &xml) {
	const auto path = std::filesystem::temp_directory_path() / "vedun_estimate_test.xml";
	std::ofstream(path) << xml;
	parser_wrapper::DataNode node(path);
	std::filesystem::remove(path);
	return node;
}

// A spell shaped like kChillTouch: damage scaled by competence, then a heal fed by that damage.
const char *kChillTouchSpell = R"(<spell id="kChillTouch">
	<potency_roll>
		<base_skill id="kWaterMagic" low_skill_bonus="1" hi_skill_bonus="7"/>
		<base_stat id="kWis" threshold="32" weight="18"/>
	</potency_roll>
	<talent_actions>
		<action>
			<damage saving="kReflex"><amount min="0" beta="55.4572"/></damage>
			<affects saving="kStability" resist="kWater">
				<duration base="2" skill_divisor="10" min="6" max="0"/>
				<affect id="kShivering"/>
			</affects>
		</action>
		<action base="kDamage" target="kTarFightSelf">
			<points><heal min="0" beta="0.5"/></points>
		</action>
	</talent_actions>
</spell>)";

action_estimate::Inputs TwoCasters() {
	action_estimate::Inputs in;
	in.casters = {{25, 80}, {50, 200}};
	in.spread = 0.0;
	in.chain_amounts = {200, 1000};
	in.chain_affects = {1, 3};
	return in;
}

bool Has(const std::string &text, const std::string &what) {
	return text.find(what) != std::string::npos;
}

TEST(VedunEstimate, ShowsWhatTheCastWouldDo) {
	const std::string out = action_estimate::Estimate(Doc(kChillTouchSpell), TwoCasters());
	// Competence: 25/80 -> skill (75*1 + 5*7)/100 = 1.1, stat below threshold = 0; 50/200 -> skill
	// (75 + 125*7)/100 = 9.5, stat (50-32)*18/100 = 3.24.
	EXPECT_TRUE(Has(out, "1.1")) << out;
	EXPECT_TRUE(Has(out, "12.7")) << out;
	// Damage = 55.4572 * C: 61 and 707.
	EXPECT_TRUE(Has(out, "61 ")) << out;
	EXPECT_TRUE(Has(out, "707")) << out;
	// Duration: 2 + skill/10, capped at the skill-75 value (2 + 75/10 = 9) since max is unset.
	EXPECT_TRUE(Has(out, "9 h")) << out;
	// The heal starts from the damage: the assumed inputs 200 and 1000 give 100 and 500.
	EXPECT_TRUE(Has(out, "in 200")) << out;
	EXPECT_TRUE(Has(out, "100")) << out;
	EXPECT_TRUE(Has(out, "500")) << out;
}

TEST(VedunEstimate, ReportsActionsTheGameWouldDrop) {
	// <damage> without saving= throws in the parser, and the whole action list is lost.
	const std::string out = action_estimate::Estimate(Doc(R"(<spell id="kChillTouch">
		<talent_actions><action><damage><amount min="1" beta="1"/></damage></action></talent_actions>
	</spell>)"), TwoCasters());
	EXPECT_TRUE(Has(out, "do not load")) << out;
}

TEST(VedunEstimate, OnlyElementsWithActionsOrAppliesHaveOne) {
	EXPECT_TRUE(action_estimate::HasEstimate(Doc(kChillTouchSpell)));
	EXPECT_TRUE(action_estimate::HasEstimate(Doc(R"(<affect id="kBlind"><apply location="kHitroll"/></affect>)")));
	EXPECT_FALSE(action_estimate::HasEstimate(Doc(R"(<affect id="kBlind"><flags val="kAfDebuff"/></affect>)")));
}

// The estimate's duration is CalcDuration's: for a potion (an explicit maker skill) the two must give
// the same hours, before CalcDuration turns them into ticks.
TEST(VedunEstimate, DurationMatchesTheCastPath) {
	test_utils::CharacterBuilder builder;
	builder.create_new();
	auto ch = builder.get();
	constexpr int kTicksPerHour = kSecsPerMudHour / kSecsPerPlayerAffect;
	for (const int skill : {0, 40, 80, 200, 400}) {
		EXPECT_EQ(CalcDurationForSkill(ESkill::kWaterMagic, skill, 2, 10, 6, 0) * kTicksPerHour,
			CalcDuration(ch.get(), ch.get(), ESkill::kWaterMagic, 2, 10, 6, 0, skill)) << skill;
		EXPECT_EQ(CalcDurationForSkill(ESkill::kWaterMagic, skill, 1, 20, 0, 30) * kTicksPerHour,
			CalcDuration(ch.get(), ch.get(), ESkill::kWaterMagic, 1, 20, 0, 30, skill)) << skill;
	}
}

// The estimate shows the target count as the lowest and highest dice totals; a real roll lands in
// between.
TEST(VedunEstimate, AreaRangeContainsEveryRoll) {
	talents_actions::Actions actions;
	auto list = Doc(R"(<talent_actions><action><damage saving="kReflex"/><area><targets skill_divisor="20" dice_size="3" min="1" max="6" stat_weight="0.5"/></area></action></talent_actions>)");
	ASSERT_EQ(actions.TryBuild(list), "");
	const auto &area = actions.list().front().GetArea();
	for (const int skill : {10, 80, 200}) {
		const int dice = area.DiceCount(skill);
		const int lo = area.TargetsForDice(dice > 0 ? dice : 0, 2.0);
		const int hi = area.TargetsForDice(dice * area.dice_size, 2.0);
		for (int i = 0; i < 200; ++i) {
			const int n = area.CalcTargetsQuantity(skill, 2.0);
			EXPECT_GE(n, lo);
			EXPECT_LE(n, hi);
		}
	}
}

// Without a skill CalcExtraHits gives the extra hits only by prob, so prob 0 means a single hit.
TEST(VedunEstimate, HitsWithoutSkillFollowProb) {
	const std::string out = action_estimate::Estimate(Doc(R"(<spell id="kChillTouch">
		<talent_actions><action><damage saving="kReflex"><amount min="1" beta="1"/>
			<hits skill_divisor="10" max="3" prob="0"/></damage></action></talent_actions>
	</spell>)"), TwoCasters());
	EXPECT_FALSE(Has(out, "1..4")) << out;
	EXPECT_TRUE(Has(out, "hits")) << out;
}

// An affect runs its actions with no spell: without <duration skill=> the duration is flat.
TEST(VedunEstimate, AffectDurationIgnoresTheSameNamedSpell) {
	const std::string out = action_estimate::Estimate(Doc(R"(<affect id="kBlind"><actions><action>
		<affects><duration base="4" skill_divisor="10" min="0" max="20"/><affect id="kHaste"/></affects>
	</action></actions></affect>)"), TwoCasters());
	EXPECT_TRUE(Has(out, "4 h")) << out;
	EXPECT_FALSE(Has(out, "11 h")) << out;
}

// The NPC multiplier is the caster's, and the engine reads it on <heal> only.
TEST(VedunEstimate, NamesTheNpcCasterMultiplier) {
	const std::string out = action_estimate::Estimate(Doc(R"(<spell id="kChillTouch">
		<talent_actions><action><points><heal min="10" beta="1"/><moves min="5" beta="1"/></points>
		</action></talent_actions>
	</spell>)"), TwoCasters());
	EXPECT_TRUE(Has(out, "cast by an NPC: heal x2.00\r\n")) << out;
}

// Several random affects: one of them, with the action's own applies.
TEST(VedunEstimate, RandomAffectsShowTheActionsApplies) {
	const std::string out = action_estimate::Estimate(Doc(R"(<spell id="kChillTouch">
		<talent_actions><action><affects saving="kReflex">
			<duration base="2" skill_divisor="0" min="0" max="0"/>
			<apply id="kBlind" location="kHitroll" random="Y"><modifier min="-3" beta="0" factor="1"/></apply>
			<apply id="kSilence" location="kNone" random="Y"/>
		</affects></action></talent_actions>
	</spell>)"), TwoCasters());
	EXPECT_TRUE(Has(out, "one of the random picks")) << out;
	EXPECT_TRUE(Has(out, "kBlind kHitroll (random pick)")) << out;
	EXPECT_TRUE(Has(out, "kSilence (random pick): a flag")) << out;
}

// Load errors of an unsaved edit are shown in the estimate, not written to the log.
TEST(VedunEstimate, ShowsLoadErrorsInsteadOfLoggingThem) {
	const std::string out = action_estimate::Estimate(Doc(R"(<spell id="kChillTouch">
		<talent_actions><action><affects><duration base="2" skill_divisor="0" min="0" max="0"/>
			<affect id="kNoSuchAffect"/></affects></action></talent_actions>
	</spell>)"), TwoCasters());
	EXPECT_TRUE(Has(out, "Load error")) << out;
	EXPECT_TRUE(Has(out, "kNoSuchAffect")) << out;
	EXPECT_EQ(ErrLogCapture::Current(), nullptr);
}

TEST(VedunEstimate, DispelThresholdIsTheContestFormula) {
	EXPECT_EQ(DispelThreshold(10.0, 10.0, 50), 50);    // equal strength: the bonus decides
	EXPECT_EQ(DispelThreshold(15.0, 10.0, 50), 70);    // 4 points per competence point
	EXPECT_EQ(DispelThreshold(40.0, 10.0, 50), 95);    // ceiling
	EXPECT_EQ(DispelThreshold(0.0, 40.0, 50), 5);      // floor
}

}  // namespace vedun_estimate_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
