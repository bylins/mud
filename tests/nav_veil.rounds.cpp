// #4520: the Nav Veil holds a number of combat rounds (kAfRoundCharges) and, apart from them, 10-25 minutes
// by dark magic. Also the feat's charges in the prompt: the time to the next one.

#include "char.utilities.hpp"

#include "gameplay/abilities/feat_timer.h"
#include "gameplay/abilities/talents_actions.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/affects/affects_loader.h"
#include "gameplay/mechanics/weather.h"
#include "utils/parser_wrapper.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <fstream>
#include <optional>
#include <string>

namespace nav_veil_rounds_test {

using talents_actions::EFieldModOp;

// ---- the feat's next charge --------------------------------------------------------------------------

feats::FeatTimer VeilTimer() {
	feats::FeatTimer timer;
	timer.has_base = true;
	timer.base = 12;
	timer.charges = 4;
	return timer;
}

TEST(FeatNextCharge, NothingToWaitForWithAllCharges) {
	EXPECT_EQ(VeilTimer().NextChargeIn(0, 0), 0);
	EXPECT_EQ(feats::FeatTimer{}.NextChargeIn(0, 30), 0) << "a feat without base has no charges";
}

TEST(FeatNextCharge, OnlyTheNextDelayCounts) {
	const auto timer = VeilTimer();
	EXPECT_EQ(timer.NextChargeIn(0, 12), 12) << "one charge spent just now";
	EXPECT_EQ(timer.NextChargeIn(0, 19), 7) << "two spent, the first of them five minutes ago";
	EXPECT_EQ(timer.NextChargeIn(0, 30), 6);
	EXPECT_EQ(timer.NextChargeIn(0, 48), 12) << "all four spent";
}

// ---- the charges field of a player's Aff3 line -------------------------------------------------------

TEST(AffectChargesField, UnlimitedChargesWriteNothing) {
	EXPECT_EQ(FormatAffectChargesField(kUnlimitedAffectCharges), "");
	EXPECT_EQ(FormatAffectChargesField(3), "^3 ");
}

TEST(AffectChargesField, ReadsTheFieldAfterTheFlags) {
	EXPECT_EQ(ParseAffectChargesField("151 600 0 0 0 1.000000 1 ^3 kNavVeil"), 3);
	EXPECT_EQ(ParseAffectChargesField("151 600 0 0 0 1.000000 1 @a1b0 ^2 kNavVeil"), 2);
	EXPECT_EQ(ParseAffectChargesField("151 600 0 0 0 1.000000 1 ^0\n"), 0);
}

TEST(AffectChargesField, NoFieldIsNoCharges) {
	EXPECT_FALSE(ParseAffectChargesField("151 600 0 0 0 1.000000 1 kNavVeil").has_value());
	EXPECT_FALSE(ParseAffectChargesField("151 600 0 0 0 1.000000 1 ^ kNavVeil").has_value());
	EXPECT_FALSE(ParseAffectChargesField("151 600 0 0 0 1.000000 1 ^x kNavVeil").has_value());
	EXPECT_FALSE(ParseAffectChargesField("151 600 0 0 0 1.000000 1 a^3 kNavVeil").has_value());
	EXPECT_FALSE(ParseAffectChargesField(nullptr).has_value());
}

// ---- the charges of an imposed affect are patchable --------------------------------------------------

talents_actions::Actions ParseActions(const std::string &actions_xml) {
	const char *src = "nav_veil_rounds_test.xml";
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

TEST(AffectChargesPatch, TalentsAddRounds) {
	const auto actions = ParseActions(
		R"(<action><affects saving="kNone" resist="kImmunity"><duration base="10" skill_divisor="0" min="0" max="0"/><charges max="3"/>)"
		R"(<affect id="kNavVeil"/></affects></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	talents_actions::Action copy = actions.list()[0];
	auto *man = copy.CloneManifestation(talents_actions::EAction::kAffect);
	ASSERT_NE(man, nullptr);
	man->ApplyFieldMod("charges", EFieldModOp::kAdd, 2.0);
	EXPECT_EQ(copy.GetAffect().GetChargesMax(), 5);
	EXPECT_EQ(actions.list()[0].GetAffect().GetChargesMax(), 3) << "the shared config stays as it was";
	man->ApplyFieldMod("charges", EFieldModOp::kAdd, -10.0);
	EXPECT_EQ(copy.GetAffect().GetChargesMax(), 1) << "a patch never takes the last round away";
}

TEST(AffectChargesPatch, UnlimitedChargesStayUnlimited) {
	const auto actions = ParseActions(
		R"(<action><affects saving="kNone" resist="kImmunity"><duration base="10" skill_divisor="0" min="0" max="0"/>)"
		R"(<affect id="kNavVeil"/></affects></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	talents_actions::Action copy = actions.list()[0];
	auto *man = copy.CloneManifestation(talents_actions::EAction::kAffect);
	ASSERT_NE(man, nullptr);
	man->ApplyFieldMod("charges", EFieldModOp::kAdd, 2.0);
	EXPECT_EQ(copy.GetAffect().GetChargesMax(), kUnlimitedAffectCharges);
}

// ---- the shipped spell -------------------------------------------------------------------------------

std::optional<talents_actions::TalentAffect> ShippedVeil() {
	parser_wrapper::DataNode doc(std::string("cfg/spells.xml"));
	for (auto &spell : doc.Children("spell")) {
		if (std::string(spell.GetValue("id")) != "kNavVeil" || !spell.GoToChild("talent_actions")) {
			continue;
		}
		talents_actions::Actions actions;
		actions.Build(spell);
		for (const auto &action : actions.list()) {
			if (action.Contains(talents_actions::EAction::kAffect)) {
				return action.GetAffect();
			}
		}
	}
	return std::nullopt;
}

TEST(NavVeilSpell, ThreeRoundsAndTenToTwentyFiveMinutesByDarkMagic) {
	const auto veil = ShippedVeil();
	ASSERT_TRUE(veil.has_value());
	EXPECT_EQ(veil->GetChargesMax(), 3);
	EXPECT_FALSE(veil->GetBattleflags().get(EAffFlag::kAfBattledec)) << "the duration is in minutes";
	EXPECT_EQ(veil->GetDurationSkill(), ESkill::kDarkMagic);
	auto minutes = [&veil](int skill) {
		return CalcDurationForSkill(veil->GetDurationSkill(), skill, veil->GetDurationBase(),
			veil->GetDurationSkillDivisor(), veil->GetDurationMin(), veil->GetDurationMax());
	};
	EXPECT_EQ(minutes(0), 10);
	EXPECT_EQ(minutes(200), 17);
	EXPECT_EQ(minutes(400), 25);
	EXPECT_EQ(minutes(1000), 25);
}

// ---- combat rounds spend the charges -----------------------------------------------------------------

class NavVeilRounds : public ::testing::Test {
 protected:
	static void SetUpTestSuite() {
		parser_wrapper::DataNode affects_doc(std::string("cfg/affects/affects.xml"));
		affects::AffectsLoader().Load(affects_doc);
	}

	void SetUp() override {
		test_utils::CharacterBuilder builder;
		builder.create_new();
		ch_ = builder.get();
	}

	void ImposeVeil(int charges) {
		Affect<EApply> af;
		af.affect_type = EAffect::kNavVeil;
		af.location = EApply::kNone;
		af.duration = 10 * kSecsPerMudHour / kSecsPerPlayerAffect;
		af.charges = charges;
		affect_to_char(ch_.get(), af);
	}

	const Affect<EApply> *Veil() const {
		for (const auto &aff : ch_->affected) {
			if (aff->affect_type == EAffect::kNavVeil) {
				return aff.get();
			}
		}
		return nullptr;
	}

	CharData::shared_ptr ch_;
};

TEST_F(NavVeilRounds, EachRoundSpendsOneAndTheLastEndsTheVeil) {
	ImposeVeil(3);
	ASSERT_NE(Veil(), nullptr);
	ASSERT_TRUE(IS_SET(Veil()->battleflag, kAfRoundCharges)) << "the flag comes from affects.xml";
	const int duration = Veil()->duration;

	battle_affect_update(ch_.get());
	ASSERT_NE(Veil(), nullptr);
	EXPECT_EQ(Veil()->charges, 2);
	EXPECT_EQ(Veil()->duration, duration) << "a round does not eat the minutes";

	battle_affect_update(ch_.get());
	ASSERT_NE(Veil(), nullptr);
	EXPECT_EQ(Veil()->charges, 1);

	battle_affect_update(ch_.get());
	EXPECT_EQ(Veil(), nullptr);
}

}  // namespace nav_veil_rounds_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
