// issue #4489: named object values (ObjVal) and the per-type layout table (obj_values).

#include "engine/entities/obj_data.h"
#include "engine/entities/obj_values_layout.h"
#include "utils/utils_parse.h"

#include <gtest/gtest.h>

#include <set>
#include <string>

namespace obj_values_layout_test {

using EKey = ObjVal::EValueKey;

ObjData::shared_ptr MakeObj(EObjType type) {
	auto obj = std::make_shared<ObjData>(CObjectPrototype(42));
	obj->set_type(type);
	return obj;
}

TEST(ObjValues, SetStoresNegativesAndFindTellsMissingApart) {
	ObjVal values;
	EXPECT_FALSE(values.Find(EKey::kCurCharges).has_value());
	EXPECT_FALSE(values.Has(EKey::kCurCharges));

	values.Set(EKey::kCurCharges, -1);
	ASSERT_TRUE(values.Find(EKey::kCurCharges).has_value());
	EXPECT_EQ(-1, *values.Find(EKey::kCurCharges));
	EXPECT_TRUE(values.Has(EKey::kCurCharges));

	values.Set(EKey::kCurCharges, 0);
	EXPECT_EQ(0, *values.Find(EKey::kCurCharges)) << "zero is a value, not a removal";

	values.Remove(EKey::kCurCharges);
	EXPECT_FALSE(values.Has(EKey::kCurCharges));
}

TEST(ObjValues, OldSetStillErasesOnNegative) {
	ObjVal values;
	values.Set(EKey::kLiquidPoison, 1);
	values.set(EKey::kLiquidPoison, -1);
	EXPECT_FALSE(values.Has(EKey::kLiquidPoison)) << "potion and drink code relies on set(-1) erasing";
	EXPECT_EQ(-1, values.get(EKey::kLiquidPoison));
}

TEST(ObjValues, GetValueOnTheObjectFallsBackToMissing) {
	const auto obj = MakeObj(EObjType::kWand);
	EXPECT_EQ(0, obj->GetValue(EKey::kCurCharges));
	EXPECT_EQ(7, obj->GetValue(EKey::kCurCharges, 7));
	obj->SetValue(EKey::kCurCharges, -3);
	EXPECT_EQ(-3, obj->GetValue(EKey::kCurCharges, 7));
	obj->RemoveValue(EKey::kCurCharges);
	EXPECT_FALSE(obj->HasValue(EKey::kCurCharges));
}

TEST(ObjValues, NegativeValuesSurviveFileAndZoneFormats) {
	text_id::Init();  // key names; idempotent
	ObjVal values;
	values.Set(EKey::kSpell1Num, 42);
	values.Set(EKey::kCurCharges, -1);

	// print_to_file wraps the pairs in "Vals:" ... "~"; the item file reader hands init_from_file the
	// text between them.
	std::string file = values.print_to_file();
	const auto body_start = file.find('\n') + 1;
	const auto body_end = file.rfind("~");
	ObjVal from_file;
	from_file.init_from_file(file.substr(body_start, body_end - body_start).c_str());
	EXPECT_EQ(values, from_file);

	ObjVal from_zone;
	from_zone.init_from_zone("CUR_CHARGES -1");
	ASSERT_TRUE(from_zone.Has(EKey::kCurCharges));
	EXPECT_EQ(-1, *from_zone.Find(EKey::kCurCharges));
}

TEST(ObjValuesLayout, PruningKeepsOnlyTheKeysOfTheType) {
	const auto wand = MakeObj(EObjType::kWand);
	wand->SetValue(EKey::kSpell1Num, 10);
	wand->SetValue(EKey::kCurCharges, 3);
	wand->SetValue(EKey::kPotionProtoVnum, 100);   // a leftover from a drink: not a wand key
	EXPECT_EQ(1, wand->remove_incorrect_values_keys(wand->get_type()));
	EXPECT_TRUE(wand->HasValue(EKey::kSpell1Num));
	EXPECT_TRUE(wand->HasValue(EKey::kCurCharges));
	EXPECT_FALSE(wand->HasValue(EKey::kPotionProtoVnum));

	const auto food = MakeObj(EObjType::kFood);
	food->SetValue(EKey::kLiquidPoison, 1);
	food->SetValue(EKey::kLiquidTimer, 500);
	food->SetValue(EKey::kSpell1Num, 10);
	EXPECT_EQ(1, food->remove_incorrect_values_keys(food->get_type()));
	EXPECT_TRUE(food->HasValue(EKey::kLiquidPoison));
	EXPECT_TRUE(food->HasValue(EKey::kLiquidTimer));

	const auto chest = MakeObj(EObjType::kContainer);
	chest->SetValue(EKey::kSpell1Num, 10);
	chest->SetValue(EKey::kPotionProtoVnum, 100);
	EXPECT_EQ(2, chest->remove_incorrect_values_keys(chest->get_type())) << "a type not in the table carries no keys";
	EXPECT_TRUE(chest->get_all_values().empty());
}

TEST(ObjValuesLayout, PotionAndDrinksShareTheirKeys) {
	for (const auto type : {EObjType::kPotion, EObjType::kLiquidContainer, EObjType::kFountain}) {
		EXPECT_TRUE(obj_values::IsAllowedKey(type, EKey::kSpell1Num));
		EXPECT_TRUE(obj_values::IsAllowedKey(type, EKey::kLiquidType));
		EXPECT_TRUE(obj_values::IsAllowedKey(type, EKey::kMakerSkill));
		EXPECT_FALSE(obj_values::IsAllowedKey(type, EKey::kCurCharges));
		EXPECT_TRUE(obj_values::SlotsRetired(type));
	}
	EXPECT_FALSE(obj_values::SlotsRetired(EObjType::kFood)) << "food still keeps fullness in val0";
	EXPECT_FALSE(obj_values::SlotsRetired(EObjType::kWeapon));
}

TEST(ObjValuesLayout, EverySlotKeyIsAKeyOfItsType) {
	std::set<int> seen;
	for (int t = EObjType::kItemUndefined; t <= EObjType::kCraftMaterial2; ++t) {
		const auto type = static_cast<EObjType>(t);
		const auto *layout = obj_values::FindLayout(type);
		if (!layout) {
			continue;
		}
		EXPECT_EQ(type, layout->type);
		EXPECT_TRUE(seen.insert(t).second) << "type " << t << " is in the table twice";
		for (const auto &slot : layout->slots) {
			if (slot) {
				EXPECT_TRUE(obj_values::IsAllowedKey(type, *slot)) << "type " << t;
			}
		}
	}
}

TEST(ObjValuesLayout, ConvertSlotsMovesNonZeroSlotsIntoKeys) {
	obj_values::TypeLayout layout;
	layout.type = EObjType::kOther;
	layout.keys = {EKey::kMaxCharges, EKey::kCurCharges};
	layout.slots[1] = EKey::kMaxCharges;
	layout.slots[2] = EKey::kCurCharges;

	const auto obj = MakeObj(EObjType::kOther);
	obj->set_val(0, 9);    // not mapped: stays a slot
	obj->set_val(1, 5);
	obj->set_val(2, -1);   // negatives move too
	obj->set_val(3, 0);

	EXPECT_TRUE(obj_values::ConvertSlots(*obj, layout));
	EXPECT_EQ(5, obj->GetValue(EKey::kMaxCharges));
	EXPECT_EQ(-1, *obj->FindValue(EKey::kCurCharges));
	EXPECT_EQ(9, obj->get_val(0));
	EXPECT_EQ(0, obj->get_val(1));
	EXPECT_EQ(0, obj->get_val(2));

	EXPECT_FALSE(obj_values::ConvertSlots(*obj, layout)) << "converted slots are zero: nothing moves twice";
	EXPECT_EQ(5, obj->GetValue(EKey::kMaxCharges));
}

TEST(ObjValuesLayout, AnInstanceOldSlotBeatsTheKeyFromItsPrototype) {
	obj_values::TypeLayout layout;
	layout.type = EObjType::kOther;
	layout.keys = {EKey::kCurCharges};
	layout.slots[2] = EKey::kCurCharges;

	const auto obj = MakeObj(EObjType::kOther);
	obj->SetValue(EKey::kCurCharges, 10);   // inherited from the converted prototype
	obj->set_val(2, 4);                      // the item file's own old Val2
	EXPECT_TRUE(obj_values::ConvertSlots(*obj, layout));
	EXPECT_EQ(4, obj->GetValue(EKey::kCurCharges));
}

TEST(ObjValuesLayout, ZeroSlotsSetNoKey) {
	obj_values::TypeLayout layout;
	layout.type = EObjType::kOther;
	layout.keys = {EKey::kCurCharges};
	layout.slots[2] = EKey::kCurCharges;

	const auto obj = MakeObj(EObjType::kOther);
	EXPECT_FALSE(obj_values::ConvertSlots(*obj, layout));
	EXPECT_FALSE(obj->HasValue(EKey::kCurCharges));
}

}  // namespace obj_values_layout_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
