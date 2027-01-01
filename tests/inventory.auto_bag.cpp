#include <gtest/gtest.h>

#include "engine/entities/char_data.h"
#include "gameplay/mechanics/auto_bag.h"
#include "gameplay/mechanics/inventory.h"

namespace {
using State = player_special_data::EBagState;
using Pickup = auto_bag::Pickup;

class AutoBagTest : public ::testing::Test {
 protected:
	CharData player;
	CObjectPrototype prototype{911050};
	ObjData bag{prototype}, item{prototype}, spare{prototype};

	void Mark(ObjData &obj, const std::string &text) {
		auto label = std::make_shared<custom_label>();
		label->author = player.get_uid();
		label->text_label = text;
		obj.set_custom_label(label);
	}

	void SetUp() override {
		player.player_specials = std::make_shared<player_special_data>();
		player.set_uid(911051);
		for (auto *obj : {&bag, &spare}) {
			obj->set_rnum(911050);
			obj->set_type(EObjType::kContainer);
			obj->SetValue(ObjVal::EValueKey::kCarryWeight, 10);
			obj->set_weight(2);
			obj->set_aliases("сумка");
			obj->set_carried_by(&player);
		}
		player.carrying = &bag;
		item.set_rnum(911052);
		item.set_type(EObjType::kWeapon);
		item.set_weight(8);
		Mark(bag, "Моя сумка");
		auto_bag::SetMode(&player, "моя.сумка");
	}

	void TearDown() override {
		player.carrying = nullptr;
		bag.set_next_content(nullptr);
		bag.set_carried_by(nullptr);
		spare.set_carried_by(nullptr);
	}

	Pickup Attempt(const char *target = nullptr) {
		return auto_bag::TryPickup(&player, &item, nullptr, target);
	}
};

TEST_F(AutoBagTest, ReplaceByExactPersonalLabel) {
	ASSERT_EQ(State::kReady, player.player_specials->auto_bag_state);
	bag.remove_custom_label();
	EXPECT_EQ(Pickup::kInventory, Attempt());
	EXPECT_EQ(State::kMissing, player.player_specials->auto_bag_state);
	Mark(spare, "моя сумка");
	player.carrying = &spare;
	auto_bag::Refresh(&player);
	EXPECT_EQ(&spare, auto_bag::FindOpenBag(&player, "моя.сумка"));
	EXPECT_EQ(State::kReady, player.player_specials->auto_bag_state);
	EXPECT_EQ("моя.сумка", player.player_specials->auto_bag_label);
}

TEST_F(AutoBagTest, SavedNameFindsUnmarkedReplacement) {
	bag.remove_custom_label();
	bag.set_aliases("кожаный дорожный сундук");
	auto_bag::SetMode(&player, "Дорожный сундук");
	EXPECT_EQ("дорожный.сундук", player.player_specials->auto_bag_label);
	ASSERT_EQ(State::kReady, player.player_specials->auto_bag_state);
	EXPECT_EQ(&bag, auto_bag::FindOpenBag(&player, "дорожный.сундук"));
	EXPECT_EQ(&bag, auto_bag::FindOpenBag(&player, "сундук"));

	player.carrying = &spare;
	auto_bag::Refresh(&player);
	EXPECT_EQ(State::kMissing, player.player_specials->auto_bag_state);
	spare.set_aliases("дорожный сундук");
	auto_bag::Refresh(&player);
	EXPECT_EQ(State::kReady, player.player_specials->auto_bag_state);
	EXPECT_EQ(&spare, auto_bag::FindOpenBag(&player, "дорожный.сундук"));
}

TEST_F(AutoBagTest, DuplicateNamesRequireMoreSpecificNameOrLabel) {
	bag.set_aliases("синяя сумка");
	spare.set_aliases("красная сумка");
	bag.set_next_content(&spare);
	auto_bag::SetMode(&player, "сумка");
	EXPECT_EQ(State::kAmbiguous, player.player_specials->auto_bag_state);
	EXPECT_EQ(Pickup::kInventory, Attempt());
	EXPECT_EQ(Pickup::kDenied, Attempt("сумка"));
	EXPECT_EQ(nullptr, auto_bag::FindOpenBag(&player, "сумка"));
	EXPECT_EQ(&bag, auto_bag::FindOpenBag(&player, "синяя.сумка"));
	EXPECT_EQ(&spare, auto_bag::FindOpenBag(&player, "красная.сумка"));
	EXPECT_EQ(&bag, auto_bag::FindOpenBag(&player, "моя.сумка"));
}

TEST_F(AutoBagTest, ExactPersonalLabelWinsEvenWhenSeenLastOrClosed) {
	bag.set_aliases("моя сумка");
	bag.remove_custom_label();
	bag.set_next_content(&spare);
	Mark(spare, "Моя сумка");
	EXPECT_EQ(&spare, auto_bag::FindOpenBag(&player, "моя.сумка"));
	spare.SetValue(ObjVal::EValueKey::kContainerFlags, EContainerFlag::kShutted);
	EXPECT_EQ(Pickup::kInventory, Attempt());
	EXPECT_EQ(State::kClosed, player.player_specials->auto_bag_state);
	EXPECT_EQ(nullptr, auto_bag::FindOpenBag(&player, "моя.сумка"));
	spare.remove_custom_label();
	auto_bag::Refresh(&player);
	EXPECT_EQ(State::kReady, player.player_specials->auto_bag_state);
	EXPECT_EQ(&bag, auto_bag::FindOpenBag(&player, "моя.сумка"));
}

TEST_F(AutoBagTest, DuplicateLabelsDoNotFallBackToUniqueName) {
	bag.set_aliases("моя сумка");
	Mark(spare, "Моя сумка");
	bag.set_next_content(&spare);
	EXPECT_EQ(Pickup::kInventory, Attempt());
	EXPECT_EQ(State::kAmbiguous, player.player_specials->auto_bag_state);
	EXPECT_EQ(nullptr, auto_bag::FindOpenBag(&player, "моя.сумка"));
}

TEST_F(AutoBagTest, AmbiguousOrClosedNeverSelectsAnotherBag) {
	Mark(spare, "моя сумка");
	bag.set_next_content(&spare);
	EXPECT_EQ(Pickup::kInventory, Attempt());
	EXPECT_EQ(State::kAmbiguous, player.player_specials->auto_bag_state);
	EXPECT_EQ(nullptr, auto_bag::FindOpenBag(&player, "моя.сумка"));
	bag.set_next_content(nullptr);
	bag.SetValue(ObjVal::EValueKey::kContainerFlags, EContainerFlag::kShutted);
	EXPECT_EQ(Pickup::kInventory, Attempt());
	EXPECT_EQ(State::kClosed, player.player_specials->auto_bag_state);
	EXPECT_EQ(Pickup::kDenied, Attempt("моя.сумка"));
}

TEST_F(AutoBagTest, FullBagFallsBackOnlyInAutomaticMode) {
	EXPECT_EQ(BagFit::kFits, CheckBagFit(&item, &bag));
	item.set_weight(9);
	EXPECT_EQ(BagFit::kFull, CheckBagFit(&item, &bag));
	EXPECT_EQ(Pickup::kInventory, Attempt());
	EXPECT_EQ(State::kFull, player.player_specials->auto_bag_state);
	EXPECT_EQ(Pickup::kDenied, Attempt("моя.сумка"));
	EXPECT_EQ(nullptr, bag.get_contains());
	EXPECT_EQ(&bag, player.carrying);
}

TEST_F(AutoBagTest, MoneyAndRestrictedItemsStayOnNormalPath) {
	item.set_type(EObjType::kMoney);
	EXPECT_EQ(Pickup::kInventory, Attempt());
	item.set_type(EObjType::kKey);
	EXPECT_EQ(Pickup::kInventory, Attempt());
	EXPECT_EQ(Pickup::kDenied, Attempt("моя.сумка"));
	item.set_type(EObjType::kWeapon);
	item.set_extra_flag(EObjFlag::kNodrop);
	EXPECT_EQ(BagFit::kForbidden, CheckBagFit(&item, &bag));
	EXPECT_EQ(Pickup::kInventory, Attempt());
}

TEST_F(AutoBagTest, ExplicitInventoryAndOffMode) {
	EXPECT_EQ(Pickup::kInventory, Attempt(""));
	auto_bag::SetMode(&player, "нет");
	EXPECT_TRUE(player.player_specials->auto_bag_label.empty());
	EXPECT_EQ(Pickup::kInventory, Attempt());
	EXPECT_EQ(&bag, auto_bag::FindOpenBag(&player, "моя.сумка"));
}
}  // namespace
