// issue #4489: named object values (ObjVal) and the per-type layout table (obj_values).

#include "engine/entities/obj_data.h"
#include "engine/entities/obj_values_layout.h"
#include "utils/utils_parse.h"
#include "utils/utils.h"
#include "engine/db/db.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/obj_save.h"
#include "engine/db/world_objects.h"
#include "engine/entities/zone.h"
#include "gameplay/mechanics/obj_enchant.h"

#include <gtest/gtest.h>

#include <set>
#include <sstream>
#include <string>
#include <vector>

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
	EXPECT_TRUE(obj_values::SlotsRetired(EObjType::kFood)) << "food's fullness is a key now";
	EXPECT_FALSE(obj_values::SlotsRetired(EObjType::kOther)) << "a type with no layout keeps its slots";
}

// issue #4489, step 2: the simple types. Each old slot and the key it became.
TEST(ObjValuesLayout, SimpleTypesMapTheirSlots) {
	struct Case {
		EObjType type;
		size_t slot;
		EKey key;
	};
	const Case cases[] = {
		{EObjType::kLightSource, 2, EKey::kBurnHours},
		{EObjType::kMoney, 0, EKey::kMoneyAmount},
		{EObjType::kMoney, 1, EKey::kCurrency},
		{EObjType::kBandage, 0, EKey::kBandageHeal},
		{EObjType::kEnchant, 0, EKey::kEnchantWeight},
		{EObjType::kFood, 0, EKey::kFoodFullness},
		{EObjType::kMagicContaner, 0, EKey::kSpell1Num},
		{EObjType::kMagicContaner, 1, EKey::kArrowCapacity},
		{EObjType::kMagicContaner, 2, EKey::kArrowCount},
		{EObjType::kMagicContaner, 3, EKey::kArrowCharges},
		{EObjType::kMagicArrow, 0, EKey::kSpell1Num},
		{EObjType::kMagicArrow, 1, EKey::kArrowCapacity},
		{EObjType::kMagicArrow, 2, EKey::kArrowCount},
		{EObjType::kMagicArrow, 3, EKey::kArrowCharges},
	};
	for (const auto &c : cases) {
		ASSERT_TRUE(obj_values::SlotKey(c.type, c.slot).has_value()) << "type " << c.type << " slot " << c.slot;
		EXPECT_EQ(c.key, *obj_values::SlotKey(c.type, c.slot)) << "type " << c.type << " slot " << c.slot;
		EXPECT_TRUE(obj_values::SlotsRetired(c.type));
	}
	EXPECT_FALSE(obj_values::SlotKey(EObjType::kLightSource, 0).has_value());
	EXPECT_FALSE(obj_values::SlotKey(EObjType::kFood, 3).has_value()) << "food's val3 has its own converter";
	EXPECT_FALSE(obj_values::SlotKey(EObjType::kOther, 0).has_value()) << "a type with no layout maps no slot";
	for (const auto type : {EObjType::kNote, EObjType::kTrap}) {
		ASSERT_NE(nullptr, obj_values::FindLayout(type));
		EXPECT_TRUE(obj_values::FindLayout(type)->keys.empty()) << "type " << type << " used none of its slots";
	}
}

// issue #4489, step 3: weapons and the four armour types.
TEST(ObjValuesLayout, WeaponAndArmourMapTheirSlots) {
	EXPECT_FALSE(obj_values::SlotKey(EObjType::kWeapon, 0).has_value()) << "a weapon's val0 was never used";
	EXPECT_EQ(EKey::kDiceCount, obj_values::SlotKey(EObjType::kWeapon, 1));
	EXPECT_EQ(EKey::kDiceSides, obj_values::SlotKey(EObjType::kWeapon, 2));
	EXPECT_EQ(EKey::kAttackType, obj_values::SlotKey(EObjType::kWeapon, 3));
	EXPECT_TRUE(obj_values::SlotsRetired(EObjType::kWeapon));
	for (const auto type : {EObjType::kArmor, EObjType::kLightArmor, EObjType::kMediumArmor, EObjType::kHeavyArmor}) {
		EXPECT_EQ(EKey::kArmorClass, obj_values::SlotKey(type, 0)) << "type " << type;
		EXPECT_EQ(EKey::kArmour, obj_values::SlotKey(type, 1)) << "type " << type;
		EXPECT_FALSE(obj_values::SlotKey(type, 2).has_value()) << "type " << type;
		EXPECT_FALSE(obj_values::SlotKey(type, 3).has_value()) << "type " << type;
		EXPECT_TRUE(obj_values::SlotsRetired(type));
		EXPECT_FALSE(obj_values::IsAllowedKey(type, EKey::kDiceCount)) << "type " << type;
	}
}

TEST(ObjValuesLayout, AWeaponFromTheWorldKeepsItsDiceAndLosesVal0) {
	// As 50504 in the world: val0 = 4 was left from an earlier type.
	const auto axe = std::make_shared<ObjData>(CObjectPrototype(42));
	axe->set_val(0, 4);
	axe->set_val(1, 7);
	axe->set_val(2, 4);
	axe->set_val(3, 3);
	axe->set_type(EObjType::kWeapon);

	const auto result = obj_values::ConvertSlots(*axe);
	EXPECT_EQ(7, axe->GetValue(EKey::kDiceCount));
	EXPECT_EQ(4, axe->GetValue(EKey::kDiceSides));
	EXPECT_EQ(3, axe->GetValue(EKey::kAttackType));
	ASSERT_EQ(1u, result.dropped.size());
	EXPECT_EQ(0u, result.dropped[0].slot);
	EXPECT_EQ(4, result.dropped[0].value);
	EXPECT_EQ(7, axe->get_val(1)) << "slot code reads the key until step 8";
}

TEST(ObjValuesLayout, ArmourKeepsNegativeArmour) {
	const auto shirt = std::make_shared<ObjData>(CObjectPrototype(42));
	shirt->set_val(0, 3);
	shirt->set_val(1, -2);
	shirt->set_val(2, 4);
	shirt->set_type(EObjType::kArmor);

	const auto result = obj_values::ConvertSlots(*shirt);
	EXPECT_EQ(3, shirt->GetValue(EKey::kArmorClass));
	EXPECT_EQ(-2, shirt->GetValue(EKey::kArmour));
	ASSERT_EQ(1u, result.dropped.size());
	EXPECT_EQ(2u, result.dropped[0].slot);
}

// issue #4489, step 4: books.
TEST(ObjValuesLayout, ABookMovesAllFourSlotsIntoKeys) {
	// As 27266 in the world: an upgrade book with the remort cap (-1).
	const auto book = std::make_shared<ObjData>(CObjectPrototype(42));
	book->set_val(0, EBook::kSkillUpgrade);
	book->set_val(1, 181);
	book->set_val(2, 5);
	book->set_val(3, -1);
	book->set_type(EObjType::kBook);

	const auto result = obj_values::ConvertSlots(*book);
	EXPECT_TRUE(result.changed);
	EXPECT_TRUE(result.dropped.empty());
	EXPECT_EQ(EBook::kSkillUpgrade, book->GetValue(EKey::kBookKind));
	EXPECT_EQ(181, book->GetValue(EKey::kBookContent));
	EXPECT_EQ(5, book->GetValue(EKey::kBookLevel));
	EXPECT_EQ(-1, book->GetValue(EKey::kBookSkillCap));
	EXPECT_TRUE(obj_values::SlotsRetired(EObjType::kBook));

	// A spell book's kind is 0: no key, and a missing key reads as a spell book.
	const auto spell_book = MakeObj(EObjType::kBook);
	spell_book->set_val(0, EBook::kSpell);
	EXPECT_FALSE(spell_book->HasValue(EKey::kBookKind));
	EXPECT_EQ(EBook::kSpell, spell_book->GetValue(EKey::kBookKind));
}

// issue #4489, step 5: drink containers and fountains are in the table like any other type.
TEST(ObjValuesLayout, DrinksMapTheirLiquidCore) {
	for (const auto type : {EObjType::kLiquidContainer, EObjType::kFountain}) {
		EXPECT_EQ(EKey::kLiquidCapacity, obj_values::SlotKey(type, 0)) << "type " << type;
		EXPECT_EQ(EKey::kLiquidCurrent, obj_values::SlotKey(type, 1)) << "type " << type;
		EXPECT_EQ(EKey::kLiquidType, obj_values::SlotKey(type, 2)) << "type " << type;
		EXPECT_FALSE(obj_values::SlotKey(type, 3).has_value()) << "val3 has its own converter";
		EXPECT_FALSE(obj_values::FindLayout(type)->converted_by_hand);
		EXPECT_TRUE(obj_values::IsAllowedKey(type, EKey::kSpell1Num)) << "a potion can be poured in";
	}
}

TEST(ObjValuesLayout, EnchantDiceTouchOnlyWeapons) {
	ObjectEnchant::enchant ench;
	ench.ndice_ = 1;
	ench.sdice_ = -10;

	const auto sword = MakeObj(EObjType::kWeapon);
	sword->SetValue(EKey::kDiceCount, 2);
	sword->SetValue(EKey::kDiceSides, 3);
	ench.apply_to_obj(sword.get());
	EXPECT_EQ(3, sword->GetValue(EKey::kDiceCount));
	EXPECT_EQ(0, sword->GetValue(EKey::kDiceSides)) << "dice never go below zero";

	// An enchanted eternal light used to go out: val2 was clamped to zero for every type.
	const auto lamp = MakeObj(EObjType::kLightSource);
	lamp->SetValue(EKey::kBurnHours, -1);
	ench.apply_to_obj(lamp.get());
	EXPECT_EQ(-1, lamp->GetValue(EKey::kBurnHours));
	EXPECT_FALSE(lamp->HasValue(EKey::kDiceCount));
}

TEST(ObjValuesLayout, AMappedSlotReadsAndWritesItsKey) {
	const auto light = MakeObj(EObjType::kLightSource);
	light->set_val(2, -1);
	EXPECT_EQ(-1, *light->FindValue(EKey::kBurnHours)) << "eternal light keeps its -1";
	EXPECT_EQ(-1, light->get_val(2));
	EXPECT_EQ(0, light->GetRawVal(2));

	light->SetValue(EKey::kBurnHours, 24);
	EXPECT_EQ(24, light->get_val(2));
	light->dec_val(2);
	light->add_val(2, 3);
	EXPECT_EQ(26, light->GetValue(EKey::kBurnHours));

	light->set_val(2, 0);
	EXPECT_FALSE(light->HasValue(EKey::kBurnHours)) << "0 is stored as no key";
	EXPECT_EQ(0, light->get_val(2));

	light->set_val(1, 999);   // not mapped: stays a raw slot
	EXPECT_EQ(999, light->GetRawVal(1));
	EXPECT_EQ(999, light->get_val(1));
}

TEST(ObjValuesLayout, ASlotSetBeforeTheTypeIsConvertedLater) {
	const auto money = std::make_shared<ObjData>(CObjectPrototype(42));
	money->set_val(0, 500);   // no type yet: a raw slot, as some loaders do it
	money->set_val(1, 9);
	money->set_type(EObjType::kMoney);
	EXPECT_EQ(500, money->get_val(0)) << "until converted, the slot is read";
	EXPECT_TRUE(obj_values::ConvertSlots(*money).changed);
	EXPECT_EQ(500, money->GetValue(EKey::kMoneyAmount));
	EXPECT_EQ(9, money->GetValue(EKey::kCurrency));
	EXPECT_EQ(0, money->GetRawVal(0));
}

TEST(ObjValuesLayout, ZoneKeysOverrideSlotsReadBeforeThem) {
	text_id::Init();
	const auto light = MakeObj(EObjType::kLightSource);
	light->set_val(2, 48);                       // the values: list
	light->init_values_from_zone("BURN_HOURS -1");  // extra_values, read after it
	EXPECT_EQ(-1, light->get_val(2));
}

// Item files (rent, depot, mail...) store an item as a diff against its prototype.
class ObjValuesItemFile : public ::testing::Test {
 protected:
	static constexpr ObjVnum kVnum = 100711;

	void SetUp() override {
		text_id::Init();
		// Creating an item from its prototype looks up the prototype's zone (zone 0 by default).
		saved_zones_ = zone_table.size();
		if (zone_table.empty()) {
			zone_table.emplace_back();
		}
		rnum_ = GetObjRnum(kVnum);
		if (rnum_ < 0) {
			rnum_ = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(kVnum), kVnum));
		}
	}

	void TearDown() override {
		for (const auto &obj : loaded_) {
			world_objects.remove(obj);
		}
		zone_table.resize(saved_zones_);
	}

	void SetProto(EObjType type, size_t slot, int value) {
		const auto &proto = obj_proto[rnum_];
		proto->set_type(type);
		proto->SetPotionValues(ObjVal());
		proto->set_val(slot, value);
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

	ObjRnum rnum_{-1};
	size_t saved_zones_{0};
	std::vector<ObjData::shared_ptr> loaded_;
};

// A save from before the migration: the slot comes first, then a Vals block that replaces the whole
// key set. The slot must survive it.
TEST_F(ObjValuesItemFile, AnOldSlotSurvivesTheValsBlockAfterIt) {
	SetProto(EObjType::kFood, 0, 10);
	const auto food = Read("#100711\nVal0: 5~\nVals:\nLIQUID_TIMER 100\n~\n");
	ASSERT_TRUE(food);
	EXPECT_EQ(5, food->GetValue(EKey::kFoodFullness));
	EXPECT_EQ(100, food->GetValue(EKey::kLiquidTimer));
}

TEST_F(ObjValuesItemFile, AnInstanceValueRoundTripsAgainstItsPrototype) {
	SetProto(EObjType::kLightSource, 2, 48);
	const auto light = Read("#100711\n");
	ASSERT_TRUE(light);
	EXPECT_EQ(48, light->GetValue(EKey::kBurnHours)) << "from the prototype";
	light->SetValue(EKey::kBurnHours, -1);

	std::stringstream out;
	write_one_object(out, light.get(), 0);
	const auto again = Read(out.str());
	ASSERT_TRUE(again);
	EXPECT_EQ(-1, again->GetValue(EKey::kBurnHours));
}

// A save from before issue #3691: a Vals block without the liquid keys replaces the whole key set.
// The container gets its prototype's capacity back, but not its contents.
TEST_F(ObjValuesItemFile, AnOldDrinkSaveGetsItsCapacityFromThePrototype) {
	SetProto(EObjType::kLiquidContainer, 0, 24);
	obj_proto[rnum_]->set_val(1, 24);
	const auto flask = Read("#100711\nVals:\nLIQUID_TIMER 100\n~\n");
	ASSERT_TRUE(flask);
	EXPECT_EQ(24, flask->GetValue(EKey::kLiquidCapacity));
	EXPECT_EQ(0, flask->GetValue(EKey::kLiquidCurrent));
	EXPECT_EQ(100, flask->GetValue(EKey::kLiquidTimer));
}

// A purse saved before the migration kept its owner in val3, which a plain container reads as its lock.
TEST_F(ObjValuesItemFile, AnOldPurseKeepsItsOwner) {
	SetProto(EObjType::kContainer, 1, 5);
	obj_proto[rnum_]->set_val(2, -1);
	const auto saved_purse_rnum = system_obj::PURSE_RNUM;
	system_obj::PURSE_RNUM = rnum_;
	const auto purse = Read("#100711\nVal3: 4242~\n");
	ASSERT_TRUE(purse);
	EXPECT_EQ(4242, purse->GetValue(EKey::kPurseOwner));
	EXPECT_FALSE(purse->HasValue(EKey::kLockDifficulty));
	EXPECT_EQ(5, purse->GetValue(EKey::kContainerFlags));

	std::stringstream out;
	write_one_object(out, purse.get(), 0);
	const auto again = Read(out.str());
	system_obj::PURSE_RNUM = saved_purse_rnum;
	ASSERT_TRUE(again);
	EXPECT_EQ(4242, again->GetValue(EKey::kPurseOwner));
	EXPECT_FALSE(again->HasValue(EKey::kLockDifficulty));
}

// An im component saved before the migration wrote its source mob in Val3, where its prototype keeps
// the class. The class stays, the mob gets a key of its own, and the new file carries both.
TEST_F(ObjValuesItemFile, AnOldComponentKeepsItsClassAndItsMob) {
	SetProto(EObjType::kMagicComponent, 3, static_cast<int>(EIngredientClass::kJiv));
	const auto read = [this](std::string text) {
		text += "$\n";
		char *data = text.data();
		int error = 0;
		auto obj = read_one_object_new(&data, &error);
		EXPECT_TRUE(error == 0 || error > 100) << "im types are not loaded here, so only their check may fail";
		if (obj) {
			loaded_.push_back(obj);
		}
		return obj;
	};
	const auto component = read("#100711\nVal1: 20~\nVal2: 5~\nVal3: 4242~\n");
	ASSERT_TRUE(component);
	EXPECT_EQ(20, component->GetValue(EKey::kComponentPower));
	EXPECT_EQ(5, component->GetValue(EKey::kComponentType));
	EXPECT_EQ(static_cast<int>(EIngredientClass::kJiv), component->GetValue(EKey::kComponentClass));
	EXPECT_EQ(4242, component->GetValue(EKey::kComponentMobVnum));
	EXPECT_EQ(4242, component->get_val(3)) << "an instance's val3 is its mob, as before";

	std::stringstream out;
	write_one_object(out, component.get(), 0);
	EXPECT_EQ(std::string::npos, out.str().find("Val3"));
	const auto again = read(out.str());
	ASSERT_TRUE(again);
	EXPECT_EQ(20, again->GetValue(EKey::kComponentPower));
	EXPECT_EQ(static_cast<int>(EIngredientClass::kJiv), again->GetValue(EKey::kComponentClass));
	EXPECT_EQ(4242, again->GetValue(EKey::kComponentMobVnum));
}

TEST(ObjValuesLayout, IngredientsAndCraftMaterialsMapTheirSlots) {
	const auto rune = MakeObj(EObjType::kMagicIngredient);
	for (size_t slot = 1; slot < 4; ++slot) {
		rune->set_val(slot, 100 + static_cast<int>(slot));
	}
	EXPECT_EQ(101, rune->GetValue(EKey::kIngredientProto));
	EXPECT_EQ(102, rune->GetValue(EKey::kIngredientUses));
	EXPECT_EQ(103, rune->GetValue(EKey::kIngredientLastUse));

	const auto skin = MakeObj(EObjType::kCraftMaterial);
	for (size_t slot = 0; slot < 4; ++slot) {
		skin->set_val(slot, 200 + static_cast<int>(slot));
	}
	EXPECT_EQ(200, skin->GetValue(EKey::kCraftLevel));
	EXPECT_EQ(201, skin->GetValue(EKey::kIngredientProto)) << "the same key as a rune's: what it counts as";
	EXPECT_EQ(202, skin->GetValue(EKey::kCraftStrength));
	EXPECT_EQ(203, skin->GetValue(EKey::kCraftGrade));

	const auto component = MakeObj(EObjType::kMagicComponent);
	component->set_val(3, static_cast<int>(EIngredientClass::kTverd));
	EXPECT_EQ(static_cast<int>(EIngredientClass::kTverd), component->GetValue(EKey::kComponentClass));
	EXPECT_TRUE(obj_values::SlotsRetired(EObjType::kMagicComponent));
	EXPECT_FALSE(obj_values::SlotKey(EObjType::kMagicComponent, 0).has_value());
}

// A rune's val0 packed the delay between uses (bits 0-7) and the minimum level (bits 8-13).
TEST(ObjValuesLayout, ARuneSplitsItsDelayAndLevel) {
	const auto rune = MakeObj(EObjType::kMagicIngredient);
	rune->SetRawVal(0, 15 | (8 << 8));
	auto result = obj_values::ConvertSlots(*rune);
	EXPECT_TRUE(result.changed);
	EXPECT_TRUE(result.dropped.empty());
	EXPECT_EQ(15, rune->GetValue(EKey::kIngredientDelay));
	EXPECT_EQ(8, rune->GetValue(EKey::kIngredientLevel));
	EXPECT_EQ(0, rune->GetRawVal(0));
	EXPECT_FALSE(obj_values::ConvertSlots(*rune).changed) << "converted once";

	// Three world runes hold 17932: delay 12, level bits 6, and bit 14 that their use never read.
	const auto odd = MakeObj(EObjType::kMagicIngredient);
	odd->SetRawVal(0, 17932);
	result = obj_values::ConvertSlots(*odd);
	EXPECT_EQ(12, odd->GetValue(EKey::kIngredientDelay));
	EXPECT_EQ(6, odd->GetValue(EKey::kIngredientLevel));
	ASSERT_EQ(1u, result.dropped.size());
	EXPECT_EQ(0u, result.dropped[0].slot);
	EXPECT_EQ(1 << 14, result.dropped[0].value);

	const auto no_level = MakeObj(EObjType::kMagicIngredient);
	no_level->SetRawVal(0, 60);
	obj_values::ConvertSlots(*no_level);
	EXPECT_EQ(60, no_level->GetValue(EKey::kIngredientDelay));
	EXPECT_FALSE(no_level->HasValue(EKey::kIngredientLevel));
}

TEST(ObjValuesLayout, AContainerMapsItsSlotsByWhatItIs) {
	const auto chest = MakeObj(EObjType::kContainer);
	chest->set_val(0, 100);
	chest->set_val(1, 13);
	chest->set_val(2, 9501);
	chest->set_val(3, 1);
	EXPECT_EQ(100, chest->GetValue(EKey::kCarryWeight));
	EXPECT_EQ(13, chest->GetValue(EKey::kContainerFlags));
	EXPECT_EQ(9501, chest->GetValue(EKey::kKeyVnum));
	EXPECT_EQ(1, chest->GetValue(EKey::kLockDifficulty));
	EXPECT_FALSE(IS_CORPSE(chest)) << "a lock difficulty of 1 is not a corpse";

	const auto corpse = MakeObj(EObjType::kContainer);
	corpse->SetValue(EKey::kCorpse, ObjData::CORPSE_INDICATOR);
	corpse->SetValue(EKey::kCorpseMobVnum, -1);
	EXPECT_TRUE(IS_CORPSE(corpse));
	EXPECT_FALSE(IS_MOB_CORPSE(corpse));
	EXPECT_EQ(-1, corpse->get_val(2));
	EXPECT_EQ(1, corpse->get_val(3));
	corpse->set_val(2, 9001);    // a trigger's old setval lands on the corpse key
	EXPECT_EQ(9001, corpse->GetValue(EKey::kCorpseMobVnum));
	EXPECT_TRUE(IS_MOB_CORPSE(corpse));
	EXPECT_FALSE(corpse->HasValue(EKey::kKeyVnum));

	const auto purse = MakeObj(EObjType::kContainer);
	purse->SetValue(EKey::kPurseOwner, 77);
	EXPECT_EQ(77, purse->get_val(3));
	EXPECT_FALSE(IS_CORPSE(purse));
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

	EXPECT_TRUE(obj_values::ConvertSlots(*obj, layout).changed);
	EXPECT_EQ(5, obj->GetValue(EKey::kMaxCharges));
	EXPECT_EQ(-1, *obj->FindValue(EKey::kCurCharges));
	EXPECT_EQ(9, obj->get_val(0));
	EXPECT_EQ(0, obj->get_val(1));
	EXPECT_EQ(0, obj->get_val(2));

	EXPECT_FALSE(obj_values::ConvertSlots(*obj, layout).changed) << "converted slots are zero: nothing moves twice";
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
	EXPECT_TRUE(obj_values::ConvertSlots(*obj, layout).changed);
	EXPECT_EQ(4, obj->GetValue(EKey::kCurCharges));
}

TEST(ObjValuesLayout, ARetiredTypeDropsSlotsWithNoKey) {
	// A light that was once something else: OLC changed the type and left val0/val1 behind.
	const auto light = std::make_shared<ObjData>(CObjectPrototype(42));
	light->set_val(0, 60);
	light->set_val(1, 999);
	light->set_val(2, 48);
	light->set_type(EObjType::kLightSource);

	const auto result = obj_values::ConvertSlots(*light);
	EXPECT_TRUE(result.changed);
	EXPECT_EQ(48, light->GetValue(EKey::kBurnHours));
	ASSERT_EQ(2u, result.dropped.size());
	EXPECT_EQ(0u, result.dropped[0].slot);
	EXPECT_EQ(60, result.dropped[0].value);
	EXPECT_EQ(1u, result.dropped[1].slot);
	EXPECT_EQ(999, result.dropped[1].value);
	for (size_t i = 0; i < CObjectPrototype::VALS_COUNT; ++i) {
		EXPECT_EQ(0, light->GetRawVal(i)) << "slot " << i;
	}
	EXPECT_FALSE(obj_values::ConvertSlots(*light).changed);
}

TEST(ObjValuesLayout, HandConvertedTypesAreLeftAlone) {
	// Potions still fall back on the raw slots when a spell key is missing.
	const auto potion = std::make_shared<ObjData>(CObjectPrototype(42));
	potion->SetRawVal(3, 7);
	potion->set_type(EObjType::kPotion);
	EXPECT_FALSE(obj_values::ConvertSlots(*potion).changed);
	EXPECT_EQ(7, potion->GetRawVal(3));
}

TEST(ObjValuesLayout, ZeroSlotsSetNoKey) {
	obj_values::TypeLayout layout;
	layout.type = EObjType::kOther;
	layout.keys = {EKey::kCurCharges};
	layout.slots[2] = EKey::kCurCharges;

	const auto obj = MakeObj(EObjType::kOther);
	EXPECT_FALSE(obj_values::ConvertSlots(*obj, layout).changed);
	EXPECT_FALSE(obj->HasValue(EKey::kCurCharges));
}

}  // namespace obj_values_layout_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
