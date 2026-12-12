// Part of Bylins http://www.mud.ru
// Unit tests for ApplyMobParams: recalculating one mob by its mob classes (cfg/mob_classes.xml).

#include "gameplay/classes/recalc_mob_params_by_vnum.h"
#include "gameplay/classes/mob_classes_info.h"
#include "gameplay/mechanics/saving.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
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

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
