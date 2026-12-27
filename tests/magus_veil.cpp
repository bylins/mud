// issue.magus-veil: the Veil of the Beyond -- the <resource_absorb> split of a hit, its parse and patchable
// fields, the patchable affect duration, and feat charges (<timed charges=>).

#include "gameplay/abilities/feat_timer.h"
#include "gameplay/abilities/talents_actions.h"
#include "gameplay/magic/magic.h"
#include "utils/parser_wrapper.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <fstream>
#include <optional>
#include <string>

namespace magus_veil_test {

using talents_actions::EAction;
using talents_actions::EFieldModOp;
using talents_actions::SplitResourceAbsorb;

// ---- the split -----------------------------------------------------------------------------------------

TEST(ResourceAbsorbSplit, EnoughManaPaysTheWholeShare) {
	// 100 damage, 80% from mana at 5 mana a point: 80 absorbed for 400 mana, 20 lands.
	const auto split = SplitResourceAbsorb(100, 80.0, 5.0, 1000);
	EXPECT_EQ(split.absorbed, 80);
	EXPECT_EQ(split.spent, 400);
}

TEST(ResourceAbsorbSplit, ShortOfManaTheRestLandsOnTheBearer) {
	// Only 100 mana: it covers 20 points, the other 60 of the share land with the 20% remainder.
	const auto split = SplitResourceAbsorb(100, 80.0, 5.0, 100);
	EXPECT_EQ(split.absorbed, 20);
	EXPECT_EQ(split.spent, 100);
}

TEST(ResourceAbsorbSplit, NoManaAbsorbsNothing) {
	const auto split = SplitResourceAbsorb(100, 80.0, 5.0, 0);
	EXPECT_EQ(split.absorbed, 0);
	EXPECT_EQ(split.spent, 0);
}

TEST(ResourceAbsorbSplit, LeftoverBelowOnePointIsKept) {
	// 7 mana at cost 5 buys one point; the 2 left over stay in the pool.
	const auto split = SplitResourceAbsorb(100, 80.0, 5.0, 7);
	EXPECT_EQ(split.absorbed, 1);
	EXPECT_EQ(split.spent, 5);
}

TEST(ResourceAbsorbSplit, ShareIsClampedToTheWholeHit) {
	const auto split = SplitResourceAbsorb(50, 150.0, 1.0, 1000);
	EXPECT_EQ(split.absorbed, 50);
	EXPECT_EQ(split.spent, 50);
}

TEST(ResourceAbsorbSplit, FreeAbsorbSpendsNothing) {
	const auto split = SplitResourceAbsorb(100, 80.0, 0.0, 0);
	EXPECT_EQ(split.absorbed, 80);
	EXPECT_EQ(split.spent, 0);
}

TEST(ResourceAbsorbSplit, FractionalCostRoundsTheBillUp) {
	// 10 points at 2.5 a point = 25 mana; 9 mana buy 3 points for 7.5 -> billed 8.
	EXPECT_EQ(SplitResourceAbsorb(10, 100.0, 2.5, 100).spent, 25);
	const auto split = SplitResourceAbsorb(10, 100.0, 2.5, 9);
	EXPECT_EQ(split.absorbed, 3);
	EXPECT_EQ(split.spent, 8);
}

TEST(ResourceAbsorbSplit, NothingToSplit) {
	EXPECT_EQ(SplitResourceAbsorb(0, 80.0, 5.0, 1000).absorbed, 0);
	EXPECT_EQ(SplitResourceAbsorb(100, 0.0, 5.0, 1000).absorbed, 0);
	EXPECT_EQ(SplitResourceAbsorb(-5, 80.0, 5.0, 1000).absorbed, 0);
}

// ---- parse and patchable fields --------------------------------------------------------------------------

talents_actions::Actions ParseActions(const std::string &actions_xml) {
	const char *src = "magus_veil_test.xml";
	{
		std::ofstream f(src);
		f << "<talent_actions>" << actions_xml << "</talent_actions>";
	}
	parser_wrapper::DataNode doc(src);
	talents_actions::Actions result;
	result.Build(doc);
	std::remove(src);
	return result;
}

TEST(ResourceAbsorbParse, ReadsResourceShareAndCost) {
	const auto actions = ParseActions(
		R"(<action><trigger val="kWardDamage"/><resource_absorb id="veil" resource="kMana" share="80" cost="5"/></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	const auto &action = actions.list()[0];
	EXPECT_TRUE(action.GetTrigger().test(talents_actions::EActionTrigger::kWardDamage));
	ASSERT_TRUE(action.Contains(EAction::kResourceAbsorb));
	const auto &absorb = action.GetResourceAbsorb();
	EXPECT_EQ(absorb.resource, EResource::kMana);
	EXPECT_DOUBLE_EQ(absorb.share, 80.0);
	EXPECT_DOUBLE_EQ(absorb.cost, 5.0);
	EXPECT_EQ(absorb.id, "veil");
}

TEST(ResourceAbsorbParse, UnknownOrMissingResourceIsSkipped) {
	const auto actions = ParseActions(
		R"(<action><resource_absorb resource="kNoSuchResource" share="80"/></action>)"
		R"(<action><resource_absorb share="80"/></action>)");
	for (const auto &action : actions.list()) {
		EXPECT_FALSE(action.Contains(EAction::kResourceAbsorb));
	}
}

TEST(ResourceAbsorbPatch, ShareAndCostAreModifiable) {
	talents_actions::ResourceAbsorb absorb;
	absorb.share = 80.0;
	absorb.cost = 5.0;
	absorb.ApplyFieldMod("share", EFieldModOp::kAdd, 10.0);
	absorb.ApplyFieldMod("cost", EFieldModOp::kMul, 0.8);
	EXPECT_DOUBLE_EQ(absorb.share, 90.0);
	EXPECT_DOUBLE_EQ(absorb.cost, 4.0);
}

TEST(ResourceAbsorbPatch, CloneLeavesTheSharedConfigAlone) {
	const auto actions = ParseActions(
		R"(<action><trigger val="kWardDamage"/><resource_absorb resource="kMana" share="80" cost="5"/></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	talents_actions::Action copy = actions.list()[0];
	auto *man = copy.CloneManifestation(EAction::kResourceAbsorb);
	ASSERT_NE(man, nullptr);
	man->ApplyFieldMod("share", EFieldModOp::kSet, 100.0);
	EXPECT_DOUBLE_EQ(copy.GetResourceAbsorb().share, 100.0);
	EXPECT_DOUBLE_EQ(actions.list()[0].GetResourceAbsorb().share, 80.0);
}

TEST(AffectDurationPatch, DurationFieldsAreModifiable) {
	const auto actions = ParseActions(
		R"(<action><affects saving="kNone" resist="kImmunity" battleflag="kAfBattledec">)"
		R"(<duration base="3" skill_divisor="0" min="0" max="0"/><affect id="kNavVeil"/></affects></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	talents_actions::Action copy = actions.list()[0];
	auto *man = copy.CloneManifestation(EAction::kAffect);
	ASSERT_NE(man, nullptr);
	man->ApplyFieldMod("duration", EFieldModOp::kAdd, 2.0);
	EXPECT_EQ(copy.GetAffect().GetDurationBase(), 5);
	// unset bounds (0 = no clamp) stay unset when the whole duration moves
	EXPECT_EQ(copy.GetAffect().GetDurationMin(), 0);
	EXPECT_EQ(copy.GetAffect().GetDurationMax(), 0);
	EXPECT_EQ(actions.list()[0].GetAffect().GetDurationBase(), 3);
	man->ApplyFieldMod("base", EFieldModOp::kAdd, -10.0);
	EXPECT_EQ(copy.GetAffect().GetDurationBase(), 0);
}

// ---- feat charges --------------------------------------------------------------------------------------

std::optional<feats::FeatTimer> ParseTimer(const std::string &timed) {
	const char *src = "magus_veil_timer_test.xml";
	{
		std::ofstream f(src);
		f << R"(<feats><feat id="kNavVeil">)" << timed << "</feat></feats>";
	}
	parser_wrapper::DataNode doc(src);
	std::optional<feats::FeatTimer> result;
	for (auto &feat : doc.Children("feat")) {
		result = feats::FeatTimer::Parse(feat, EFeat::kNavVeil);
	}
	std::remove(src);
	return result;
}

TEST(FeatCharges, ParsedWithBase) {
	const auto timer = ParseTimer(R"(<timed base="6" charges="4"/>)");
	ASSERT_TRUE(timer.has_value());
	EXPECT_EQ(timer->base, 6);
	EXPECT_EQ(timer->charges, 4);
	EXPECT_EQ(timer->Describe(), "6 hours, 4 charges");
}

TEST(FeatCharges, DefaultIsOne) {
	const auto timer = ParseTimer(R"(<timed base="6"/>)");
	ASSERT_TRUE(timer.has_value());
	EXPECT_EQ(timer->charges, 1);
	EXPECT_EQ(timer->Describe(), "6 hours");
}

TEST(FeatCharges, InvalidAreDropped) {
	EXPECT_FALSE(ParseTimer(R"(<timed charges="4"/>)").has_value());
	EXPECT_FALSE(ParseTimer(R"(<timed base="6" charges="0"/>)").has_value());
	// the summed timer must fit TimedFeat's one byte
	EXPECT_FALSE(ParseTimer(R"(<timed base="100" charges="3"/>)").has_value());
}

TEST(FeatCharges, ChargesLeftCountsWholeDelays) {
	const auto timer = ParseTimer(R"(<timed base="12" charges="4"/>)");
	ASSERT_TRUE(timer.has_value());
	EXPECT_EQ(timer->ChargesLeft(0, 0), 4);
	EXPECT_EQ(timer->ChargesLeft(0, 12), 3);
	EXPECT_EQ(timer->ChargesLeft(0, 13), 2);   // a started delay holds its charge
	EXPECT_EQ(timer->ChargesLeft(0, 36), 1);
	EXPECT_EQ(timer->ChargesLeft(0, 48), 0);
	EXPECT_EQ(timer->ChargesLeft(0, 60), 0);
	EXPECT_EQ(feats::FeatTimer{}.ChargesLeft(0, 0), 0);
}

// ---- the jinx payout: <points> cap and feat charges ------------------------------------------------------

TEST(JinxPayoutParse, ResourceCapAndFeatCharge) {
	const auto actions = ParseActions(
		R"(<action target="kTarFightSelf" base="tag" tag="bearer_max_hit">)"
		R"(<trigger val="kBearerDeath" flags="kKilledByCaster|kKilledByAlly"/>)"
		R"(<points><resource id="kMana" min="0" beta="0.3" cap="25"/><heal min="5" cap="10"/>)"
		R"(<feat_charge feat="kNavVeil"/><feat_charge feat="kNoSuchFeat"/><feat_charge feat="kNavVeil" val="0"/>)"
		R"(</points></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	const auto &action = actions.list()[0];
	EXPECT_EQ(action.GetBase(), talents_actions::EActionBase::kTag);
	EXPECT_EQ(action.GetTagName(), "bearer_max_hit");
	const auto &points = action.GetPoints();
	ASSERT_EQ(points.GetResources().size(), 1u);
	EXPECT_DOUBLE_EQ(points.GetResources()[0].amount.beta, 0.3);
	EXPECT_DOUBLE_EQ(points.GetResources()[0].amount.cap, 25.0);
	EXPECT_DOUBLE_EQ(points.GetHeal().cap, 10.0);
	ASSERT_EQ(points.GetFeatCharges().size(), 1u);
	EXPECT_EQ(points.GetFeatCharges()[0].feat, EFeat::kNavVeil);
	EXPECT_EQ(points.GetFeatCharges()[0].count, 1);
}

TEST(JinxPayoutParse, NoCapByDefault) {
	const auto actions = ParseActions(R"(<action><points><resource id="kMana" beta="1"/></points></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	EXPECT_DOUBLE_EQ(actions.list()[0].GetPoints().GetResources()[0].amount.cap, 0.0);
}

TEST(JinxPayout, BearerMaxHitEventTag) {
	EventContext ev;
	ev.trigger = talents_actions::EActionTrigger::kBearerDeath;
	ev.bearer_max_hit = 840;
	EXPECT_EQ(ev.GetTag("bearer_max_hit"), 840);
	EXPECT_EQ(ev.GetTag("amount"), 0);
}

} // namespace magus_veil_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
