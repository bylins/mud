// issue.magus-veil: an affect that pays its CASTER when the bearer dies (the kBearerDeath trigger) --
// the <trigger flags=> conditions, the <points><resource>/<skill_charge> parse, the skill-charge timer and
// the ability-resource access layer.

#include "char.utilities.hpp"

#include <gtest/gtest.h>

#include "engine/db/db.h"
#include "engine/entities/room_data.h"
#include "gameplay/abilities/ability_resources.h"
#include "gameplay/abilities/talents_actions.h"
#include "gameplay/abilities/timed_abilities.h"
#include "gameplay/core/constants.h"
#include "gameplay/magic/affect_actions.h"
#include "gameplay/mechanics/weather.h"
#include "utils/parser_wrapper.h"

#include <cstdio>
#include <ctime>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#include <algorithm>

namespace bearer_death_test {

using talents_actions::EBearerDeathFlag;
using Flags = BitsetFlags<EBearerDeathFlag>;

Flags MakeFlags(std::initializer_list<EBearerDeathFlag> list) {
	Flags f;
	for (const auto flag : list) {
		f.set(flag);
	}
	return f;
}

// Three rooms besides the existing ones: two in one zone, the third in another.
class BearerDeathWorld : public ::testing::Test {
	std::size_t saved_world_size_ = world.size();

 protected:
	RoomRnum here{0};
	RoomRnum next_door{0};
	RoomRnum far_away{0};

	void SetUp() override {
		while (world.size() < saved_world_size_ + 3 || world.size() < 4) {
			auto *room = new RoomData();
			room->vnum = 980000 + static_cast<int>(world.size());
			world.push_back(room);
		}
		here = static_cast<RoomRnum>(world.size() - 3);
		next_door = static_cast<RoomRnum>(world.size() - 2);
		far_away = static_cast<RoomRnum>(world.size() - 1);
		world[here]->zone_rn = 0;
		world[next_door]->zone_rn = 0;
		world[far_away]->zone_rn = 1;
	}

	void TearDown() override {
		while (world.size() > saved_world_size_) {
			delete world.back();
			world.pop_back();
		}
	}

	static CharData::shared_ptr MakePlayer(RoomRnum room) {
		test_utils::CharacterBuilder builder;
		builder.create_new();
		auto pc = builder.get();
		pc->in_room = room;
		return pc;
	}

	// A mob worth `exp` experience. With a `master` it is that master's charmie.
	static CharData::shared_ptr MakeMob(RoomRnum room, long exp, CharData *master = nullptr) {
		auto mob = std::make_shared<CharData>();
		mob->SetNpcAttribute(true);
		mob->player_specials = player_special_data::s_for_mobiles;
		mob->set_rnum(-1);
		mob->SetFlag(EMobFlag::kNpc);
		mob->set_exp(exp);
		mob->in_room = room;
		if (master) {
			AFF_FLAGS(mob.get()).set(EAffect::kCharmed);
			mob->set_master(master);
		}
		return mob;
	}
};

TEST_F(BearerDeathWorld, NoFlagsAlwaysPay) {
	auto caster = MakePlayer(far_away);
	auto bearer = MakeMob(here, 0);
	EXPECT_TRUE(BearerDeathConditionsMet(Flags{}, bearer.get(), caster.get(), nullptr));
}

TEST_F(BearerDeathWorld, NeverPaysTheBearerItself) {
	auto caster = MakePlayer(here);
	EXPECT_FALSE(BearerDeathConditionsMet(Flags{}, caster.get(), caster.get(), nullptr));
}

TEST_F(BearerDeathWorld, CasterLocation) {
	auto bearer = MakeMob(here, 100);
	auto in_room = MakePlayer(here);
	auto in_zone = MakePlayer(next_door);
	auto elsewhere = MakePlayer(far_away);

	const auto room = MakeFlags({EBearerDeathFlag::kCasterInRoom});
	EXPECT_TRUE(BearerDeathConditionsMet(room, bearer.get(), in_room.get(), nullptr));
	EXPECT_FALSE(BearerDeathConditionsMet(room, bearer.get(), in_zone.get(), nullptr));
	EXPECT_FALSE(BearerDeathConditionsMet(room, bearer.get(), elsewhere.get(), nullptr));

	const auto zone = MakeFlags({EBearerDeathFlag::kCasterInZone});
	EXPECT_TRUE(BearerDeathConditionsMet(zone, bearer.get(), in_room.get(), nullptr));
	EXPECT_TRUE(BearerDeathConditionsMet(zone, bearer.get(), in_zone.get(), nullptr));
	EXPECT_FALSE(BearerDeathConditionsMet(zone, bearer.get(), elsewhere.get(), nullptr));

	// The widest flag wins.
	const auto room_or_world = MakeFlags({EBearerDeathFlag::kCasterInRoom, EBearerDeathFlag::kCasterInWorld});
	EXPECT_TRUE(BearerDeathConditionsMet(room_or_world, bearer.get(), elsewhere.get(), nullptr));
}

TEST_F(BearerDeathWorld, Killer) {
	auto caster = MakePlayer(here);
	auto bearer = MakeMob(here, 100);
	auto minion = MakeMob(here, 0, caster.get());
	auto stranger = MakePlayer(here);

	const auto by_caster = MakeFlags({EBearerDeathFlag::kKilledByCaster});
	EXPECT_TRUE(BearerDeathConditionsMet(by_caster, bearer.get(), caster.get(), caster.get()));
	EXPECT_FALSE(BearerDeathConditionsMet(by_caster, bearer.get(), caster.get(), minion.get()));
	EXPECT_FALSE(BearerDeathConditionsMet(by_caster, bearer.get(), caster.get(), nullptr));

	const auto by_ally = MakeFlags({EBearerDeathFlag::kKilledByAlly});
	EXPECT_TRUE(BearerDeathConditionsMet(by_ally, bearer.get(), caster.get(), minion.get()));
	EXPECT_FALSE(BearerDeathConditionsMet(by_ally, bearer.get(), caster.get(), caster.get()));
	EXPECT_FALSE(BearerDeathConditionsMet(by_ally, bearer.get(), caster.get(), stranger.get()));

	const auto by_other = MakeFlags({EBearerDeathFlag::kKilledByOther});
	EXPECT_TRUE(BearerDeathConditionsMet(by_other, bearer.get(), caster.get(), stranger.get()));
	EXPECT_TRUE(BearerDeathConditionsMet(by_other, bearer.get(), caster.get(), nullptr));
	EXPECT_FALSE(BearerDeathConditionsMet(by_other, bearer.get(), caster.get(), caster.get()));

	const auto caster_or_ally = MakeFlags({EBearerDeathFlag::kKilledByCaster, EBearerDeathFlag::kKilledByAlly});
	EXPECT_TRUE(BearerDeathConditionsMet(caster_or_ally, bearer.get(), caster.get(), caster.get()));
	EXPECT_TRUE(BearerDeathConditionsMet(caster_or_ally, bearer.get(), caster.get(), minion.get()));
	EXPECT_FALSE(BearerDeathConditionsMet(caster_or_ally, bearer.get(), caster.get(), nullptr));
}

TEST_F(BearerDeathWorld, BearerForeignExcludesOwnSideAndWorthlessVictims) {
	auto caster = MakePlayer(here);
	auto enemy = MakeMob(here, 100);
	auto worthless = MakeMob(here, 0);
	auto minion = MakeMob(here, 100, caster.get());
	auto player = MakePlayer(here);

	const auto foreign = MakeFlags({EBearerDeathFlag::kBearerForeign});
	EXPECT_TRUE(BearerDeathConditionsMet(foreign, enemy.get(), caster.get(), caster.get()));
	EXPECT_FALSE(BearerDeathConditionsMet(foreign, worthless.get(), caster.get(), caster.get()));
	EXPECT_FALSE(BearerDeathConditionsMet(foreign, minion.get(), caster.get(), caster.get()));
	EXPECT_FALSE(BearerDeathConditionsMet(foreign, player.get(), caster.get(), caster.get()));

	const auto ally = MakeFlags({EBearerDeathFlag::kBearerAlly});
	EXPECT_TRUE(BearerDeathConditionsMet(ally, minion.get(), caster.get(), nullptr));
	EXPECT_FALSE(BearerDeathConditionsMet(ally, enemy.get(), caster.get(), nullptr));
}

TEST_F(BearerDeathWorld, AxesCombineWithAnd) {
	auto caster = MakePlayer(here);
	auto far_caster = MakePlayer(far_away);
	auto enemy = MakeMob(here, 100);
	const auto flags = MakeFlags({EBearerDeathFlag::kCasterInRoom, EBearerDeathFlag::kKilledByCaster,
								  EBearerDeathFlag::kBearerForeign});
	EXPECT_TRUE(BearerDeathConditionsMet(flags, enemy.get(), caster.get(), caster.get()));
	EXPECT_FALSE(BearerDeathConditionsMet(flags, enemy.get(), caster.get(), nullptr));
	EXPECT_FALSE(BearerDeathConditionsMet(flags, enemy.get(), far_caster.get(), far_caster.get()));
}

// ---- skill charges -------------------------------------------------------------------------------

CharData::shared_ptr MakeCharWithTimer(ESkill skill, int hours_spent) {
	test_utils::CharacterBuilder builder;
	builder.create_new();
	auto ch = builder.get();
	if (hours_spent > 0) {
		ch->timed_skill[skill] = time(nullptr) + hours_spent * 60;
	}
	return ch;
}

TEST(SkillCharges, WarcryCountsAsBefore) {
	auto ch = MakeCharWithTimer(ESkill::kWarcry, 0);
	EXPECT_EQ(SkillChargeHours(ch.get(), ESkill::kWarcry), kHoursPerWarcry);
	EXPECT_EQ(SkillChargesLeft(ch.get(), ESkill::kWarcry), kHoursPerDay / kHoursPerWarcry);
	auto spent = MakeCharWithTimer(ESkill::kWarcry, 3 * kHoursPerWarcry);
	EXPECT_EQ(SkillChargesLeft(spent.get(), ESkill::kWarcry), kHoursPerDay / kHoursPerWarcry - 3);
}

TEST(SkillCharges, TurnUndeadWithoutExorcist) {
	auto ch = MakeCharWithTimer(ESkill::kTurnUndead, 0);
	EXPECT_EQ(SkillChargeHours(ch.get(), ESkill::kTurnUndead), kHoursPerTurnUndead);
}

TEST(SkillCharges, RestoreGivesBackExactlyOneUse) {
	auto ch = MakeCharWithTimer(ESkill::kWarcry, 3 * kHoursPerWarcry);
	const int before = SkillChargesLeft(ch.get(), ESkill::kWarcry);
	EXPECT_EQ(RestoreSkillCharges(ch.get(), ESkill::kWarcry, 1), 1);
	EXPECT_EQ(SkillChargesLeft(ch.get(), ESkill::kWarcry), before + 1);
	ASSERT_TRUE(ch->timed_skill.count(ESkill::kWarcry));
}

TEST(SkillCharges, RestoreBeyondSpentClearsTheTimer) {
	auto ch = MakeCharWithTimer(ESkill::kWarcry, 2 * kHoursPerWarcry);
	EXPECT_EQ(RestoreSkillCharges(ch.get(), ESkill::kWarcry, 5), 2);
	EXPECT_FALSE(ch->timed_skill.count(ESkill::kWarcry));
	EXPECT_EQ(SkillChargesLeft(ch.get(), ESkill::kWarcry), kHoursPerDay / kHoursPerWarcry);
}

TEST(SkillCharges, NothingSpentNothingRestored) {
	auto ch = MakeCharWithTimer(ESkill::kWarcry, 0);
	EXPECT_EQ(RestoreSkillCharges(ch.get(), ESkill::kWarcry, 1), 0);
}

TEST(SkillCharges, SkillWithoutChargesIsIgnored) {
	auto ch = MakeCharWithTimer(ESkill::kBash, 5);
	EXPECT_EQ(SkillChargeHours(ch.get(), ESkill::kBash), 0);
	EXPECT_EQ(RestoreSkillCharges(ch.get(), ESkill::kBash, 1), 0);
	EXPECT_TRUE(ch->timed_skill.count(ESkill::kBash));
}

// ---- parse -----------------------------------------------------------------------------------------

talents_actions::Actions ParseActions(const std::string &actions_xml) {
	const char *src = "bearer_death_test.xml";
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

TEST(BearerDeathParse, TriggerFlagsResourcesAndSkillCharges) {
	const auto actions = ParseActions(
		R"(<action target="kTarFightSelf">)"
		R"(<trigger val="kBearerDeath" flags="kCasterInRoom|kKilledByCaster|kBearerForeign"/>)"
		R"(<points><resource id="kMana" min="50" beta="0.5"/><skill_charge skill="kTurnUndead" val="2"/>)"
		R"(<skill_charge skill="kWarcry"/></points>)"
		R"(</action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	const auto &action = actions.list()[0];
	EXPECT_TRUE(action.GetTrigger().test(talents_actions::EActionTrigger::kBearerDeath));
	const auto &flags = action.GetBearerDeathFlags();
	EXPECT_TRUE(flags.test(EBearerDeathFlag::kCasterInRoom));
	EXPECT_TRUE(flags.test(EBearerDeathFlag::kKilledByCaster));
	EXPECT_TRUE(flags.test(EBearerDeathFlag::kBearerForeign));
	EXPECT_FALSE(flags.test(EBearerDeathFlag::kCasterInZone));
	ASSERT_TRUE(action.Contains(talents_actions::EAction::kPoints));
	const auto &points = action.GetPoints();
	ASSERT_EQ(points.GetResources().size(), 1u);
	EXPECT_EQ(points.GetResources()[0].id, EResource::kMana);
	EXPECT_TRUE(points.GetResources()[0].amount.present);
	EXPECT_DOUBLE_EQ(points.GetResources()[0].amount.min, 50.0);
	EXPECT_DOUBLE_EQ(points.GetResources()[0].amount.beta, 0.5);
	EXPECT_FALSE(points.GetHeal().present);
	ASSERT_EQ(points.GetSkillCharges().size(), 2u);
	EXPECT_EQ(points.GetSkillCharges()[0].skill, ESkill::kTurnUndead);
	EXPECT_EQ(points.GetSkillCharges()[0].count, 2);
	EXPECT_EQ(points.GetSkillCharges()[1].skill, ESkill::kWarcry);
	EXPECT_EQ(points.GetSkillCharges()[1].count, 1);
}

TEST(BearerDeathParse, BadSkillChargeIsSkipped) {
	const auto actions = ParseActions(
		R"(<action><points><skill_charge skill="kNoSuchSkill"/><skill_charge skill="kWarcry" val="0"/></points></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	EXPECT_TRUE(actions.list()[0].GetPoints().GetSkillCharges().empty());
}

TEST(BearerDeathParse, UnknownResourceIsSkipped) {
	const auto actions = ParseActions(
		R"(<action><points><resource id="kNoSuchResource" min="5"/><resource min="5"/></points></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	EXPECT_TRUE(actions.list()[0].GetPoints().GetResources().empty());
}

// ---- ability resources ---------------------------------------------------------------------------------

// The wisdom -> mana-cap table is loaded from basic.xml at boot; fill it for the test and put it back.
class ManaTable {
	std::vector<int> saved_;

 public:
	ManaTable() : saved_(mana, mana + kBaseStatTableSize) {
		std::fill(mana, mana + kBaseStatTableSize, 100);
	}
	~ManaTable() {
		std::copy(saved_.begin(), saved_.end(), mana);
	}
};

CharData::shared_ptr MakeOfClass(ECharClass cls) {
	test_utils::CharacterBuilder builder;
	builder.create_new();
	auto ch = builder.get();
	ch->set_class(cls);
	return ch;
}

TEST(AbilityResources, ManaIsTheMagusPool) {
	ManaTable table;
	auto magus = MakeOfClass(ECharClass::kMagus);
	ASSERT_TRUE(ability_resources::HasResource(magus.get(), EResource::kMana));
	const int max = ability_resources::GetResourceMax(magus.get(), EResource::kMana);
	ASSERT_EQ(max, 100);
	magus->mem_queue.stored = 0;
	EXPECT_EQ(ability_resources::ChangeResource(magus.get(), EResource::kMana, 10), 10);
	EXPECT_EQ(magus->mem_queue.stored, 10);
	EXPECT_EQ(ability_resources::GetResource(magus.get(), EResource::kMana), 10);
	// Restoring stops at the cap, spending at zero.
	EXPECT_EQ(ability_resources::ChangeResource(magus.get(), EResource::kMana, max * 2), max - 10);
	EXPECT_EQ(magus->mem_queue.stored, max);
	EXPECT_EQ(ability_resources::ChangeResource(magus.get(), EResource::kMana, -max * 2), -max);
	EXPECT_EQ(magus->mem_queue.stored, 0);
}

TEST(AbilityResources, PoolAboveTheCapIsNotCut) {
	ManaTable table;
	auto magus = MakeOfClass(ECharClass::kMagus);
	const int max = ability_resources::GetResourceMax(magus.get(), EResource::kMana);
	magus->mem_queue.stored = max + 5;
	EXPECT_EQ(ability_resources::ChangeResource(magus.get(), EResource::kMana, 10), 0);
	EXPECT_EQ(magus->mem_queue.stored, max + 5);
}

TEST(AbilityResources, OthersHaveNoMana) {
	auto warrior = MakeOfClass(ECharClass::kWarrior);
	EXPECT_FALSE(ability_resources::HasResource(warrior.get(), EResource::kMana));
	EXPECT_EQ(ability_resources::GetResourceMax(warrior.get(), EResource::kMana), 0);
	warrior->mem_queue.stored = 3;
	EXPECT_EQ(ability_resources::ChangeResource(warrior.get(), EResource::kMana, 10), 0);
	EXPECT_EQ(warrior->mem_queue.stored, 3);
}

TEST(AbilityResources, NamesRoundTrip) {
	EXPECT_EQ(NAME_BY_ITEM<EResource>(EResource::kMana), "kMana");
	EXPECT_EQ(ITEM_BY_NAME<EResource>("kMana"), EResource::kMana);
}

TEST(BearerDeathParse, NoFlagsMeansNoConditions) {
	const auto actions = ParseActions(R"(<action><trigger val="kBearerDeath"/></action>)");
	ASSERT_EQ(actions.list().size(), 1u);
	EXPECT_TRUE(actions.list()[0].GetBearerDeathFlags().empty());
}

}  // namespace bearer_death_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
