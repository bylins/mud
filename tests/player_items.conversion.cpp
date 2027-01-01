// issue #4489: the one-time conversion of player item files to named values.

#include "engine/db/player_items_conversion.h"

#include "engine/db/db.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/obj_save.h"
#include "engine/db/world_objects.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/zone.h"
#include "utils/utils.h"
#include "utils/utils_parse.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace player_items_conversion_test {

using EKey = ObjVal::EValueKey;

class PlayerItemsConversion : public ::testing::Test {
 protected:
	static constexpr ObjVnum kVnum = 100712;
	static constexpr ObjVnum kOtherVnum = 100713;
	// Like the stand-in #100: a food item that old records turned into other types.
	static constexpr ObjVnum kStandInVnum = 100714;

	void SetUp() override {
		text_id::Init();
		saved_zones_ = zone_table.size();
		if (zone_table.empty()) {
			zone_table.emplace_back();
		}
		weapon_ = Proto(kVnum);
		other_ = Proto(kOtherVnum);
		obj_proto[weapon_]->set_type(EObjType::kWeapon);
		obj_proto[weapon_]->SetPotionValues(ObjVal());
		obj_proto[weapon_]->SetValue(EKey::kDiceCount, 2);
		obj_proto[weapon_]->SetValue(EKey::kDiceSides, 4);
		obj_proto[other_]->set_type(EObjType::kOther);
		obj_proto[other_]->SetPotionValues(ObjVal());
		stand_in_ = Proto(kStandInVnum);
		obj_proto[stand_in_]->set_type(EObjType::kFood);
		obj_proto[stand_in_]->SetPotionValues(ObjVal());
		obj_proto[stand_in_]->SetValue(EKey::kFoodFullness, 8);
	}

	void TearDown() override {
		for (const auto &obj : loaded_) {
			world_objects.remove(obj);
		}
		zone_table.resize(saved_zones_);
	}

	static ObjRnum Proto(ObjVnum vnum) {
		const auto rnum = GetObjRnum(vnum);
		if (rnum >= 0) {
			return rnum;
		}
		return static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(vnum), vnum));
	}

	ObjData::shared_ptr Read(std::string text) {
		text += "$\n";
		char *data = text.data();
		int error = 0;
		auto obj = read_one_object_new(&data, &error);
		EXPECT_EQ(0, error);
		if (obj) {
			loaded_.push_back(obj);
		}
		return obj;
	}

	ObjRnum weapon_{-1};
	ObjRnum other_{-1};
	ObjRnum stand_in_{-1};
	size_t saved_zones_{0};
	std::vector<ObjData::shared_ptr> loaded_;
};

// The item records of a file -- the comment line before them, the end marks after them -- in the
// form of a depot file.
std::string File(const std::string &records) {
	return "* Items file\n" + records + "\n$\n$\n";
}

TEST_F(PlayerItemsConversion, OldSlotsBecomeKeys) {
	const auto text = File("#100712\nLctn: -1~\nVal1: 3~\nVal2: 6~\n");
	player_items::RecordsConversion result;
	const auto converted = player_items::ConvertItemRecords(text, result);
	EXPECT_EQ(1, result.rewritten);
	EXPECT_EQ(0, result.kept);
	EXPECT_NE(std::string::npos, converted.find("Keys:\nDICE_COUNT 3\nDICE_SIDES 6\n~")) << converted;
	// The copy for the engine before #4489.
	EXPECT_NE(std::string::npos, converted.find("Val1: 3~\nVal2: 6~")) << converted;
	EXPECT_NE(std::string::npos, converted.find("Lctn: -1~")) << "inside a container: -1 is not \"nowhere\"";
	EXPECT_EQ(0u, converted.find("* Items file\n#100712\n"));
	EXPECT_TRUE(converted.ends_with("\n$\n$\n")) << "the end marks stay";

	const auto record = converted.substr(converted.find('#'), converted.find("\n$") - converted.find('#'));
	const auto sword = Read(record);
	ASSERT_TRUE(sword);
	EXPECT_EQ(3, sword->GetValue(EKey::kDiceCount));
	EXPECT_EQ(6, sword->GetValue(EKey::kDiceSides));
}

// A record that can't be read -- its prototype is gone -- is written back as it was, not lost.
TEST_F(PlayerItemsConversion, AnUnreadableRecordIsKept) {
	const std::string lost = "#100799\nVal1: 3~\nDGsc: x 5#~\n";
	const auto text = File(lost + "#100712\nVal1: 3~\n");
	player_items::RecordsConversion result;
	const auto converted = player_items::ConvertItemRecords(text, result);
	EXPECT_EQ(1, result.rewritten);
	EXPECT_EQ(1, result.kept);
	EXPECT_EQ(0u, converted.find("* Items file\n" + lost)) << converted;
	EXPECT_NE(std::string::npos, converted.find("#100712\n"));
}

// A type with no layout carries no values: its old slots are dropped, and the record has no ValN left.
TEST_F(PlayerItemsConversion, ATypeWithoutKeysDropsItsSlots) {
	const auto text = File("#100713\nVal2: 7~\n");
	player_items::RecordsConversion result;
	const auto converted = player_items::ConvertItemRecords(text, result);
	EXPECT_EQ(1, result.rewritten);
	EXPECT_EQ(std::string::npos, converted.find("Val2")) << converted;
}

TEST_F(PlayerItemsConversion, ConvertingTwiceChangesNothing) {
	const auto text = File("#100712\nVal1: 3~\n#100713\nLctn: 2~\nVal2: 7~\n");
	player_items::RecordsConversion first;
	const auto once = player_items::ConvertItemRecords(text, first);
	player_items::RecordsConversion second;
	const auto twice = player_items::ConvertItemRecords(once, second);
	EXPECT_EQ(once, twice);
	EXPECT_EQ(2, second.rewritten);
}

// An old record of another type than its prototype's left out the slots equal to the prototype's.
// They come from the prototype, as the old reader took them.
TEST_F(PlayerItemsConversion, ASlotLeftOutComesFromThePrototypeOfAnotherType) {
	const auto hide = Read("#100714\nType: 9~\nVal1: 23~\n");
	ASSERT_TRUE(hide);
	EXPECT_EQ(8, hide->GetValue(EKey::kArmorClass));
	EXPECT_EQ(23, hide->GetValue(EKey::kArmour));
	EXPECT_FALSE(hide->HasValue(EKey::kFoodFullness));
}

// A new record carries all its keys; the prototype's slots are not mixed in.
TEST_F(PlayerItemsConversion, ANewRecordOfAnotherTypeTakesOnlyItsKeys) {
	const auto hide = Read("#100714\nType: 9~\nKeys:\nARMOUR 23\n~\n");
	ASSERT_TRUE(hide);
	EXPECT_FALSE(hide->HasValue(EKey::kArmorClass));
	EXPECT_EQ(23, hide->GetValue(EKey::kArmour));
}

// An item whose keys all went is written with an empty Keys block, or it would read back the
// prototype's keys.
TEST_F(PlayerItemsConversion, AnEmptyKeySetStaysEmpty) {
	const auto text = File("#100712\nVal1: 0~\nVal2: 0~\n");
	player_items::RecordsConversion result;
	const auto converted = player_items::ConvertItemRecords(text, result);
	EXPECT_NE(std::string::npos, converted.find("Keys:\n~\n")) << converted;
	const auto record = converted.substr(converted.find('#'), converted.find("\n$") - converted.find('#'));
	const auto sword = Read(record);
	ASSERT_TRUE(sword);
	EXPECT_FALSE(sword->HasValue(EKey::kDiceCount));
	EXPECT_FALSE(sword->HasValue(EKey::kDiceSides));
}

// An old Vals block held only the keys from before #4489; the slot keys come from the prototype.
TEST_F(PlayerItemsConversion, AnOldValsBlockKeepsThePrototypesSlotKeys) {
	const auto bread = Read("#100714\nVals:\nLIQUID_TIMER 5\n~\n");
	ASSERT_TRUE(bread);
	EXPECT_EQ(8, bread->GetValue(EKey::kFoodFullness));
	EXPECT_EQ(5, bread->GetValue(EKey::kLiquidTimer));
}

// An old record's own slot beats the prototype's key.
TEST_F(PlayerItemsConversion, AnOldSlotBeatsThePrototypesKeyNextToAValsBlock) {
	const auto bread = Read("#100714\nVal0: 3~\nVals:\nLIQUID_TIMER 5\n~\n");
	ASSERT_TRUE(bread);
	EXPECT_EQ(3, bread->GetValue(EKey::kFoodFullness));
	EXPECT_EQ(5, bread->GetValue(EKey::kLiquidTimer));
}

// A new Keys block is the whole set: a key it lacks is not taken from the prototype.
TEST_F(PlayerItemsConversion, AKeysBlockIsTheWholeSet) {
	const auto bread = Read("#100714\nKeys:\nLIQUID_TIMER 5\n~\n");
	ASSERT_TRUE(bread);
	EXPECT_FALSE(bread->HasValue(EKey::kFoodFullness));
	EXPECT_EQ(5, bread->GetValue(EKey::kLiquidTimer));
}

// An item of another type with the prototype's values still says so with a Keys block.
TEST_F(PlayerItemsConversion, AnItemOfAnotherTypeAlwaysWritesItsKeys) {
	const auto text = File("#100714\nType: 9~\nVal0: 8~\n");
	player_items::RecordsConversion result;
	const auto converted = player_items::ConvertItemRecords(text, result);
	EXPECT_NE(std::string::npos, converted.find("Keys:")) << converted;
	const auto record = converted.substr(converted.find('#'), converted.find("\n$") - converted.find('#'));
	const auto hide = Read(record);
	ASSERT_TRUE(hide);
	EXPECT_EQ(8, hide->GetValue(EKey::kArmorClass));
	EXPECT_FALSE(hide->HasValue(EKey::kFoodFullness));
}

// A carried corpse was saved on the stand-in with its mob in val2 and the mark 1 in val3.
TEST_F(PlayerItemsConversion, AnOldCorpseStaysACorpse) {
	const auto text = File("#100714\nType: 15~\nVal0: 0~\nVal2: -1~\nVal3: 1~\n");
	player_items::RecordsConversion result;
	const auto converted = player_items::ConvertItemRecords(text, result);
	const auto record = converted.substr(converted.find('#'), converted.find("\n$") - converted.find('#'));
	const auto corpse = Read(record);
	ASSERT_TRUE(corpse);
	EXPECT_TRUE(IS_CORPSE(corpse.get())) << converted;
	EXPECT_EQ(-1, corpse->GetValue(EKey::kCorpseMobVnum, 0));
	EXPECT_FALSE(corpse->HasValue(EKey::kLockDifficulty));
	EXPECT_FALSE(corpse->HasValue(EKey::kKeyVnum));
}

// A chest of its own container prototype with lock difficulty 1 is no corpse.
TEST_F(PlayerItemsConversion, AChestWithLockOneIsNoCorpse) {
	const auto chest_vnum = 100715;
	const auto chest = Proto(chest_vnum);
	obj_proto[chest]->set_type(EObjType::kContainer);
	obj_proto[chest]->SetPotionValues(ObjVal());
	const auto obj = Read("#100715\nVal3: 1~\n");
	ASSERT_TRUE(obj);
	EXPECT_FALSE(IS_CORPSE(obj.get()));
	EXPECT_EQ(1, obj->GetValue(EKey::kLockDifficulty));
}

TEST_F(PlayerItemsConversion, AFileWithoutItemsStaysAsItIs) {
	const std::string text = "* Items file\n\n$\n$\n";
	player_items::RecordsConversion result;
	EXPECT_EQ(text, player_items::ConvertItemRecords(text, result));
	EXPECT_EQ(0, result.rewritten);
}

}  // namespace player_items_conversion_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
