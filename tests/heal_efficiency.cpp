// Part of Bylins http://www.mud.ru
// issue #4486: incoming heal efficiency -- the percent of a heal that reaches its target, changed by the
// kHealEfficiency apply (lacerations lower it) and, for mobs, by their class (<heal_efficiency>).

#include "gameplay/mechanics/heal_efficiency.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/affects/affect_messages.h"
#include "gameplay/affects/affects_loader.h"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/classes/mob_classes_info.h"
#include "engine/db/global_objects.h"
#include "engine/entities/mob_limits.h"
#include "engine/entities/char_data.h"
#include "utils/parser_wrapper.h"

#include <gtest/gtest.h>

#include <limits>

namespace {

CharData::shared_ptr MakeChar() {
	auto ch = std::make_shared<CharData>();
	ch->player_specials = std::make_shared<player_special_data>();
	return ch;
}

} // namespace

TEST(HealEfficiency, DefaultIsHundredPercent) {
	auto ch = MakeChar();
	EXPECT_EQ(heal_efficiency::kBasePercent, heal_efficiency::Percent(ch.get()));
	EXPECT_EQ(37, heal_efficiency::Scale(ch.get(), 37));
}

TEST(HealEfficiency, ApplyChangesPercent) {
	auto ch = MakeChar();
	affect_modify(ch.get(), EApply::kHealEfficiency, -50, EAffect::kUndefined, true);
	EXPECT_EQ(50, heal_efficiency::Percent(ch.get()));
	// 101 * 50 / 100 = 50.5, rounded down.
	EXPECT_EQ(50, heal_efficiency::Scale(ch.get(), 101));

	affect_modify(ch.get(), EApply::kHealEfficiency, -50, EAffect::kUndefined, false);
	EXPECT_EQ(heal_efficiency::kBasePercent, heal_efficiency::Percent(ch.get()));

	affect_modify(ch.get(), EApply::kHealEfficiency, 200, EAffect::kUndefined, true);
	EXPECT_EQ(300, heal_efficiency::Scale(ch.get(), 100));
}

// Two heal-cutting debuffs together cannot make a heal hurt: the percent stops at zero.
TEST(HealEfficiency, NeverBelowZero) {
	auto ch = MakeChar();
	ch->add_abils.heal_efficiency_add = -150;
	EXPECT_EQ(0, heal_efficiency::Percent(ch.get()));
	EXPECT_EQ(0, heal_efficiency::Scale(ch.get(), 500));
}

// A non-positive amount is not a heal and passes as is.
TEST(HealEfficiency, NonPositiveAmountUnchanged) {
	auto ch = MakeChar();
	ch->add_abils.heal_efficiency_add = 900;
	EXPECT_EQ(0, heal_efficiency::Scale(ch.get(), 0));
	EXPECT_EQ(-20, heal_efficiency::Scale(ch.get(), -20));
}

// A mob class gives up to thousands of percent; a big heal must not overflow int.
TEST(HealEfficiency, BigHealDoesNotOverflow) {
	auto ch = MakeChar();
	ch->add_abils.heal_efficiency_add = 9900;
	EXPECT_EQ(std::numeric_limits<int>::max(), heal_efficiency::Scale(ch.get(), std::numeric_limits<int>::max() / 2));
}

// Lacerations carry their heal cut as data: kHealEfficiency -50 in the shipped affects.xml, imposed as
// min * factor (no skill roll).
TEST(HealEfficiency, LacerationsHalveHealInAffectsXml) {
	parser_wrapper::DataNode doc("cfg/affects/affects.xml");
	affects::AffectsLoader loader;
	loader.Load(doc);

	const auto &applies = affects::AffectApplies(EAffect::kLacerations);
	ASSERT_EQ(1u, applies.size());
	EXPECT_EQ(EApply::kHealEfficiency, applies[0].location);
	EXPECT_EQ(-50, ComputeApplyModifier(applies[0], 0.0, RollResult{}));
}

// The shipped mob_classes.xml loads with its <heal_efficiency> sections, and every enabled class gets the
// issue's curve: 100% up to level 12 (after the mob limit), 600% at 25, 1000% at 30.
TEST(HealEfficiency, ShippedMobClassesCurve) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode data("cfg/mob_classes.xml");
	loader.Reload(data);

	int classes = 0;
	for (const auto &info : MUD::MobClasses()) {
		if (!info.IsAvailable()) {
			continue;
		}
		++classes;
		ASSERT_TRUE(info.has_heal_efficiency) << NAME_BY_ITEM(info.GetId());
		const auto at = [&info](int level) {
			return mob_limits::kHealEfficiency.Clamp(info.heal_efficiency.Calc(level, 0));
		};
		EXPECT_EQ(100, at(1));
		EXPECT_EQ(100, at(12));
		EXPECT_EQ(600, at(25));
		EXPECT_EQ(1000, at(30));
	}
	EXPECT_EQ(12, classes);
	EXPECT_TRUE(mob_classes::GetRegularZoneGroupMode(mob_classes::EParamGroup::kHealEfficiency).has_value());
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
