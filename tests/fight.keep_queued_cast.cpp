// issue #4529: a spell queued on a mob survives the mob switching its target or being stunned --
// the mob is still in the fight and in the room. A real end of the fight still drops the queue.

#include "char.utilities.hpp"

#include <gtest/gtest.h>

#include "engine/db/db.h"
#include "gameplay/fight/fight.h"
#include "gameplay/magic/spells_constants.h"
#include "gameplay/skills/resque.h"

#include <list>
#include <memory>
#include <vector>

extern std::list<combat_list_element> combat_list;

namespace fight_keep_queued_cast_test {

class WorldFixture {
	IndexData *saved_index_ = mob_index;
	CharData *saved_proto_ = mob_proto;
	std::size_t saved_world_size_ = world.size();
	std::vector<IndexData> index_;
	std::unique_ptr<CharData[]> proto_;

 public:
	RoomRnum here{0};

	WorldFixture() : index_{IndexData(kProtoVnum)}, proto_(new CharData[1]) {
		proto_[0].SetNpcAttribute(true);
		proto_[0].player_specials = player_special_data::s_for_mobiles;
		mob_index = index_.data();
		mob_proto = proto_.get();
		while (world.size() < saved_world_size_ + 2 || world.size() < 2) {
			auto *room = new RoomData();
			room->vnum = kRoomVnum + static_cast<int>(world.size());
			world.push_back(room);
		}
		here = static_cast<RoomRnum>(world.size() - 1);
	}

	~WorldFixture() {
		combat_list.clear();
		while (world.size() > saved_world_size_) {
			delete world.back();
			world.pop_back();
		}
		mob_index = saved_index_;
		mob_proto = saved_proto_;
	}

	CharData::shared_ptr MakeMob() {
		auto mob = std::make_shared<CharData>();
		mob->SetNpcAttribute(true);
		mob->player_specials = player_special_data::s_for_mobiles;
		mob->set_rnum(0);
		mob->SetFlag(EMobFlag::kNpc);
		mob->SetPosition(EPosition::kStand);
		mob->in_room = here;
		world[here]->people.push_back(mob.get());
		return mob;
	}

	static constexpr int kProtoVnum = 9703;
	static constexpr int kRoomVnum = 970300;
};

// The guard turns from the caster to the tank: the caster's queued spell on the guard stays.
TEST(Fight_KeepQueuedCast, MobSwitchKeepsQueueOnIt) {
	WorldFixture fixture;
	auto caster = fixture.MakeMob();
	auto tank = fixture.MakeMob();
	auto guard = fixture.MakeMob();
	SetFighting(caster.get(), guard.get());
	SetFighting(tank.get(), guard.get());
	SetFighting(guard.get(), caster.get());
	caster->SetCast(ESpell::kSacrifice, ESpell::kSacrifice, guard.get(), nullptr, nullptr);

	SwitchEnemy(guard.get(), tank.get());

	EXPECT_EQ(guard->GetEnemy(), tank.get());
	EXPECT_EQ(caster->GetEnemy(), guard.get());
	EXPECT_EQ(caster->GetCastSpell(), ESpell::kSacrifice);
	EXPECT_EQ(caster->GetCastChar(), guard.get());
}

// A heal queued on the tank stays when a mob turns away from him.
TEST(Fight_KeepQueuedCast, MobSwitchKeepsQueueOnOldTarget) {
	WorldFixture fixture;
	auto healer = fixture.MakeMob();
	auto tank = fixture.MakeMob();
	auto caster = fixture.MakeMob();
	auto guard = fixture.MakeMob();
	SetFighting(healer.get(), guard.get());
	SetFighting(tank.get(), guard.get());
	SetFighting(caster.get(), guard.get());
	SetFighting(guard.get(), tank.get());
	healer->SetCast(ESpell::kHeal, ESpell::kHeal, tank.get(), nullptr, nullptr);

	SwitchEnemy(guard.get(), caster.get());

	EXPECT_EQ(healer->GetCastSpell(), ESpell::kHeal);
	EXPECT_EQ(healer->GetCastChar(), tank.get());
}

// Stunned: the guard leaves the fight in mode 2 (ForceReposition), the caster keeps fighting it and
// keeps the queued spell.
TEST(Fight_KeepQueuedCast, StunKeepsQueueOnIt) {
	WorldFixture fixture;
	auto caster = fixture.MakeMob();
	auto guard = fixture.MakeMob();
	SetFighting(caster.get(), guard.get());
	SetFighting(guard.get(), caster.get());
	caster->SetCast(ESpell::kSacrifice, ESpell::kSacrifice, guard.get(), nullptr, nullptr);

	stop_fighting(guard.get(), 2);

	EXPECT_EQ(guard->GetEnemy(), nullptr);
	EXPECT_EQ(caster->GetEnemy(), guard.get());
	EXPECT_EQ(caster->GetCastSpell(), ESpell::kSacrifice);
}

// The guard really leaves the fight: the queue on it goes, as before.
TEST(Fight_KeepQueuedCast, RealStopDropsQueue) {
	WorldFixture fixture;
	auto caster = fixture.MakeMob();
	auto guard = fixture.MakeMob();
	SetFighting(caster.get(), guard.get());
	SetFighting(guard.get(), caster.get());
	caster->SetCast(ESpell::kSacrifice, ESpell::kSacrifice, guard.get(), nullptr, nullptr);

	stop_fighting(guard.get(), false);

	EXPECT_EQ(caster->GetCastSpell(), ESpell::kUndefined);
	EXPECT_EQ(caster->GetCastChar(), nullptr);
}

// The tank rescues the caster: a heal queued on the caster stays, the caster's own queue goes with
// him out of the fight, the guard turns to the tank.
TEST(Fight_KeepQueuedCast, RescueKeepsQueueOnRescued) {
	WorldFixture fixture;
	auto healer = fixture.MakeMob();
	auto tank = fixture.MakeMob();
	auto caster = fixture.MakeMob();
	auto guard = fixture.MakeMob();
	SetFighting(healer.get(), guard.get());
	SetFighting(caster.get(), guard.get());
	SetFighting(guard.get(), caster.get());
	healer->SetCast(ESpell::kHeal, ESpell::kHeal, caster.get(), nullptr, nullptr);
	caster->SetCast(ESpell::kSacrifice, ESpell::kSacrifice, guard.get(), nullptr, nullptr);

	fighting_rescue(tank.get(), caster.get(), guard.get());

	EXPECT_EQ(guard->GetEnemy(), tank.get());
	EXPECT_EQ(caster->GetEnemy(), nullptr);
	EXPECT_EQ(caster->GetCastSpell(), ESpell::kUndefined);
	EXPECT_EQ(healer->GetCastSpell(), ESpell::kHeal);
	EXPECT_EQ(healer->GetCastChar(), caster.get());
}

// One mob rescues another: the caster keeps fighting the rescued mob and keeps the spell queued on it.
TEST(Fight_KeepQueuedCast, MobRescueKeepsQueueOnRescuedMob) {
	WorldFixture fixture;
	auto caster = fixture.MakeMob();
	auto guard = fixture.MakeMob();
	auto helper = fixture.MakeMob();
	SetFighting(caster.get(), guard.get());
	SetFighting(guard.get(), caster.get());
	caster->SetCast(ESpell::kSacrifice, ESpell::kSacrifice, guard.get(), nullptr, nullptr);

	fighting_rescue(helper.get(), guard.get(), caster.get());

	EXPECT_EQ(caster->GetEnemy(), helper.get());
	EXPECT_EQ(caster->GetCastSpell(), ESpell::kSacrifice);
	EXPECT_EQ(caster->GetCastChar(), guard.get());
}

}  // namespace fight_keep_queued_cast_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
