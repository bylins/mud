// issue #4308: the compact and compressed mageshields modes hide some look lines of a character in the
// room and show short tags " (ОЩ МЗ ...)" instead. Every affect a hidden line would have shown needs a
// tag. Who may see an affect at all is a game rule (kAfNeedsDetectMagic in affects.xml), the same in
// every mode; the tag text is data (kLookTag in affect_msg.xml). The tests run on the shipped files.

#include "char.utilities.hpp"

#include <gtest/gtest.h>

#include "gameplay/affects/affect_messages.h"
#include "gameplay/affects/affects_loader.h"
#include "gameplay/mechanics/sight.h"
#include "utils/parser_wrapper.h"

namespace {

CharData::shared_ptr MakeShieldTagsPlayer() {
	test_utils::CharacterBuilder builder;
	builder.create_new();
	return builder.get();
}

class ShieldTags : public ::testing::Test {
 protected:
	static void SetUpTestSuite() {
		parser_wrapper::DataNode affects_doc(std::string("cfg/affects/affects.xml"));
		affects::AffectsLoader().Load(affects_doc);
		parser_wrapper::DataNode msg_doc(std::string("cfg/messages/ru/affect_msg.xml"));
		// Reload, not Load: another test may have filled the container already, and a second Load
		// (Init) is ignored.
		affects::AffectMessagesLoader().Reload(msg_doc);
	}

	void SetUp() override {
		viewer_ = MakeShieldTagsPlayer();
		target_ = MakeShieldTagsPlayer();
	}

	std::string Tags() const {
		return sight::BuildCompactShieldSuffix(viewer_.get(), target_.get());
	}

	void Mode(EBriefShieldsMode mode) {
		viewer_->SetBriefShieldsMode(mode);
	}

	void Affect(EAffect affect) {
		AFF_FLAGS(target_.get()).set(affect);
	}

	void DetectMagic() {
		AFF_FLAGS(viewer_.get()).set(EAffect::kDetectMagic);
	}

	CharData::shared_ptr viewer_;
	CharData::shared_ptr target_;
};

TEST_F(ShieldTags, NoTagsOutsideTheCompactModes) {
	Affect(EAffect::kFireShield);
	Affect(EAffect::kGodsShield);
	Mode(EBriefShieldsMode::kOff);
	EXPECT_EQ(Tags(), "");
	Mode(EBriefShieldsMode::kBrief);
	EXPECT_EQ(Tags(), "");
}

TEST_F(ShieldTags, ShadowMantleIsTaggedInBothCompactModes) {
	Affect(EAffect::kShadowCloak);
	Mode(EBriefShieldsMode::kCompact);
	EXPECT_EQ(Tags(), " (&KМТ&R)");
	Mode(EBriefShieldsMode::kCompressed);
	EXPECT_EQ(Tags(), " (&KМТ&R)");
}

TEST_F(ShieldTags, GodsShieldIsTaggedOnlyWhenCompressed) {
	// compact mode still prints the cocoon line in full
	Affect(EAffect::kGodsShield);
	Mode(EBriefShieldsMode::kCompact);
	EXPECT_EQ(Tags(), "");
	Mode(EBriefShieldsMode::kCompressed);
	EXPECT_EQ(Tags(), " (&BЗБ&R)");
}

TEST_F(ShieldTags, DetectMagicRuleHoldsInEveryMode) {
	Affect(EAffect::kMagicGlass);
	Affect(EAffect::kBrokenChains);
	Affect(EAffect::kForcesOfEvil);
	Mode(EBriefShieldsMode::kCompressed);
	EXPECT_EQ(Tags(), "");
	Mode(EBriefShieldsMode::kCompact);
	EXPECT_EQ(Tags(), "");

	DetectMagic();
	EXPECT_EQ(Tags(), " (&wМЗ&R)");
	Mode(EBriefShieldsMode::kCompressed);
	EXPECT_EQ(Tags(), " (&wМЗ&R &CРО&R &KСЗ&R)");
}

TEST_F(ShieldTags, TheRuleComesFromAffectsXml) {
	for (const auto affect : {EAffect::kMagicGlass, EAffect::kBrokenChains, EAffect::kForcesOfEvil,
							  EAffect::kHold, EAffect::kSilence}) {
		Affect(affect);
		EXPECT_FALSE(sight::CanSeeAffect(viewer_.get(), target_.get(), affect)) << to_underlying(affect);
	}
	Affect(EAffect::kFireShield);
	Affect(EAffect::kShadowCloak);
	EXPECT_TRUE(sight::CanSeeAffect(viewer_.get(), target_.get(), EAffect::kFireShield));
	EXPECT_TRUE(sight::CanSeeAffect(viewer_.get(), target_.get(), EAffect::kShadowCloak));
	EXPECT_FALSE(sight::CanSeeAffect(viewer_.get(), target_.get(), EAffect::kIceShield));  // not on target

	DetectMagic();
	EXPECT_TRUE(sight::CanSeeAffect(viewer_.get(), target_.get(), EAffect::kBrokenChains));
}

TEST_F(ShieldTags, RoomViewDoesNotReportPrivateOrUndetectedAffects) {
	Affect(EAffect::kFireShield);
	Affect(EAffect::kMagicGlass);
	Affect(EAffect::kDetectLife);
	Affect(EAffect::kHold);
	target_->SetPosition(EPosition::kFight);
	EXPECT_EQ(sight::VisibleCharacterAffects(viewer_.get(), target_.get()),
			  (std::vector<std::string>{"FIRE_SHIELD"}));
	DetectMagic();
	EXPECT_EQ(sight::VisibleCharacterAffects(viewer_.get(), target_.get()),
			  (std::vector<std::string>{"FIRE_SHIELD", "MAGIC_GLASS", "HOLD"}));
}

TEST_F(ShieldTags, CompressedOrder) {
	Affect(EAffect::kFireShield);
	Affect(EAffect::kShadowCloak);
	Affect(EAffect::kMagicGlass);
	Affect(EAffect::kGodsShield);
	Affect(EAffect::kSanctuary);
	Affect(EAffect::kPrismaticAura);   // sanctuary wins, as on the full line
	Affect(EAffect::kBrokenChains);
	Affect(EAffect::kForcesOfEvil);
	DetectMagic();
	Mode(EBriefShieldsMode::kCompressed);
	EXPECT_EQ(Tags(), " (&RОЩ&R &KМТ&R &wМЗ&R &BЗБ&R &YО&R &CРО&R &KСЗ&R)");
}

} // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
