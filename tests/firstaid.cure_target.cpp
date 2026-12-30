// First aid cures what was cast on the target, not what its worn items give: such an affect has no
// spell behind it, its potency is 0, so first aid used to pick it first and strip it until re-wear.

#include "char.utilities.hpp"

#include <gtest/gtest.h>

#include "engine/entities/room_data.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/skills/firstaid.h"

// Named, not anonymous: in a unity build anonymous namespaces of different files share one TU,
// and RoomFixture collides with the one in resist.cap.cpp.
namespace firstaid_cure_target_test {

// Affect recalculation needs a real room: the zero one is kNowhere.
class RoomFixture {
	std::size_t saved_world_size_ = world.size();

 public:
	RoomRnum room_rn{0};

	RoomFixture() {
		while (world.size() < 2) {
			auto *room = new RoomData();
			room->vnum = kRoomVnum + static_cast<int>(world.size());
			world.push_back(room);
		}
		room_rn = static_cast<RoomRnum>(world.size() - 1);
	}

	~RoomFixture() {
		while (world.size() > saved_world_size_) {
			delete world.back();
			world.pop_back();
		}
	}

	static constexpr int kRoomVnum = 970400;
};

Affect<EApply> Node(EAffect type, float potency, const AffectFlags &flags) {
	Affect<EApply> af;
	af.affect_type = type;
	af.location = EApply::kNone;
	af.duration = 10;
	af.potency = potency;
	af.battleflag = flags;
	return af;
}

// The !flee of a worn item, flagged as affects.xml flags kNoFlee.
Affect<EApply> ItemNoFlee() {
	auto af = Node(EAffect::kNoFlee, 0.0f, AffectFlags{kAfCurable, kAfDispellable, kAfDebuff, kAfFromEquipment});
	af.duration = -1;
	return af;
}

int CountOf(const CharData &ch, EAffect type) {
	int n = 0;
	for (const auto &af : ch.affected) {
		n += (af && af->affect_type == type) ? 1 : 0;
	}
	return n;
}

TEST(FirstAidCureTarget, SkipsWhatAWornItemGives) {
	RoomFixture rooms;
	test_utils::CharacterBuilder builder;
	builder.create_new();
	const auto ch = builder.get();
	ch->in_room = rooms.room_rn;

	affect_to_char_with_own_flags(ch.get(), ItemNoFlee());
	EXPECT_EQ(firstaid::PickCureTarget(ch.get(), EAffect::kUndefined), nullptr);
	EXPECT_EQ(firstaid::PickCureTarget(ch.get(), EAffect::kNoFlee), nullptr);

	affect_to_char_with_own_flags(ch.get(), Node(EAffect::kSlow, 5.0f, AffectFlags{kAfCurable, kAfDebuff}));
	const auto picked = firstaid::PickCureTarget(ch.get(), EAffect::kUndefined);
	ASSERT_NE(picked, nullptr);
	EXPECT_EQ(picked->affect_type, EAffect::kSlow);
}

TEST(FirstAidCureTarget, CuringACastAffectLeavesTheItemsOne) {
	RoomFixture rooms;
	test_utils::CharacterBuilder builder;
	builder.create_new();
	const auto ch = builder.get();
	ch->in_room = rooms.room_rn;

	affect_to_char_with_own_flags(ch.get(), ItemNoFlee());
	affect_to_char_with_own_flags(ch.get(), Node(EAffect::kNoFlee, 1.0f, AffectFlags{kAfCurable, kAfDebuff}));
	ASSERT_EQ(CountOf(*ch, EAffect::kNoFlee), 2);
	const auto picked = firstaid::PickCureTarget(ch.get(), EAffect::kNoFlee);
	ASSERT_NE(picked, nullptr);
	EXPECT_FALSE(IS_SET(picked->battleflag, kAfFromEquipment));

	firstaid::RemoveCuredAffect(ch.get(), EAffect::kNoFlee);
	ASSERT_EQ(CountOf(*ch, EAffect::kNoFlee), 1);
	EXPECT_TRUE(IS_SET(ch->affected.front()->battleflag, kAfFromEquipment));
}

}  // namespace firstaid_cure_target_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
