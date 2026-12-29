/**
\file obj_values_layout.cpp - a part of the Bylins engine.
\brief issue #4489: which named values (ObjVal keys) each object type carries.
*/

#include "engine/entities/obj_values_layout.h"

#include "utils/utils_parse.h"

#include <algorithm>
#include <cctype>

namespace obj_values {

namespace {

using EKey = ObjVal::EValueKey;

// A potion and anything a potion can be poured into: the spell payload, the maker's competence, the
// liquid core and its freshness. The retired per-spell levels stay so old potion saves still load.
const std::vector<EKey> kDrinkKeys = {
	EKey::kSpell1Num, EKey::kPotionSpell1Lvl,
	EKey::kSpell2Num, EKey::kPotionSpell2Lvl,
	EKey::kSpell3Num, EKey::kPotionSpell3Lvl,
	EKey::kPotionProtoVnum, EKey::kPotionPotency, EKey::kPotionBrewRoll,
	EKey::kMakerSkill, EKey::kMakerStat,
	EKey::kLiquidTimer, EKey::kLiquidPoison,
	EKey::kLiquidCapacity, EKey::kLiquidCurrent, EKey::kLiquidType,
};

// A scroll, wand or staff: the spells, the maker's competence and the charges.
const std::vector<EKey> kSpellItemKeys = {
	EKey::kSpell1Num, EKey::kSpell2Num, EKey::kSpell3Num,
	EKey::kMakerSkill, EKey::kMakerStat,
	EKey::kMaxCharges, EKey::kCurCharges,
};

using Slots = std::array<std::optional<EKey>, CObjectPrototype::VALS_COUNT>;

std::vector<TypeLayout> BuildLayouts() {
	std::vector<TypeLayout> layouts;
	auto add = [&layouts](EObjType type, const std::vector<EKey> &keys, const Slots &slots) {
		TypeLayout layout;
		layout.type = type;
		layout.keys = keys;
		layout.slots = slots;
		layout.slots_retired = true;
		layouts.push_back(std::move(layout));
	};
	// Potions and spell items convert their old slots by hand (db.cpp), so their slots aren't mapped.
	auto add_by_hand = [&add, &layouts](EObjType type, const std::vector<EKey> &keys) {
		add(type, keys, {});
		layouts.back().converted_by_hand = true;
	};
	add_by_hand(EObjType::kPotion, kDrinkKeys);
	add_by_hand(EObjType::kScroll, kSpellItemKeys);
	add_by_hand(EObjType::kWand, kSpellItemKeys);
	add_by_hand(EObjType::kStaff, kSpellItemKeys);

	// A drink container and a fountain: the liquid core. val3 (poison, freshness) is split by
	// ConvertDrinkPoisonField (db.cpp) before ConvertSlots, as for food.
	for (const auto type : {EObjType::kLiquidContainer, EObjType::kFountain}) {
		add(type, kDrinkKeys, {EKey::kLiquidCapacity, EKey::kLiquidCurrent, EKey::kLiquidType});
	}

	// The simple types. A slot not named here meant nothing for its type.
	add(EObjType::kLightSource, {EKey::kBurnHours}, {std::nullopt, std::nullopt, EKey::kBurnHours});
	add(EObjType::kMoney, {EKey::kMoneyAmount, EKey::kCurrency}, {EKey::kMoneyAmount, EKey::kCurrency});
	add(EObjType::kBandage, {EKey::kBandageHeal}, {EKey::kBandageHeal});
	add(EObjType::kEnchant, {EKey::kEnchantWeight}, {EKey::kEnchantWeight});
	// A note's val0 (language) and a trap's val0/val1 (spell, hit points) were never used.
	add(EObjType::kNote, {}, {});
	add(EObjType::kTrap, {}, {});
	// Food's val3 (poison, freshness) is split by ConvertDrinkPoisonField (db.cpp) before ConvertSlots.
	add(EObjType::kFood, {EKey::kFoodFullness, EKey::kLiquidTimer, EKey::kLiquidPoison}, {EKey::kFoodFullness});
	const std::vector<EKey> arrow_keys = {EKey::kSpell1Num, EKey::kArrowCapacity, EKey::kArrowCount, EKey::kArrowCharges};
	const Slots arrow_slots = {EKey::kSpell1Num, EKey::kArrowCapacity, EKey::kArrowCount, EKey::kArrowCharges};
	add(EObjType::kMagicContaner, arrow_keys, arrow_slots);
	add(EObjType::kMagicArrow, arrow_keys, arrow_slots);

	// A weapon's val0 was never used.
	add(EObjType::kWeapon, {EKey::kDiceCount, EKey::kDiceSides, EKey::kAttackType},
		{std::nullopt, EKey::kDiceCount, EKey::kDiceSides, EKey::kAttackType});
	// Armour's val2/val3 were never used (random charmice armour wrote val2 by mistake).
	for (const auto type : {EObjType::kArmor, EObjType::kLightArmor, EObjType::kMediumArmor, EObjType::kHeavyArmor}) {
		add(type, {EKey::kArmorClass, EKey::kArmour}, {EKey::kArmorClass, EKey::kArmour});
	}
	// A container's val2/val3 were also a corpse's mob and mark, and a purse's owner. Old data is a key
	// and a lock: no world container is a corpse, and item files are sorted out on reading (obj_save).
	add(EObjType::kContainer,
		{EKey::kCarryWeight, EKey::kContainerFlags, EKey::kKeyVnum, EKey::kLockDifficulty,
		 EKey::kCorpse, EKey::kCorpseMobVnum, EKey::kPurseOwner},
		{EKey::kCarryWeight, EKey::kContainerFlags, EKey::kKeyVnum, EKey::kLockDifficulty});
	const std::vector<EKey> book_keys = {EKey::kBookKind, EKey::kBookContent, EKey::kBookLevel, EKey::kBookSkillCap};
	add(EObjType::kBook, book_keys, {EKey::kBookKind, EKey::kBookContent, EKey::kBookLevel, EKey::kBookSkillCap});
	// The rune and its kin. val0 packed two values, the use delay and the minimum level: ConvertSlots
	// splits it (SplitIngredientDelayAndLevel), so the slot itself maps to no key.
	add(EObjType::kMagicIngredient,
		{EKey::kIngredientDelay, EKey::kIngredientLevel, EKey::kIngredientProto, EKey::kIngredientUses,
		 EKey::kIngredientLastUse},
		{std::nullopt, EKey::kIngredientProto, EKey::kIngredientUses, EKey::kIngredientLastUse});
	// The im ingredient. val3 is the class on a prototype; an instance keeps the class and gets its
	// source mob in a key of its own (load_ingredient, and obj_save for old item files).
	add(EObjType::kMagicComponent,
		{EKey::kComponentPower, EKey::kComponentType, EKey::kComponentClass, EKey::kComponentMobVnum},
		{std::nullopt, EKey::kComponentPower, EKey::kComponentType, EKey::kComponentClass});
	add(EObjType::kCraftMaterial,
		{EKey::kCraftLevel, EKey::kIngredientProto, EKey::kCraftStrength, EKey::kCraftGrade},
		{EKey::kCraftLevel, EKey::kIngredientProto, EKey::kCraftStrength, EKey::kCraftGrade});
	return layouts;
}

const std::vector<TypeLayout> &Layouts() {
	static const std::vector<TypeLayout> layouts = BuildLayouts();
	return layouts;
}

// get_val/set_val ask this on every call, so it is an array indexed by type.
constexpr size_t kTypeCount = EObjType::kCraftMaterial2 + 1;

const std::array<Slots, kTypeCount> &SlotKeys() {
	static const auto slot_keys = [] {
		std::array<Slots, kTypeCount> result{};
		for (const auto &layout : Layouts()) {
			result[layout.type] = layout.slots;
		}
		return result;
	}();
	return slot_keys;
}

}  // namespace

std::optional<ObjVal::EValueKey> SlotKey(const EObjType type, const size_t slot) {
	const auto index = static_cast<size_t>(type);
	if (index >= kTypeCount || slot >= CObjectPrototype::VALS_COUNT) {
		return std::nullopt;
	}
	return SlotKeys()[index][slot];
}

const TypeLayout *FindLayout(const EObjType type) {
	for (const auto &layout : Layouts()) {
		if (layout.type == type) {
			return &layout;
		}
	}
	return nullptr;
}

std::optional<ObjVal::EValueKey> KeyFromName(std::string_view name) {
	std::string upper(name);
	std::transform(upper.begin(), upper.end(), upper.begin(),
		[](unsigned char c) { return static_cast<char>(std::toupper(c)); });
	const int key = text_id::ToNum(text_id::kObjVals, upper);
	if (key < 0) {
		return std::nullopt;
	}
	return static_cast<ObjVal::EValueKey>(key);
}

std::string KeyName(const ObjVal::EValueKey key) {
	return text_id::ToStr(text_id::kObjVals, to_underlying(key));
}

bool IsAllowedKey(const EObjType type, const ObjVal::EValueKey key) {
	const auto *layout = FindLayout(type);
	return layout && std::find(layout->keys.begin(), layout->keys.end(), key) != layout->keys.end();
}

bool SlotsRetired(const EObjType type) {
	const auto *layout = FindLayout(type);
	return layout && layout->slots_retired;
}

namespace {

// A magic ingredient's val0: bits 0-7 the delay between uses in seconds, bits 8-13 the minimum level.
// Bits above meant nothing to its use; they are reported like any other leftover.
constexpr int kIngredientDelayMask = 0xFF;
constexpr int kIngredientLevelShift = 8;
constexpr int kIngredientLevelMask = 0x3F;

void SplitIngredientDelayAndLevel(CObjectPrototype &obj, SlotConversion &result) {
	const int packed = obj.GetRawVal(0);
	if (packed == 0) {
		return;
	}
	if (const int delay = packed & kIngredientDelayMask) {
		obj.SetValue(ObjVal::EValueKey::kIngredientDelay, delay);
	}
	if (const int level = (packed >> kIngredientLevelShift) & kIngredientLevelMask) {
		obj.SetValue(ObjVal::EValueKey::kIngredientLevel, level);
	}
	const int used_bits = kIngredientDelayMask | (kIngredientLevelMask << kIngredientLevelShift);
	if (const int rest = packed & ~used_bits) {
		result.dropped.push_back({0, rest});
	}
	obj.SetRawVal(0, 0);
	result.changed = true;
}

}  // namespace

SlotConversion ConvertSlots(CObjectPrototype &obj, const TypeLayout &layout) {
	SlotConversion result;
	if (layout.converted_by_hand) {
		return result;
	}
	if (layout.type == EObjType::kMagicIngredient) {
		SplitIngredientDelayAndLevel(obj, result);
	}
	for (size_t slot = 0; slot < layout.slots.size(); ++slot) {
		const int value = obj.GetRawVal(slot);
		if (value == 0) {
			continue;
		}
		if (layout.slots[slot]) {
			obj.SetValue(*layout.slots[slot], value);
		} else if (layout.slots_retired) {
			result.dropped.push_back({slot, value});
		} else {
			continue;
		}
		obj.SetRawVal(slot, 0);
		result.changed = true;
	}
	return result;
}

SlotConversion ConvertSlots(CObjectPrototype &obj) {
	const auto *layout = FindLayout(obj.get_type());
	return layout ? ConvertSlots(obj, *layout) : SlotConversion{};
}

}  // namespace obj_values

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
