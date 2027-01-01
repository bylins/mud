#include <gtest/gtest.h>

#include "engine/core/obj_handler.h"
#include "engine/core/target_resolver.h"
#include "engine/db/db.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/world_objects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/network/msdp/msdp_reporters.h"
#include "engine/network/msdp/msdp_view_ids.h"
#include "engine/network/telnet.h"
#include "engine/ui/cmd/do_drop.h"
#include "engine/ui/cmd/do_equip.h"
#include "engine/ui/cmd/do_get.h"
#include "engine/ui/cmd/do_put.h"
#include "engine/ui/cmd/do_remove.h"
#include "engine/entities/zone.h"
#include "gameplay/ai/spec_procs.h"
#include "gameplay/ai/special_messages.h"
#include "gameplay/economics/auction.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/economics/shops_implementation.h"
#include "utils/parser_wrapper.h"
#include "gameplay/mechanics/auto_bag.h"
#include "gameplay/mechanics/inventory.h"
#include "utils/utils.h"

namespace {
using Scope = msdp::ViewIds::Scope;

class MSDP_ObjectTargets : public ::testing::Test {
 protected:
	DescriptorData desc;
	CharData::shared_ptr player = std::make_shared<CharData>();
	std::vector<ObjData::shared_ptr> objects;
	const size_t old_size = world.size();
	const RoomRnum old_top = top_of_world;
	ObjData *bag{};

	ObjData *Make(const char *name, EObjType type = EObjType::kWeapon) {
		constexpr ObjVnum vnum = 921056;
		auto rnum = obj_proto.get_rnum(vnum);
		if (rnum == kNothing) {
			rnum = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(vnum), vnum));
		}
		objects.push_back(world_objects.create_raw_from_prototype_by_rnum(rnum));
		auto *obj = objects.back().get();
		obj->set_aliases(name);
		obj->set_type(type);
		obj->set_weight(2);
		obj->set_wear_flags(to_underlying(EWearFlag::kTake));
		return obj;
	}

	void SetUp() override {
		if (world.empty()) {
			world.push_back(new RoomData());
		}
		auto *room = new RoomData();
		room->sector_type = ESector::kCity;
		room->light = 1;
		room->script = std::make_shared<Script>();
		world.push_back(room);
		top_of_world = static_cast<RoomRnum>(world.size() - 1);
		player->in_room = top_of_world;
		player->player_specials = std::make_shared<player_special_data>();
		player->SetNpcAttribute(false);
		player->set_hit(100);
		player->SetPosition(EPosition::kStand);
		player->set_level(kLvlImmortal);
		player->set_str(25);
		player->desc = &desc;
		desc.state = EConState::kPlaying;
		desc.keytable = kCodePageUTF8;
		desc.character = player;
		desc.output = desc.small_outbuf;
		desc.bufspace = kSmallBufsize - 1;
		desc.bufptr = 0;
		*desc.output = '\0';
		desc.msdp_view_ids.observe(player.get(), player->in_room);
		bag = Make("сундук", EObjType::kContainer);
		bag->set_val(0, 100);
		bag->set_val(1, 0);
		PlaceObjToInventory(bag, player.get());
	}

	void TearDown() override {
		player->desc = nullptr;
		for (int slot = 0; slot < EEquipPos::kNumEquipPos; ++slot) {
			GET_EQ(player.get(), slot) = nullptr;
		}
		player->carrying = nullptr;
		player->in_room = kNowhere;
		for (auto &obj : objects) {
			if (obj->get_in_room() != kNowhere) {
				RemoveObjFromRoom(obj.get(), false);
			}
			obj->set_carried_by(nullptr);
			obj->set_worn_by(nullptr);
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

	std::string Target(ObjData *obj, Scope scope) {
		return "@" + desc.msdp_view_ids.object(obj, scope);
	}
};

class MSDP_Sales : public MSDP_ObjectTargets {
protected:
	IndexData index{921057};
	IndexData *saved_index = nullptr;
	CharData merchant;
	CharData seller;
	int lot = -1;

	void SetUp() override {
		MSDP_ObjectTargets::SetUp();
		saved_index = mob_index;
		mob_index = &index;
		merchant.SetNpcAttribute(true);
		merchant.SetFlag(EMobFlag::kNpc);
		merchant.player_specials = player_special_data::s_for_mobiles;
		merchant.set_rnum(0);
		merchant.set_name("Торговец");
		merchant.in_room = player->in_room;
		seller.player_specials = std::make_shared<player_special_data>();
		seller.set_uid(921058);
		seller.in_room = player->in_room;
		player->set_uid(921059);
		world[player->in_room]->zone_rn = static_cast<ZoneRnum>(zone_table.size());
		zone_table.emplace_back();
		zone_table.back().vnum = 40;
		desc.msdp_support(true);
		desc.msdp_add_report_variable("PAYMENT_EVENT");
		if (currencies::FindByTextIdNoCase(currencies::kGold).GetId() < 0) {
			currencies::CurrenciesLoader().Load(parser_wrapper::DataNode("cfg/economics/currencies.xml"));
		}
	}

	void TearDown() override {
		if (lot >= 0) {
			clear_auction(lot);
		}
		seller.carrying = nullptr;
		seller.in_room = merchant.in_room = kNowhere;
		merchant.set_rnum(kNobody);
		mob_index = saved_index;
		zone_table.pop_back();
		MSDP_ObjectTargets::TearDown();
	}

	ObjData *ListItem() {
		auto *entry = free_auction(&lot);
		if (!entry) {
			return nullptr;
		}
		auto *item = Make("секира");
		item->set_PName(grammar::ECase::kAcc, "секиру");
		PlaceObjToInventory(item, &seller);
		entry->item = item;
		entry->item_id = item->get_uid();
		entry->seller = &seller;
		entry->seller_unique = seller.get_uid();
		entry->buyer = entry->prefect = player.get();
		entry->buyer_unique = entry->prefect_unique = player->get_uid();
		entry->cost = 1000;
		entry->tact = 0;
		currencies::SetHand(*player, currencies::kGold, 1200, false);
		return item;
	}
};

TEST_F(MSDP_Sales, ShopReportsOnlyItemsActuallyPurchased) {
	specials::ShopMessagesLoader().Reload(parser_wrapper::DataNode(std::string(BYLINS_SOURCE_ROOT) + "/lib.template/cfg/messages/ru/shop_msg.xml"));
	ShopExt::shop_node shop;
	shop.currency = currencies::kGold;
	shop.add_item(bag->get_vnum(), 30);
	currencies::SetHand(*player, currencies::kGold, 35, false);
	auto proto = obj_proto[obj_proto.get_rnum(bag->get_vnum())];
	const int limit = proto->get_max_in_world();
	const int spent = ShopExt::spent_since_boot;
	proto->set_max_in_world(0);
	desc.msdp_add_report_variable("GAME_EVENT");
	char first[] = "1";
	shop.process_buy(player.get(), &merchant, first);
	EXPECT_EQ(desc.pending_output.find("PAYMENT_EVENT"), std::string::npos);
	EXPECT_NE(desc.pending_output.find("CATEGORY\2TELL"), std::string::npos);
	EXPECT_NE(desc.pending_output.find("Это будет стоить 0 "), std::string::npos);
	EXPECT_EQ(currencies::GetHand(*player, currencies::kGold), 35);
	desc.pending_output.clear();
	proto->set_max_in_world(-1);
	char two[] = "2 1";
	shop.process_buy(player.get(), &merchant, two);
	proto->set_max_in_world(limit);
	ShopExt::spent_since_boot = spent;
	EXPECT_EQ(currencies::GetHand(*player, currencies::kGold), 5);
	EXPECT_NE(desc.pending_output.find("CATEGORY\2PAYMENT"), std::string::npos);
	EXPECT_NE(desc.pending_output.find("Это будет стоить 30 "), std::string::npos) << desc.pending_output;
	EXPECT_NE(desc.pending_output.find("PAYMENT_EVENT"), std::string::npos);
	EXPECT_EQ(player->GetCarryingQuantity(), 2);
	while (player->carrying && player->carrying != bag) {
		ExtractObjFromWorld(player->carrying);
	}
}

TEST_F(MSDP_Sales, AuctionReceiptWaitsForTheHandover) {
	auto *item = ListItem();
	ASSERT_NE(item, nullptr);
	sell_auction(lot);
	EXPECT_TRUE(desc.pending_output.empty());
	EXPECT_EQ(item->get_carried_by(), &seller);
	world[player->in_room]->set_flag(ERoomFlag::kPeaceful);
	sell_auction(lot);
	EXPECT_EQ(item->get_carried_by(), player.get());
	EXPECT_EQ(currencies::GetTotal(*player, currencies::kGold), 200);
	EXPECT_EQ(currencies::GetTotal(seller, currencies::kGold), 1000);
	EXPECT_NE(desc.pending_output.find("CATEGORY\2PAYMENT\1TEXT\2Вы купили секиру"), std::string::npos);
	EXPECT_EQ(std::string(desc.output).find("купили"), std::string::npos);
	EXPECT_EQ(desc.msdp_event_id, 1u);
}

TEST_F(MSDP_Sales, CourierChargesDeliveryAndReportsOnePurchase) {
	auto *item = ListItem();
	ASSERT_NE(item, nullptr);
	auto *post = new RoomData();
	post->zone_rn = world[player->in_room]->zone_rn;
	post->light = 1;
	world.push_back(post);
	top_of_world = static_cast<RoomRnum>(world.size() - 1);
	seller.in_room = top_of_world;
	CharData courier;
	courier.SetNpcAttribute(true);
	courier.SetFlag(EMobFlag::kNpc);
	courier.player_specials = player_special_data::s_for_mobiles;
	courier.set_rnum(0);
	courier.in_room = top_of_world;
	post->people.push_back(&courier);
	world[player->in_room]->people.push_back(&merchant);
	specials::RegisterMob(index.vnum, specials::ESpecial::kMail);
	trans_auction(lot);
	specials::UnregisterMob(index.vnum, specials::ESpecial::kMail);
	world[player->in_room]->people.remove(&merchant);
	post->people.remove(&courier);
	courier.in_room = kNowhere;
	courier.set_rnum(kNobody);
	EXPECT_EQ(item->get_carried_by(), player.get());
	EXPECT_EQ(currencies::GetTotal(*player, currencies::kGold), 100);
	EXPECT_EQ(currencies::GetTotal(seller, currencies::kGold), 1000);
	EXPECT_NE(desc.pending_output.find("CATEGORY\2PAYMENT\1TEXT\2Вы купили секиру"), std::string::npos);
	EXPECT_EQ(desc.msdp_event_id, 1u);
}

TEST_F(MSDP_ObjectTargets, GetPutAndDropSelectOnlyTheIssuedItemAndBag) {
	auto *other = Make("сундук", EObjType::kContainer);
	other->set_val(1, 0);
	PlaceObjToInventory(other, player.get());
	const auto dest = Target(bag, Scope::kInventory);
	ASSERT_EQ(auto_bag::FindOpenBag(player.get(), dest), bag);
	auto *first = Make("нож");
	auto *second = Make("нож");
	PlaceObjToRoom(first, player->in_room);
	PlaceObjToRoom(second, player->in_room);
	auto args = Target(second, Scope::kRoom);
	do_get(player.get(), args.data(), 0, 0);
	ASSERT_EQ(second->get_carried_by(), player.get());
	EXPECT_EQ(first->get_in_room(), player->in_room);
	args = Target(second, Scope::kInventory) + " " + dest;
	do_put(player.get(), args.data(), 0, 0);
	ASSERT_EQ(second->get_in_obj(), bag);
	EXPECT_EQ(other->get_contains(), nullptr);
	auto *third = Make("нож");
	PlaceObjIntoObj(third, bag);
	args = Target(second, Scope::kInspection) + " из " + dest;
	DoDrop(player.get(), args.data(), 0, 0);
	EXPECT_EQ(second->get_in_room(), player->in_room);
	EXPECT_EQ(third->get_in_obj(), bag);
}

TEST_F(MSDP_ObjectTargets, LegacyInputPreservesHashAliasesOrdinalsAndAbbreviations) {
	bag->set_aliases("сундук 456");
	auto *one = Make("нож 123");
	auto *two = Make("нож 123");
	PlaceObjIntoObj(one, bag);
	PlaceObjIntoObj(two, bag);
	auto *first = bag->get_contains();
	auto *second = first->get_next_content();
	ASSERT_NE(second, nullptr);
	EXPECT_EQ(auto_bag::FindOpenBag(player.get(), "#456"), bag);
	EXPECT_EQ(get_obj_in_list_vis(player.get(), "#123", first), first);
	EXPECT_EQ(get_obj_in_list_vis(player.get(), "2.#123", first), second);
	EXPECT_EQ(get_obj_in_list_vis(player.get(), "@123", first), first);
	EXPECT_EQ(get_obj_in_list_vis(player.get(), "2.@123", first), second);
	EXPECT_EQ(get_obj_in_list_vis(player.get(), "2.но", first), second);
	std::string args = "2.#123 #456";
	do_get(player.get(), args.data(), 0, 0);
	ASSERT_EQ(second->get_carried_by(), player.get());
	EXPECT_EQ(first->get_in_obj(), bag);
	args = "#123 сун";
	do_put(player.get(), args.data(), 0, 0);
	ASSERT_EQ(second->get_in_obj(), bag);
	args = "все.#123 сун";
	do_get(player.get(), args.data(), 0, 0);
	EXPECT_EQ(first->get_carried_by(), player.get());
	EXPECT_EQ(second->get_carried_by(), player.get());
}

TEST_F(MSDP_ObjectTargets, FirstIssuedIdReservesAtButNeverHashes) {
	desc.msdp_support(true);
	desc.msdp_add_report_variable("CONTAINER_VIEW");
	desc.msdp_view_ids.observe(player.get(), player->in_room);
	auto *by_name = Make("123");
	PlaceObjIntoObj(by_name, bag);
	ASSERT_EQ(get_obj_in_list_vis(player.get(), "@123", bag->get_contains()), by_name);
	ASSERT_EQ(get_obj_in_list_vis(player.get(), "#123", bag->get_contains()), by_name);
	auto *by_token = Make("кортик");
	PlaceObjIntoObj(by_token, bag);
	const auto id = Target(by_token, Scope::kInspection);
	by_name->set_aliases("123 " + id.substr(1));
	ASSERT_EQ(get_obj_in_list_vis(player.get(), id, bag->get_contains()), by_token);
	EXPECT_EQ(get_obj_in_list_vis(player.get(), "#" + id.substr(1), bag->get_contains()), by_name);
	std::string args = "#123 сун";
	do_get(player.get(), args.data(), 0, 0);
	EXPECT_EQ(by_name->get_carried_by(), player.get());
	EXPECT_EQ(by_token->get_in_obj(), bag);
}

TEST_F(MSDP_ObjectTargets, ScriptWithoutDescriptorUsesOriginalCountedSelection) {
	player->desc = nullptr;
	auto *first = Make("нож 123");
	auto *second = Make("нож 123");
	PlaceObjIntoObj(first, bag);
	PlaceObjIntoObj(second, bag);
	ItemSelection selection;
	std::string tail;
	ASSERT_TRUE(selection.Parse(player.get(), "2 #123 сун", tail));
	EXPECT_EQ(tail, "сун");
	EXPECT_EQ(selection.Collect(player.get(), bag->get_contains()).size(), 2u);
}

TEST_F(MSDP_ObjectTargets, ClosedContainerAndRetiredTokensDoNotFallBackToAnAlias) {
	auto *item = Make("нож");
	PlaceObjIntoObj(item, bag);
	const auto id = Target(item, Scope::kInspection);
	const auto source = Target(bag, Scope::kInventory);
	auto *decoy = Make(id.c_str());
	PlaceObjIntoObj(decoy, bag);
	bag->set_val(1, EContainerFlag::kShutted);
	EXPECT_FALSE(msdp::MatchesViewTarget(player.get(), item, id));
	bag->set_val(1, 0);
	EXPECT_TRUE(msdp::MatchesViewTarget(player.get(), item, id));
	desc.msdp_view_ids.begin(Scope::kInspection);
	desc.msdp_view_ids.finish(Scope::kInspection);
	EXPECT_EQ(get_obj_in_list_vis(player.get(), id, bag->get_contains()), nullptr);
	auto args = id + " " + source;
	do_get(player.get(), args.data(), 0, 0);
	EXPECT_EQ(item->get_in_obj(), bag);
	EXPECT_EQ(decoy->get_in_obj(), bag);
}

TEST_F(MSDP_ObjectTargets, RejectMixedSelectorsAndPreserveOrdinals) {
	auto *item = Make("нож");
	PlaceObjIntoObj(item, bag);
	PlaceObjIntoObj(Make("нож"), bag);
	const auto id = Target(item, Scope::kInspection);
	const auto source = Target(bag, Scope::kInventory);
	for (const auto &invalid : {"все." + id, "2 " + id, "1." + id, "2." + id, id + ".нож"}) {
		auto args = invalid + " " + source;
		do_get(player.get(), args.data(), 0, 0);
		ASSERT_EQ(item->get_in_obj(), bag) << args;
	}
	auto *expected = bag->get_contains()->get_next_content();
	auto args = "2.нож " + source;
	do_get(player.get(), args.data(), 0, 0);
	EXPECT_EQ(expected->get_carried_by(), player.get());
}

TEST_F(MSDP_ObjectTargets, WieldFromWornBagAndRemoveBackIntoIt) {
	bag->set_wear_flag(EWearFlag::kWaist);
	auto args = Target(bag, Scope::kInventory);
	do_wear(player.get(), args.data(), 0, 0);
	ASSERT_EQ(GET_EQ(player.get(), EEquipPos::kWaist), bag);
	auto *knife = Make("нож");
	knife->set_wear_flag(EWearFlag::kWield);
	PlaceObjIntoObj(knife, bag);
	auto *other = Make("нож");
	other->set_wear_flag(EWearFlag::kWield);
	PlaceObjIntoObj(other, bag);
	const auto source = Target(bag, Scope::kInventory);
	args = Target(knife, Scope::kInspection) + " из " + source;
	do_wield(player.get(), args.data(), 0, 0);
	ASSERT_EQ(GET_EQ(player.get(), EEquipPos::kWield), knife);
	EXPECT_EQ(other->get_in_obj(), bag);
	args = Target(knife, Scope::kInventory) + " в " + source;
	do_remove(player.get(), args.data(), 0, 0);
	EXPECT_EQ(GET_EQ(player.get(), EEquipPos::kWield), nullptr);
	EXPECT_EQ(knife->get_in_obj(), bag);
}

TEST_F(MSDP_ObjectTargets, TakeFromHandHeldBag) {
	bag->set_wear_flag(EWearFlag::kHold);
	auto args = Target(bag, Scope::kInventory);
	do_grab(player.get(), args.data(), 0, 0);
	ASSERT_EQ(GET_EQ(player.get(), EEquipPos::kHold), bag);
	auto *item = Make("нож");
	PlaceObjIntoObj(item, bag);
	args = Target(item, Scope::kInspection) + " " + Target(bag, Scope::kInventory);
	do_get(player.get(), args.data(), 0, 0);
	EXPECT_EQ(item->get_carried_by(), player.get());
	EXPECT_EQ(bag->get_contains(), nullptr);
	EXPECT_EQ(GET_EQ(player.get(), EEquipPos::kHold), bag);
}

TEST_F(MSDP_ObjectTargets, TransferKeepsBothIdsInEitherRefreshOrder) {
	auto *first = Make("knife");
	auto *second = Make("knife");
	ASSERT_TRUE(PlaceObjToRoom(first, player->in_room));
	ASSERT_TRUE(PlaceObjToRoom(second, player->in_room));
	const auto a = Target(first, Scope::kRoom);
	const auto b = Target(second, Scope::kRoom);
	ASSERT_NE(a, b);
	auto &ids = desc.msdp_view_ids;
	RemoveObjFromRoom(second, false);
	PlaceObjToInventory(second, player.get());
	ids.begin(Scope::kRoom);
	EXPECT_EQ(Target(first, Scope::kRoom), a);
	ids.finish(Scope::kRoom);
	EXPECT_FALSE(msdp::MatchesViewTarget(player.get(), second, b));
	EXPECT_EQ(Target(second, Scope::kInventory), b);
	RemoveObjFromRoom(first, false);
	PlaceObjToInventory(first, player.get());
	EXPECT_EQ(Target(first, Scope::kInventory), a);
	ids.begin(Scope::kRoom);
	ids.finish(Scope::kRoom);
	EXPECT_TRUE(msdp::MatchesViewTarget(player.get(), first, a));
	RemoveObjFromChar(second, false);
	PlaceObjIntoObj(second, bag);
	ids.begin(Scope::kInventory);
	EXPECT_EQ(Target(first, Scope::kInventory), a);
	ids.finish(Scope::kInventory);
	EXPECT_EQ(Target(second, Scope::kBags), b);
	RemoveObjFromObj(second, false);
	PlaceObjToInventory(second, player.get());
	EXPECT_EQ(Target(second, Scope::kInventory), b);
	ids.begin(Scope::kBags);
	ids.finish(Scope::kBags);
	EXPECT_TRUE(msdp::MatchesViewTarget(player.get(), second, b));
	EXPECT_FALSE(msdp::MatchesViewTarget(player.get(), first, b));
}

TEST_F(MSDP_ObjectTargets, LostItemDoesNotAuthorizeReplacement) {
	auto *original = Make("knife");
	PlaceObjToInventory(original, player.get());
	const auto old = Target(original, Scope::kInventory);
	RemoveObjFromChar(original, false);
	auto *other = Make("knife");
	PlaceObjToInventory(other, player.get());
	desc.msdp_view_ids.begin(Scope::kInventory);
	EXPECT_NE(Target(other, Scope::kInventory), old);
	desc.msdp_view_ids.finish(Scope::kInventory);
	EXPECT_FALSE(msdp::MatchesViewTarget(player.get(), original, old));
	EXPECT_FALSE(msdp::MatchesViewTarget(player.get(), other, old));
}

TEST_F(MSDP_ObjectTargets, NestedBagsCloseReopenAndUnsubscribe) {
	auto *inner = Make("pouch", EObjType::kContainer);
	inner->set_val(1, 0);
	inner->set_short_description("pouch");
	PlaceObjIntoObj(inner, bag);
	auto *item = Make("knife");
	item->set_short_description("knife");
	PlaceObjIntoObj(item, inner);
	desc.msdp_support(true);
	desc.msdp_add_report_variable("CONTAINER_VIEW");
	auto &ids = desc.msdp_view_ids;
	EXPECT_TRUE(ids.bags.empty());
	desc.msdp_add_report_variable("INVENTORY_VIEW");
	ASSERT_EQ(ids.bags.size(), 2u);
	const auto outer_id = Target(bag, Scope::kInventory).substr(1);
	const auto inner_id = Target(inner, Scope::kBags).substr(1);
	const auto key = Target(item, Scope::kBags);
	EXPECT_EQ(ids.bags.at(outer_id).find("knife"), std::string::npos);
	EXPECT_NE(ids.bags.at(inner_id).find("knife"), std::string::npos);
	EXPECT_NE(ids.bags.at(inner_id).find("PARENT_ID\2" + outer_id), std::string::npos);
	for (const auto flag : {EContainerFlag::kShutted, EContainerFlag::kLockedUp}) {
		bag->set_val(1, flag);
		desc.msdp_update_items();
		ASSERT_EQ(ids.bags.size(), 1u);
		EXPECT_EQ(ids.bags.at(outer_id).find("pouch"), std::string::npos);
		EXPECT_FALSE(msdp::MatchesViewTarget(player.get(), item, key));
		bag->set_val(1, 0);
		desc.msdp_update_items();
		ASSERT_EQ(ids.bags.size(), 2u);
		EXPECT_TRUE(msdp::MatchesViewTarget(player.get(), item, key));
	}
	desc.msdp_remove_report_variable("CONTAINER_VIEW");
	EXPECT_TRUE(ids.bags.empty());
	EXPECT_FALSE(msdp::MatchesViewTarget(player.get(), item, key));
	EXPECT_FALSE(ids.inventory.empty());
	desc.msdp_remove_report_variable("INVENTORY_VIEW");
	EXPECT_TRUE(ids.inventory.empty());
}

TEST_F(MSDP_ObjectTargets, InventoryOnlyExposesVisibleAliasesAndPerItemWeights) {
	for (int weight : {3, 3, 3, 5}) {
		auto *blade = Make("blade private");
		blade->set_short_description("steel blade");
		blade->set_weight(weight);
		PlaceObjToInventory(blade, player.get());
	}
	desc.msdp_support(true);
	desc.msdp_add_report_variable("INVENTORY_VIEW");
	const auto &wire = desc.msdp_view_ids.inventory;
	EXPECT_NE(wire.find("COUNT\2" "3\1"), std::string::npos);
	EXPECT_NE(wire.find("WEIGHT\2" "3\1"), std::string::npos);
	EXPECT_EQ(wire.find("WEIGHT\2" "9\1"), std::string::npos);
	EXPECT_NE(wire.find("WEIGHT\2" "5\1"), std::string::npos);
	EXPECT_NE(wire.find("WEIGHT_UNIT\2GAME_UNIT"), std::string::npos);
	EXPECT_NE(wire.find("ALIASES\2\5\2blade\6"), std::string::npos);
	EXPECT_EQ(wire.find("private"), std::string::npos);
	objects.back()->set_weight(3);
	desc.msdp_update_items();
	EXPECT_NE(wire.find("COUNT\2" "4\1"), std::string::npos);
	EXPECT_EQ(wire.find("WEIGHT\2" "5\1"), std::string::npos);
}

TEST_F(MSDP_ObjectTargets, InventoryViewReportsUsableIdsAndSlotButNoBagContents) {
	bag->set_short_description("bag");
	auto *hidden = Make("inside");
	hidden->set_short_description("inside");
	PlaceObjIntoObj(hidden, bag);
	auto *blade = Make("blade");
	blade->set_short_description("blade");
	blade->set_wear_flag(EWearFlag::kWield);
	PlaceObjToInventory(blade, player.get());
	std::string arg = "blade";
	do_wield(player.get(), arg.data(), 0, 0);
	ASSERT_EQ(GET_EQ(player.get(), EEquipPos::kWield), blade);

	msdp::Variable::shared_ptr view;
	msdp::InventoryViewReporter(&desc).get(view);
	ASSERT_TRUE(view);
	ASSERT_EQ(view->name(), "INVENTORY_VIEW");
	std::string wire(view->required_size(), '\0');
	ASSERT_EQ(view->serialize(wire.data(), wire.size()), wire.size());
	const auto field = [](const std::string &name) {
		return msdp::MSDP_VAR + name + msdp::MSDP_VAL;
	};
	const auto items = wire.find(field("ITEMS") + msdp::MSDP_ARRAY_OPEN);
	const auto equipment = wire.find(field("EQUIPMENT") + msdp::MSDP_ARRAY_OPEN);
	ASSERT_NE(items, std::string::npos);
	ASSERT_NE(equipment, std::string::npos);
	ASSERT_LT(items, equipment);
	EXPECT_EQ(wire.find("inside"), std::string::npos);
	const auto carried = wire.substr(items, equipment - items);
	const auto worn = wire.substr(equipment);
	for (int slot = 0; slot < EEquipPos::kNumEquipPos; ++slot) {
		const auto end = slot == EEquipPos::kWield ? msdp::MSDP_VAR : msdp::MSDP_TABLE_CLOSE;
		const auto marker = field("SLOT") + std::to_string(slot) + end;
		const auto pos = worn.find(marker);
		ASSERT_NE(pos, std::string::npos) << slot;
		EXPECT_EQ(worn.find(marker, pos + 1), std::string::npos);
	}
	EXPECT_NE(carried.find(field("NAME") + "bag"), std::string::npos);
	EXPECT_NE(worn.find(field("NAME") + "blade"), std::string::npos);
	EXPECT_NE(worn.find(field("SLOT") + std::to_string(EEquipPos::kWield) + msdp::MSDP_VAR), std::string::npos);
	for (const auto &[section, obj] : {std::pair{&carried, bag}, std::pair{&worn, blade}}) {
		const auto pos = section->find(field("ID"));
		ASSERT_NE(pos, std::string::npos);
		const auto start = pos + field("ID").size();
		const auto end = section->find_first_not_of("0123456789", start);
		ASSERT_GT(end, start);
		const auto selector = "@" + section->substr(start, end - start);
		EXPECT_TRUE(msdp::MatchesViewTarget(player.get(), obj, selector));
		EXPECT_FALSE(msdp::MatchesViewTarget(player.get(), hidden, selector));
	}
}
}  // namespace
