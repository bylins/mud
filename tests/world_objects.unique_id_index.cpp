#include <gtest/gtest.h>

#include "engine/core/obj_handler.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/world_objects.h"
#include "engine/entities/char_player.h"
#include "engine/entities/obj_data.h"
#include "gameplay/mechanics/inventory.h"

#include <memory>
#include <vector>

namespace {

class WorldObjectsUniqueIdIndex : public ::testing::Test {
 protected:
	static constexpr ObjVnum kVnum = 990705;

	void SetUp() override {
		rnum_ = GetObjRnum(kVnum);
		if (rnum_ < 0) {
			rnum_ = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(kVnum), kVnum));
		}
		player_ = std::make_shared<Player>();
		player_->player_specials = std::make_shared<player_special_data>();
		player_->set_name("Проверка");
	}

	void TearDown() override {
		for (auto &obj : objects_) {
			if (obj->get_carried_by()) {
				RemoveObjFromChar(obj.get());
			}
			world_objects.remove(obj.get());
		}
	}

	ObjData *Make(const long unique_id, const int timer = 100) {
		auto obj = world_objects.create_raw_from_prototype_by_rnum(rnum_);
		obj->set_unique_id(unique_id);
		obj->set_timer(timer);
		objects_.push_back(obj);
		return obj.get();
	}

	static int Count(const long unique_id) {
		int count = 0;
		world_objects.foreach_with_unique_id(unique_id, [&count](ObjData *) { ++count; });
		return count;
	}

	ObjRnum rnum_ = kNothing;
	std::shared_ptr<Player> player_;
	std::vector<ObjData::shared_ptr> objects_;
};

TEST_F(WorldObjectsUniqueIdIndex, FollowsUniqueIdChangesAndRemoval) {
	auto *obj = Make(0);
	EXPECT_EQ(Count(0), 0);

	obj->set_unique_id(7700001);
	EXPECT_EQ(Count(7700001), 1);

	obj->set_unique_id(7700002);
	EXPECT_EQ(Count(7700001), 0);
	EXPECT_EQ(Count(7700002), 1);

	world_objects.remove(obj);
	objects_.clear();
	EXPECT_EQ(Count(7700002), 0);
}

TEST_F(WorldObjectsUniqueIdIndex, SingleObjectIsNotDupe) {
	auto *obj = Make(7700011);
	Make(7700012);
	PlaceObjToInventory(obj, player_.get());
	EXPECT_GT(obj->get_timer(), 0);
	EXPECT_FALSE(obj->has_flag(EObjFlag::kNosell));
}

TEST_F(WorldObjectsUniqueIdIndex, CopyWithSameUniqueIdIsDupe) {
	Make(7700021);
	auto *copy = Make(7700021);
	PlaceObjToInventory(copy, player_.get());
	EXPECT_EQ(copy->get_timer(), 0);
	EXPECT_TRUE(copy->has_flag(EObjFlag::kNosell));
}

TEST_F(WorldObjectsUniqueIdIndex, DecayedCopyIsNotCounted) {
	Make(7700031, 0);
	auto *obj = Make(7700031);
	PlaceObjToInventory(obj, player_.get());
	EXPECT_GT(obj->get_timer(), 0);
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
