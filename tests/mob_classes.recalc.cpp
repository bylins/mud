// Part of Bylins http://www.mud.ru
// Unit tests for ApplyMobParams: recalculating one mob by its mob classes (cfg/mob_classes.xml).

#include "gameplay/classes/recalc_mob_params_by_vnum.h"
#include "gameplay/classes/mob_classes_info.h"
#include "gameplay/mechanics/saving.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/entities/mob_limits.h"
#include "engine/db/global_objects.h"

#include <gtest/gtest.h>

namespace {

CharData::shared_ptr MakeMob() {
	auto mob = std::make_shared<CharData>();
	mob->SetNpcAttribute(true);
	mob->player_specials = player_special_data::s_for_mobiles;
	mob->set_rnum(-1);   // прототипа в памяти нет
	mob->SetFlag(EMobFlag::kNpc);
	mob->in_room = kNowhere;
	mob->set_level(10);
	return mob;
}

void LoadClasses(const char *path) {
	mob_classes::MobClassesLoader loader;
	parser_wrapper::DataNode data(path);
	loader.Reload(data);
}

} // namespace

// Прототип моба стоит в kNowhere (нулевая комната), и GetSkill туда заглядывает. В тестах мира нет,
// поэтому кладём на время теста пустую нулевую комнату и потом убираем.
class MobClassesRecalc : public ::testing::Test {
	std::size_t saved_world_size_ = world.size();

 protected:
	void SetUp() override {
		if (world.empty()) {
			world.push_back(new RoomData());
		}
	}

	void TearDown() override {
		while (world.size() > saved_world_size_) {
			delete world.back();
			world.pop_back();
		}
	}
};

// test_initial.xml has kBoss only. A mob without roles is recalculated as kTrash, and that class is not
// there, so the mob must stay exactly as it was. Before the fix it got a new level, lost its flags,
// skills and spells, got the worst possible saves and the kTrash role.
TEST_F(MobClassesRecalc, NoClassForAnyRole_MobUnchanged) {
	LoadClasses("data/mob_classes/test_initial.xml");
	ASSERT_FALSE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));

	auto mob = MakeMob();
	SetSave(mob.get(), ESaving::kCritical, 7);
	mob->SetFlag(EMobFlag::kNoBash);

	EXPECT_FALSE(ApplyMobParams(mob.get(), 30, 10, 0));

	EXPECT_EQ(10, GetRealLevel(mob.get()));
	EXPECT_EQ(7, GetSave(mob.get(), ESaving::kCritical));
	EXPECT_TRUE(mob->IsFlagged(EMobFlag::kNoBash));
	EXPECT_FALSE(mob->get_role(RoleBit(EMobClass::kTrash)));
}

// In test_missing_sections.xml kBoss configures the will save only. The will save gets the class
// value; the other saves keep the mob's own modifiers instead of becoming the worst possible.
TEST_F(MobClassesRecalc, SavesNotInClass_KeepMobValues) {
	LoadClasses("data/mob_classes/test_missing_sections.xml");
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	SetSave(mob.get(), ESaving::kWill, 3);
	SetSave(mob.get(), ESaving::kCritical, 7);
	SetSave(mob.get(), ESaving::kStability, 8);
	SetSave(mob.get(), ESaving::kReflex, 9);

	EXPECT_TRUE(ApplyMobParams(mob.get(), 30, 10, 0));

	// level 30 + boss_add_lvl 10 = 40; will = round(21 * 40 / 30) = 28
	EXPECT_EQ(40, GetRealLevel(mob.get()));
	EXPECT_EQ(28, CalcSaving(mob.get(), mob.get(), ESaving::kWill, false));
	EXPECT_EQ(7, GetSave(mob.get(), ESaving::kCritical));
	EXPECT_EQ(8, GetSave(mob.get(), ESaving::kStability));
	EXPECT_EQ(9, GetSave(mob.get(), ESaving::kReflex));
}

// test_over_limits.xml sets every value far outside the mob limits. The recalc must cut them to
// mob_limits.h, the same ranges OLC and the loaders use. Before the fix morale, initiative, cast
// success, hitroll and the damage percent were taken as is, the resists were cut to 95, and spell
// charges wrapped around in the ubyte (1000 -> 232).
TEST_F(MobClassesRecalc, ValuesOutOfLimits_Clamped) {
	LoadClasses("data/mob_classes/test_over_limits.xml");
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kTrash), true);

	EXPECT_TRUE(ApplyMobParams(mob.get(), 30, 10, 0));

	EXPECT_EQ(mob_limits::kBaseStat.max, mob->GetInbornStr());
	EXPECT_EQ(mob_limits::kResistance.max, GET_RESIST(mob, EResist::kFire));
	EXPECT_EQ(mob_limits::kSpecialResist.max, GET_MR(mob));
	EXPECT_EQ(mob_limits::kMorale.max, GET_MORALE(mob));
	EXPECT_EQ(mob_limits::kInitiative.min, GET_INITIATIVE(mob));
	EXPECT_EQ(mob_limits::kCastSuccess.max, GET_CAST_SUCCESS(mob));
	EXPECT_EQ(mob_limits::kHitroll.max, GET_HR(mob));
	EXPECT_EQ(mob_limits::kDamagePercent.max, mob->add_abils.percent_physdam_add);
	EXPECT_EQ(mob_limits::kSize.max, GET_SIZE(mob));
	EXPECT_EQ(mob_limits::kSpellCharges.max, GET_SPELL_MEM(mob, ESpell::kCureLight));
}

// A breathing mob with two roles: kBoss gives 10 dice, kTrash 5. The best of the roles is 10, cut
// once to 8. Before the fix the cut ran inside the role loop: kBoss set 10 and cut it to 8, kTrash
// lost to 8 and cut it again to 6. The dice size of 1 was cut to 0, leaving no melee damage at all.
TEST_F(MobClassesRecalc, BreathingMob_DiceCutOnce) {
	LoadClasses("data/mob_classes/test_breath_dice.xml");
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kBoss));
	ASSERT_TRUE(MUD::MobClasses().IsAvailable(EMobClass::kTrash));

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	mob->SetFlag(EMobFlag::kFireBreath);

	EXPECT_TRUE(ApplyMobParams(mob.get(), 30, 0, 0));

	EXPECT_EQ(8, GET_NDD(mob));
	EXPECT_EQ(1, GET_SDD(mob));
}

// The same classes without breathing: no cut.
TEST_F(MobClassesRecalc, NotBreathingMob_DiceNotCut) {
	LoadClasses("data/mob_classes/test_breath_dice.xml");

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->set_role(RoleBit(EMobClass::kTrash), true);

	EXPECT_TRUE(ApplyMobParams(mob.get(), 30, 0, 0));

	EXPECT_EQ(10, GET_NDD(mob));
	EXPECT_EQ(1, GET_SDD(mob));
}

// kBoss comes first and does not set morale; kTrash sets 50. The mob's own morale of 150 must not
// take part: the class value replaces it. Before the fix kBoss used up the "first pass", and kTrash's
// 50 then lost to the mob's own 150. Hitroll is set by both roles: the best one (20) wins. Damroll is
// set by neither and stays the mob's own.
TEST_F(MobClassesRecalc, MobOwnValue_NotInCompetition) {
	LoadClasses("data/mob_classes/test_role_order.xml");

	auto mob = MakeMob();
	mob->set_role(RoleBit(EMobClass::kBoss), true);
	mob->set_role(RoleBit(EMobClass::kTrash), true);
	GET_MORALE(mob) = 150;
	GET_HR(mob) = 100;
	GET_DR(mob) = 7;

	EXPECT_TRUE(ApplyMobParams(mob.get(), 30, 0, 0));

	EXPECT_EQ(50, GET_MORALE(mob));
	EXPECT_EQ(20, GET_HR(mob));
	EXPECT_EQ(7, GET_DR(mob));
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
