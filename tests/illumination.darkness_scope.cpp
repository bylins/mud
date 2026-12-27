// is_dark на время одного act(): пока жив RoomDarknessScope, освещенность комнаты считается один
// раз, ForgetRoomDarkness заставляет посчитать заново, а вне области is_dark считает каждый раз,
// как раньше.

#include <gtest/gtest.h>

#include "gameplay/mechanics/illumination.h"
#include "engine/db/db.h"
#include "engine/entities/room_data.h"

#include <cstddef>

namespace illumination_darkness_scope_test {

// kNowhere == 0, поэтому нулевая комната -- пустышка, работаем во второй. Комната "в помещении":
// там ночь не темнит, и освещенность зависит только от флага kDarked.
class RoomFixture : public ::testing::Test {
 protected:
	std::size_t saved_world_size_ = world.size();
	RoomRnum room_rn{0};

	void SetUp() override {
		while (world.size() < 2) {
			auto *filler = new RoomData();
			filler->vnum = kRoomVnum + static_cast<int>(world.size());
			world.push_back(filler);
		}
		room_rn = static_cast<RoomRnum>(world.size() - 1);
		world[room_rn]->sector_type = ESector::kInside;
		world[room_rn]->unset_flag(ERoomFlag::kDarked);
	}

	void TearDown() override {
		while (world.size() > saved_world_size_) {
			delete world.back();
			world.pop_back();
		}
	}

	static constexpr int kRoomVnum = 970200;
};

TEST_F(RoomFixture, OutsideScopeDarknessIsRecalculatedEveryTime) {
	EXPECT_FALSE(is_dark(room_rn));
	world[room_rn]->set_flag(ERoomFlag::kDarked);
	EXPECT_TRUE(is_dark(room_rn));
}

TEST_F(RoomFixture, InsideScopeDarknessIsCalculatedOnce) {
	const RoomDarknessScope scope;
	EXPECT_FALSE(is_dark(room_rn));
	world[room_rn]->set_flag(ERoomFlag::kDarked);
	EXPECT_FALSE(is_dark(room_rn));
}

TEST_F(RoomFixture, ForgetMakesScopeRecalculate) {
	const RoomDarknessScope scope;
	EXPECT_FALSE(is_dark(room_rn));
	world[room_rn]->set_flag(ERoomFlag::kDarked);
	ForgetRoomDarkness();
	EXPECT_TRUE(is_dark(room_rn));
}

TEST_F(RoomFixture, RememberedValueEndsWithOutermostScope) {
	{
		const RoomDarknessScope outer;
		EXPECT_FALSE(is_dark(room_rn));
		{
			const RoomDarknessScope inner;
			world[room_rn]->set_flag(ERoomFlag::kDarked);
		}
		EXPECT_FALSE(is_dark(room_rn));
	}
	EXPECT_TRUE(is_dark(room_rn));
}

}  // namespace illumination_darkness_scope_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
