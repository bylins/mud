// issue #4406: вместимость комнаты -- сколько игроков может быть в ней одновременно.

#include "gameplay/mechanics/room_capacity.h"

#include <gtest/gtest.h>

#include "engine/db/db.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"

#include <ctime>
#include <memory>
#include <vector>

namespace room_capacity_test {

using room_capacity::EEntryRefusal;

// Две комнаты сверх kNowhere: откуда идут и куда.
class RoomCapacity : public ::testing::Test {
	std::size_t saved_world_size_ = world.size();
	std::vector<CharData::shared_ptr> chars_;

 protected:
	RoomRnum outside{0};
	RoomRnum inside{0};

	void SetUp() override {
		while (world.size() < saved_world_size_ + 2 || world.size() < 3) {
			auto *room = new RoomData();
			room->vnum = kRoomVnum + static_cast<int>(world.size());
			world.push_back(room);
		}
		outside = static_cast<RoomRnum>(world.size() - 2);
		inside = static_cast<RoomRnum>(world.size() - 1);
	}

	void TearDown() override {
		for (const auto &ch : chars_) {
			if (ch->in_room != kNowhere) {
				world[ch->in_room]->people.remove(ch.get());
			}
		}
		chars_.clear();
		while (world.size() > saved_world_size_) {
			delete world.back();
			world.pop_back();
		}
	}

	CharData *MakePlayer(RoomRnum room) {
		auto ch = std::make_shared<CharData>();
		ch->player_specials = std::make_shared<player_special_data>();
		ch->set_level(10);
		Place(ch.get(), room);
		chars_.push_back(ch);
		return ch.get();
	}

	CharData *MakeMob(RoomRnum room) {
		auto ch = std::make_shared<CharData>();
		ch->SetNpcAttribute(true);
		ch->player_specials = player_special_data::s_for_mobiles;
		Place(ch.get(), room);
		chars_.push_back(ch);
		return ch.get();
	}

	static void Place(CharData *ch, RoomRnum room) {
		ch->in_room = room;
		world[room]->people.push_back(ch);
	}

	static void SetPvpState(CharData *ch) {
		ch->player_specials->may_rent = time(nullptr) + 600;
	}

	static constexpr int kRoomVnum = 440600;
};

TEST_F(RoomCapacity, UnlimitedByDefault) {
	EXPECT_EQ(room_capacity::Limit(world[inside]), RoomData::kRoomCapacityUnlimited);
	for (int i = 0; i < 5; ++i) {
		MakePlayer(inside);
	}
	auto *walker = MakePlayer(outside);
	SetPvpState(walker);
	EXPECT_EQ(room_capacity::CheckEntry(walker, inside), EEntryRefusal::kNone);
}

TEST_F(RoomCapacity, NegativeMeansUnlimited) {
	world[inside]->capacity = -1;
	EXPECT_EQ(room_capacity::Limit(world[inside]), RoomData::kRoomCapacityUnlimited);
	MakePlayer(inside);
	EXPECT_EQ(room_capacity::CheckEntry(MakePlayer(outside), inside), EEntryRefusal::kNone);
}

TEST_F(RoomCapacity, CountsOnlyPlayers) {
	world[inside]->capacity = 2;
	auto *walker = MakePlayer(outside);
	MakeMob(inside);
	MakeMob(inside);
	MakePlayer(inside);
	EXPECT_EQ(room_capacity::CountOccupants(world[inside]), 1);
	EXPECT_EQ(room_capacity::CheckEntry(walker, inside), EEntryRefusal::kNone);

	MakePlayer(inside);
	EXPECT_EQ(room_capacity::CheckEntry(walker, inside), EEntryRefusal::kNoRoom);
}

// Бессмертные тоже не ограничены и места не занимают, но бессмертного без базы богов (privilege.xml) в
// тесте не сделать, поэтому здесь только мобы.
TEST_F(RoomCapacity, MobsAreNotLimited) {
	world[inside]->capacity = 1;
	MakePlayer(inside);
	EXPECT_EQ(room_capacity::CheckEntry(MakeMob(outside), inside), EEntryRefusal::kNone);
}

TEST_F(RoomCapacity, TunnelFlagMeansOne) {
	world[inside]->set_flag(ERoomFlag::kTunnel);
	EXPECT_EQ(room_capacity::Limit(world[inside]), 1);
	auto *walker = MakePlayer(outside);
	EXPECT_EQ(room_capacity::CheckEntry(walker, inside), EEntryRefusal::kNone);
	MakePlayer(inside);
	EXPECT_EQ(room_capacity::CheckEntry(walker, inside), EEntryRefusal::kNoRoom);

	// Флаг строже поля: вместимость 3 не делает однопроходную комнату шире.
	world[inside]->capacity = 3;
	EXPECT_EQ(room_capacity::Limit(world[inside]), 1);
}

TEST_F(RoomCapacity, PvpStateBarsAnyLimitedRoom) {
	world[inside]->capacity = 5;
	auto *walker = MakePlayer(outside);
	SetPvpState(walker);
	EXPECT_EQ(room_capacity::CheckEntry(walker, inside), EEntryRefusal::kPvpState);

	world[inside]->capacity = RoomData::kRoomCapacityUnlimited;
	world[inside]->set_flag(ERoomFlag::kTunnel);
	EXPECT_EQ(room_capacity::CheckEntry(walker, inside), EEntryRefusal::kPvpState);
}

TEST_F(RoomCapacity, AlreadyInsideIsNotRefused) {
	world[inside]->capacity = 1;
	auto *occupant = MakePlayer(inside);
	SetPvpState(occupant);
	EXPECT_EQ(room_capacity::CheckEntry(occupant, inside), EEntryRefusal::kNone);
}

} // namespace room_capacity_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
