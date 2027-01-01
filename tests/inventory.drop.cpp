#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "engine/ui/cmd/do_get.h"
#include "engine/core/obj_handler.h"
#include "engine/db/db.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/world_objects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/ui/cmd/do_drop.h"
#include "engine/ui/cmd/do_give.h"
#include "engine/ui/cmd/do_employ.h"
#include "engine/ui/cmd/do_equip.h"
#include "engine/ui/cmd/do_remove.h"
#include "gameplay/mechanics/auto_bag.h"
#include "gameplay/mechanics/inventory.h"
#include "engine/ui/cmd/do_put.h"
#include "utils/utils.h"

namespace {
class DropFromBagTest : public ::testing::Test {
 protected:
	CharData player;
	std::vector<ObjData::shared_ptr> objects;
	ObjData *bag = nullptr;
	const size_t old_size = world.size();
	const RoomRnum old_top = top_of_world;

	ObjData *Make(const char *name, EObjType type = EObjType::kWeapon) {
		constexpr ObjVnum vnum = 921054;
		auto rnum = obj_proto.get_rnum(vnum);
		if (rnum == kNothing) {
			rnum = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(vnum), vnum));
		}
		objects.push_back(world_objects.create_raw_from_prototype_by_rnum(rnum));
		auto *obj = objects.back().get();
		obj->set_aliases(name);
		obj->set_type(type);
		obj->set_weight(2);
		return obj;
	}

	ObjData *Pack(const char *name = "нож") {
		auto *item = Make(name);
		PlaceObjIntoObj(item, bag);
		return item;
	}

	void SetUp() override {
		if (world.empty()) {
			world.push_back(new RoomData());
		}
		auto *room = new RoomData();
		room->vnum = 921001;
		room->sector_type = ESector::kCity;
		room->script = std::make_shared<Script>();
		world.push_back(room);
		top_of_world = static_cast<RoomRnum>(world.size() - 1);
		player.in_room = top_of_world;
		player.player_specials = std::make_shared<player_special_data>();
		bag = Make("дорожный сундук", EObjType::kContainer);
		bag->SetValue(ObjVal::EValueKey::kContainerFlags, 0);
		bag->set_carried_by(&player);
		player.carrying = bag;
		IS_CARRYING_W(&player) = bag->get_weight();
		IS_CARRYING_N(&player) = 1;
	}

	void TearDown() override {
		player.carrying = nullptr;
		player.in_room = kNowhere;
		for (auto &obj : objects) {
			if (obj->get_in_room() != kNowhere) {
				RemoveObjFromRoom(obj.get(), false);
			}
			obj->set_carried_by(nullptr);
			obj->set_in_obj(nullptr);
			obj->set_contains(nullptr);
			obj->set_next_content(nullptr);
			world_objects.remove(obj);
		}
		while (world.size() > old_size) {
			delete world.back();
			world.pop_back();
		}
		top_of_world = old_top;
	}

	void Drop(std::string args) {
		DoDrop(&player, args.data(), 0, 0);
	}
};

TEST_F(DropFromBagTest, RejectedDepotItemsAreSkippedAndNotCountedAsStored) {
	DescriptorData descriptor;
	descriptor.output = descriptor.small_outbuf;
	player.desc = &descriptor;

	const auto previous_depot = system_obj::PERS_CHEST_RNUM;
	system_obj::PERS_CHEST_RNUM = bag->get_rnum();
	for (int i = 0; i < 3; ++i) {
		auto *knife = Make("нож");
		knife->set_extra_flag(EObjFlag::kDecay);
		PlaceObjToInventory(knife, &player);
	}

	for (std::string args : {"все.нож сундук", "3 нож сундук"}) {
		descriptor.bufspace = kSmallBufsize - 1;
		descriptor.bufptr = 0;
		*descriptor.output = '\0';
		do_put(&player, args.data(), 0, 0);
		const std::string output(descriptor.output);
		EXPECT_NE(output.find("Положено 0 из 3. Пропущено 3."), std::string::npos) << output;
		EXPECT_EQ(IS_CARRYING_N(&player), 4);
	}
	system_obj::PERS_CHEST_RNUM = previous_depot;
	player.desc = nullptr;
}

TEST_F(DropFromBagTest, DirectTransferKeepsInventoryAndUpdatesWeight) {
	auto *item = Pack();
	auto *loose = Make("нож");
	loose->set_carried_by(&player);
	bag->set_next_content(loose);
	IS_CARRYING_W(&player) += loose->get_weight();
	IS_CARRYING_N(&player) = 100;
	Drop("нож из дорожный.сундук");
	EXPECT_EQ(player.in_room, item->get_in_room());
	EXPECT_EQ(nullptr, item->get_in_obj());
	EXPECT_EQ(nullptr, item->get_carried_by());
	EXPECT_EQ(nullptr, bag->get_contains());
	EXPECT_EQ(2, bag->get_weight());
	EXPECT_EQ(4, player.GetCarryingWeight());
	EXPECT_EQ(100, player.GetCarryingQuantity());
	EXPECT_EQ(loose, bag->get_next_content());
	EXPECT_EQ(&player, loose->get_carried_by());
	EXPECT_TRUE(player.IsFlagged(EPlrFlag::kCrashSave));
}

TEST_F(DropFromBagTest, QuantityAndAllOnlySelectTheRequestedContents) {
	Pack();
	Pack();
	Pack();
	auto *apple = Pack("яблоко");
	Drop("2 нож из сундук");
	EXPECT_EQ(2u, world.back()->contents.size());
	Drop("все.нож из сундук");
	EXPECT_EQ(3u, world.back()->contents.size());
	EXPECT_EQ(apple, bag->get_contains());
	Drop("все из сундук");
	EXPECT_EQ(4u, world.back()->contents.size());
	EXPECT_EQ(nullptr, bag->get_contains());
	EXPECT_EQ(bag, player.carrying);
}

TEST_F(DropFromBagTest, InvalidRequestsNeverFallBackToInventory) {
	auto *item = Pack();
	for (const auto *args : {"все из", "все из мешок", "все сундук", "все из сундук еще", "0 нож из сундук",
							 "9999999999999999999999 нож из сундук", "все. из сундук", "3 все из сундук"}) {
		Drop(args);
		EXPECT_EQ(bag, player.carrying) << args;
		EXPECT_EQ(item, bag->get_contains()) << args;
		EXPECT_TRUE(world.back()->contents.empty()) << args;
	}
}

TEST_F(DropFromBagTest, ClosedBagAndNoDropItemsStayPut) {
	auto *item = Pack();
	auto *bound = Pack("яблоко");
	bound->set_extra_flag(EObjFlag::kNodrop);
	bag->SetValue(ObjVal::EValueKey::kContainerFlags, EContainerFlag::kShutted);
	Drop("все из сундук");
	EXPECT_TRUE(world.back()->contents.empty());
	bag->SetValue(ObjVal::EValueKey::kContainerFlags, 0);
	Drop("all from сундук");
	EXPECT_EQ(bound, bag->get_contains());
	EXPECT_EQ(bag, bound->get_in_obj());
	EXPECT_EQ(player.in_room, item->get_in_room());
}

TEST_F(DropFromBagTest, AmbiguousSourceAndForbiddenRoomDoNotRemoveAnything) {
	auto *item = Pack();
	auto *other = Make("старый сундук", EObjType::kContainer);
	other->SetValue(ObjVal::EValueKey::kContainerFlags, 0);
	other->set_carried_by(&player);
	bag->set_next_content(other);
	Drop("все из сундук");
	EXPECT_EQ(item, bag->get_contains());
	world.back()->set_flag(ERoomFlag::kNoItem);
	Drop("все из дорожный.сундук");
	EXPECT_EQ(item, bag->get_contains());
	EXPECT_TRUE(world.back()->contents.empty());
}

TEST_F(DropFromBagTest, ItemMovedByAnotherDropIsSkipped) {
	auto *item = Pack();
	RemoveObjFromObj(item, false);
	auto *other = Make("мешок", EObjType::kContainer);
	PlaceObjIntoObj(item, other);
	PerformDrop(&player, item, bag);
	EXPECT_EQ(item, other->get_contains());
	EXPECT_EQ(other, item->get_in_obj());
	EXPECT_TRUE(world.back()->contents.empty());
}

TEST_F(DropFromBagTest, PlainDropStillUsesInventory) {
	auto *packed = Pack();
	auto *loose = Make("нож");
	bag->set_next_content(loose);
	loose->set_carried_by(&player);
	IS_CARRYING_W(&player) += loose->get_weight();
	IS_CARRYING_N(&player) = 2;
	Drop("нож");
	EXPECT_EQ(player.in_room, loose->get_in_room());
	EXPECT_EQ(packed, bag->get_contains());
	EXPECT_EQ(1, player.GetCarryingQuantity());
}
class BagTransferTest : public DropFromBagTest {
 protected:
	CharData recipient;
	ObjData *target = nullptr;

	void SetUp() override {
		DropFromBagTest::SetUp();
		bag->set_aliases("кожаный дорожный сундук");
		bag->SetValue(ObjVal::EValueKey::kCarryWeight, 100);
		target = Make("холщовый мешок котомка", EObjType::kContainer);
		target->SetValue(ObjVal::EValueKey::kCarryWeight, 100);
		target->SetValue(ObjVal::EValueKey::kContainerFlags, 0);
		target->set_carried_by(&player);
		bag->set_next_content(target);
		IS_CARRYING_N(&player) = 2;
		IS_CARRYING_W(&player) += target->get_weight();
		auto label = std::make_shared<custom_label>();
		label->author = player.get_uid();
		label->text_label = "Запас";
		target->set_custom_label(label);
		recipient.player_specials = std::make_shared<player_special_data>();
		recipient.set_level(kLvlImmortal);
		recipient.in_room = player.in_room;
	}

	void TearDown() override {
		recipient.carrying = nullptr;
		recipient.in_room = kNowhere;
		DropFromBagTest::TearDown();
	}

	void Repack(std::string args) {
		DoRepack(&player, args.data(), 0, 0);
	}

	void Give(std::string args) {
		PerformGiveCommand(&player, args.data(), [&](CharData *, const std::string &name) {
			return name == "иван" ? &recipient : nullptr;
		});
	}
};

TEST_F(BagTransferTest, RepackByAliasAndPersonalLabelWithFullHands) {
	auto *knife = Pack();
	IS_CARRYING_N(&player) = 100;
	Repack("нож из кожаный в запас");
	EXPECT_EQ(target, knife->get_in_obj());
	EXPECT_EQ(nullptr, bag->get_contains());
	EXPECT_EQ(2, bag->get_weight());
	EXPECT_EQ(4, target->get_weight());
	EXPECT_EQ(6, player.GetCarryingWeight());
	EXPECT_EQ(100, player.GetCarryingQuantity());
	EXPECT_TRUE(player.IsFlagged(EPlrFlag::kCrashSave));
	Repack("все из котомка в дорожный.сундук");
	EXPECT_EQ(bag, knife->get_in_obj());
	EXPECT_EQ(nullptr, target->get_contains());
	EXPECT_TRUE(world.back()->contents.empty());
}

TEST_F(BagTransferTest, RepackLeavesOverflowAndRestrictedItemsInSource) {
	Pack();
	Pack();
	auto *bound = Pack("кольцо");
	bound->set_extra_flag(EObjFlag::kNodrop);
	target->SetValue(ObjVal::EValueKey::kCarryWeight, 4);
	Repack("все из сундук в мешок");
	ASSERT_NE(nullptr, target->get_contains());
	EXPECT_EQ(nullptr, target->get_contains()->get_next_content());
	EXPECT_EQ(bag, bound->get_in_obj());
	EXPECT_EQ(6, bag->get_weight());
	EXPECT_EQ(4, target->get_weight());
	EXPECT_EQ(10, player.GetCarryingWeight());
}

TEST_F(BagTransferTest, InvalidRepackLeavesBothBagsUnchanged) {
	auto *item = Pack();
	for (const auto *args : {"все из сундук в кожаный", "все из сундук в нету", "все из сундук",
							"все в мешок", "0 нож из сундук в запас", "все из сундук в мешок ещё"}) {
		Repack(args);
		EXPECT_EQ(item, bag->get_contains()) << args;
		EXPECT_EQ(nullptr, target->get_contains()) << args;
	}
	target->SetValue(ObjVal::EValueKey::kContainerFlags, EContainerFlag::kShutted);
	Repack("нож из сундук в запас");
	EXPECT_EQ(item, bag->get_contains());
}

TEST_F(BagTransferTest, GiveFromBagSupportsBothOrdersAndItemFilters) {
	Pack();
	Pack();
	Pack();
	auto *apple = Pack("яблоко");
	IS_CARRYING_N(&player) = 100;
	Give("2 нож Иван из кожаный");
	EXPECT_EQ(2, recipient.GetCarryingQuantity());
	Give("все.нож из дорожный.сундук Иван");
	EXPECT_EQ(3, recipient.GetCarryingQuantity());
	EXPECT_EQ(apple, bag->get_contains());
	Give("все из сундук Иван");
	EXPECT_EQ(4, recipient.GetCarryingQuantity());
	EXPECT_EQ(&recipient, apple->get_carried_by());
	EXPECT_EQ(nullptr, apple->get_in_obj());
	EXPECT_EQ(100, player.GetCarryingQuantity());
	EXPECT_EQ(4, player.GetCarryingWeight());
	EXPECT_TRUE(player.IsFlagged(EPlrFlag::kCrashSave));
}

TEST_F(BagTransferTest, InvalidGiveDoesNotTouchInventoryOrOtherBags) {
	auto *knife = Pack();
	auto *loose = Make("нож");
	target->set_next_content(loose);
	loose->set_carried_by(&player);
	for (const auto *args : {"все Иван из", "все из сундук", "все Иван из сумка", "все из сундук Пётр",
							"все Иван из сундук ещё", "нож Иван из запас", "0 нож Иван из сундук"}) {
		Give(args);
		EXPECT_EQ(knife, bag->get_contains()) << args;
		EXPECT_EQ(loose, target->get_next_content()) << args;
		EXPECT_EQ(nullptr, recipient.carrying) << args;
	}
}

TEST_F(BagTransferTest, FullRecipientAndNoDropItemLeaveContentsIntact) {
	auto *item = Pack();
	recipient.set_level(1);
	IS_CARRYING_N(&recipient) = 100;
	Give("нож из сундук Иван");
	EXPECT_EQ(item, bag->get_contains());
	IS_CARRYING_N(&recipient) = 0;
	recipient.set_level(kLvlImmortal);
	item->set_extra_flag(EObjFlag::kNodrop);
	Give("все Иван из сундук");
	EXPECT_EQ(item, bag->get_contains());
	EXPECT_EQ(nullptr, recipient.carrying);
	EXPECT_TRUE(world.back()->contents.empty());
}

class BagActionsTest : public BagTransferTest {
 protected:
	void SetUp() override {
		BagTransferTest::SetUp();
		player.set_hit(100);
		player.SetPosition(EPosition::kStand);
		player.set_level(kLvlImmortal);
	}
	ObjData *Helmet() {
		auto *obj = Pack("шлем");
		obj->set_type(EObjType::kArmor);
		obj->set_wear_flag(EWearFlag::kTake);
		obj->set_wear_flag(EWearFlag::kHead);
		return obj;
	}
	void Wear(std::string args) { do_wear(&player, args.data(), 0, 0); }
	void Remove(std::string args) { do_remove(&player, args.data(), 0, 0); }
	void Quaff(std::string args) { do_employ(&player, args.data(), 0, SCMD_QUAFF); }
};

TEST_F(BagActionsTest, SuffixPreservesQuantityNumberAndOptionalTarget) {
	auto_bag::BagArgument arg;
	ASSERT_TRUE(arg.Parse(&player, "10 2 в заПас", auto_bag::Direction::kInto, 2));
	EXPECT_EQ("10 2", arg.args);
	EXPECT_EQ(target, arg.bag.get());
	ASSERT_TRUE(arg.Parse(&player, "свиток Иван из кожаный", auto_bag::Direction::kFrom, 2));
	EXPECT_EQ("свиток иван", arg.args);
	EXPECT_EQ(bag, arg.bag.get());
	ASSERT_TRUE(arg.Parse(&player, "2 шлем", auto_bag::Direction::kInto, 2));
	EXPECT_EQ("2 шлем", arg.args);
	EXPECT_FALSE(arg.bag);
}

TEST_F(BagActionsTest, InvalidBagSuffixHasNoInventoryFallback) {
	auto_bag::BagArgument arg;
	for (const auto *cmd : {"хлеб в", "хлеб в неизвестная", "хлеб из мешок", "хлеб в запас ещё", "хлеб в мешок в запас"}) {
		EXPECT_FALSE(arg.Parse(&player, cmd, auto_bag::Direction::kInto, 2)) << cmd;
	}
	target->SetValue(ObjVal::EValueKey::kContainerFlags, EContainerFlag::kShutted);
	EXPECT_FALSE(arg.Parse(&player, "2 хлеб в запас", auto_bag::Direction::kInto, 2));
}

TEST_F(BagActionsTest, EquipAndRemoveDoNotUseAnInventorySlot) {
	auto *helmet = Helmet();
	IS_CARRYING_N(&player) = 100;
	Wear("шлем из кожаный");
	ASSERT_EQ(helmet, GET_EQ(&player, EEquipPos::kHead));
	EXPECT_EQ(nullptr, helmet->get_in_obj());
	EXPECT_EQ(2, bag->get_weight());
	EXPECT_EQ(4, player.GetCarryingWeight());
	Remove("шлем в запас");
	EXPECT_EQ(nullptr, GET_EQ(&player, EEquipPos::kHead));
	EXPECT_EQ(target, helmet->get_in_obj());
	EXPECT_EQ(4, target->get_weight());
	EXPECT_EQ(6, player.GetCarryingWeight());
	EXPECT_EQ(100, player.GetCarryingQuantity());
}

TEST_F(BagActionsTest, FullOrClosedDestinationLeavesItemEquipped) {
	auto *helmet = Helmet();
	Wear("шлем из дорожный.сундук");
	ASSERT_EQ(helmet, GET_EQ(&player, EEquipPos::kHead));
	target->SetValue(ObjVal::EValueKey::kCarryWeight, 3);
	Remove("шлем в мешок");
	EXPECT_EQ(helmet, GET_EQ(&player, EEquipPos::kHead));
	target->SetValue(ObjVal::EValueKey::kCarryWeight, 100);
	target->SetValue(ObjVal::EValueKey::kContainerFlags, EContainerFlag::kShutted);
	Remove("все в запас");
	EXPECT_EQ(helmet, GET_EQ(&player, EEquipPos::kHead));
	Remove("все в сундук");
	EXPECT_EQ(bag, helmet->get_in_obj());
}

TEST_F(BagActionsTest, OccupiedSlotLeavesSecondItemInSource) {
	Helmet();
	Helmet();
	Wear("все.шлем из сундук");
	ASSERT_NE(nullptr, GET_EQ(&player, EEquipPos::kHead));
	ASSERT_NE(nullptr, bag->get_contains());
	EXPECT_NE(GET_EQ(&player, EEquipPos::kHead), bag->get_contains());
	EXPECT_EQ(4, bag->get_weight());
	Remove("все в сундук");
	EXPECT_EQ(6, bag->get_weight());
}

TEST_F(BagActionsTest, CountedRingsRoundTrip) {
	for (int i = 0; i < 2; ++i) {
		auto *ring = Pack("кольцо");
		ring->set_type(EObjType::kArmor);
		ring->set_wear_flag(EWearFlag::kTake);
		ring->set_wear_flag(EWearFlag::kFinger);
	}
	Wear("2 кольцо из сундук");
	EXPECT_GT(player.GetPosition(), EPosition::kSleep);
	EXPECT_NE(nullptr, GET_EQ(&player, EEquipPos::kFingerR));
	EXPECT_NE(nullptr, GET_EQ(&player, EEquipPos::kFingerL));
	EXPECT_EQ(nullptr, bag->get_contains());
	Remove("2 кольцо в запас");
	EXPECT_EQ(6, target->get_weight());
	EXPECT_EQ(nullptr, GET_EQ(&player, EEquipPos::kFingerR));
	EXPECT_EQ(nullptr, GET_EQ(&player, EEquipPos::kFingerL));
}

TEST_F(BagActionsTest, WrongTypeOrMissingBagCannotConsumeLoosePotion) {
	auto *wrong = Pack("зелье");
	auto *loose = Make("зелье", EObjType::kPotion);
	loose->set_carried_by(&player);
	target->set_next_content(loose);
	Quaff("зелье из сундук");
	Quaff("зелье из запас");
	Quaff("зелье из нет");
	EXPECT_EQ(wrong, bag->get_contains());
	EXPECT_EQ(&player, loose->get_carried_by());
	EXPECT_EQ(nullptr, GET_EQ(&player, EEquipPos::kHold));
}

class BagBatchTest : public BagTransferTest {
 protected:
	void Get(std::string args) { do_get(&player, args.data(), 0, 0); }
	void Put(std::string args) { do_put(&player, args.data(), 0, 0); }

	void PrepareKnives() {
		player.set_level(kLvlImmortal);
		for (int i = 0; i < 3; ++i) {
			Pack()->set_wear_flags(to_underlying(EWearFlag::kTake));
		}
	}
};

TEST_F(BagBatchTest, RejectsZeroAndAllWithCountBeforeMovingAnything) {
	PrepareKnives();
	Get("2 все.нож сундук");
	Get("1 all сундук");
	EXPECT_EQ(bag->get_weight(), 8);
	Get("все.нож сундук");
	EXPECT_EQ(bag->get_weight(), 2);
	Put("0 все.нож сундук");
	Put("2 все.нож сундук");
	Put("1 all сундук");
	EXPECT_EQ(bag->get_contains(), nullptr);
}

TEST_F(BagBatchTest, ContainerOrdinalIsAppliedOnce) {
	PrepareKnives();
	auto *first = bag->get_contains();
	Get("2 2.нож сундук");
	EXPECT_EQ(bag->get_contains(), first);
	EXPECT_EQ(first->get_next_content(), nullptr);
	EXPECT_EQ(bag->get_weight(), 4);
}

TEST_F(BagBatchTest, InventoryOrdinalIsAppliedOnce) {
	PrepareKnives();
	Get("все.нож сундук");
	ASSERT_EQ(bag->get_contains(), nullptr);
	Put("2 2.нож сундук");
	EXPECT_EQ(bag->get_weight(), 6);
}

TEST_F(BagBatchTest, RoomSelectionSkipsDeniedItemWithoutTakingExtraItems) {
	player.set_level(kLvlImmortal);
	for (int i = 0; i < 4; ++i) {
		auto *knife = Make("нож");
		knife->set_wear_flags(to_underlying(EWearFlag::kTake));
		PlaceObjToRoom(knife, player.in_room);
	}
	auto &items = world[player.in_room]->contents;
	ASSERT_EQ(items.size(), 4u);
	auto *denied = items.front();
	auto *outside = items.back();
	denied->set_wear_flags(0);
	Get("3 нож в сундук");
	EXPECT_EQ(bag->get_weight(), 6);
	EXPECT_EQ(items.size(), 2u);
	EXPECT_EQ(denied->get_in_room(), player.in_room);
	EXPECT_EQ(outside->get_in_room(), player.in_room);
}
}  // namespace
