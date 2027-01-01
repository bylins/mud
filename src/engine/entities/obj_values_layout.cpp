/**
\file obj_values_layout.cpp - a part of the Bylins engine.
\brief issue #4489: which named values (ObjVal keys) each object type carries.
*/

#include "engine/entities/obj_values_layout.h"

#include "utils/utils_parse.h"

#include <algorithm>
#include <cctype>
#include <mutex>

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

using Slots = std::array<std::optional<EKey>, kOldSlotCount>;

std::vector<TypeLayout> BuildLayouts() {
	std::vector<TypeLayout> layouts;
	auto add = [&layouts](EObjType type, const std::vector<EKey> &keys, const Slots &slots) {
		TypeLayout layout;
		layout.type = type;
		layout.keys = keys;
		layout.slots = slots;
		layouts.push_back(std::move(layout));
	};
	// Potions and spell items have their old slots split by hand (ConvertOldSlots), so none is mapped.
	add(EObjType::kPotion, kDrinkKeys, {});
	add(EObjType::kScroll, kSpellItemKeys, {});
	add(EObjType::kWand, kSpellItemKeys, {});
	add(EObjType::kStaff, kSpellItemKeys, {});

	// A drink container and a fountain: the liquid core. val3 (poison, freshness) is split by hand.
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
	// Food's val3 (poison, freshness) is split by hand.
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
	// The rune and its kin. val0 packed two values, the use delay and the minimum level: it is split by
	// hand, so the slot itself maps to no key.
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

// An array indexed by type.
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
	if (index >= kTypeCount || slot >= kOldSlotCount) {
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

OldSlots PrototypeSlots(const int val0, const int val1, const int val2, const int val3) {
	OldSlots slots;
	const std::array<int, kOldSlotCount> given = {val0, val1, val2, val3};
	for (size_t slot = 0; slot < kOldSlotCount; ++slot) {
		if (given[slot] != 0) {
			slots[slot] = given[slot];
		}
	}
	return slots;
}

namespace {

// A magic ingredient's val0: bits 0-7 the delay between uses in seconds, bits 8-13 the minimum level.
// Bits above meant nothing to its use; they are reported like any other leftover.
constexpr int kIngredientDelayMask = 0xFF;
constexpr int kIngredientLevelShift = 8;
constexpr int kIngredientLevelMask = 0x3F;

// Sets KEY to VALUE, or removes it for a 0: a missing key reads as 0.
void SetOrRemove(CObjectPrototype &obj, const EKey key, const int value) {
	if (value == 0) {
		obj.RemoveValue(key);
	} else {
		obj.SetValue(key, value);
	}
}

// Takes slot SLOT out of SLOTS: what is left there at the end is dropped.
std::optional<int> Take(OldSlots &slots, const size_t slot) {
	const auto value = slots[slot];
	slots[slot].reset();
	return value;
}

void SplitIngredientDelayAndLevel(CObjectPrototype &obj, OldSlots &slots, SlotConversion &result) {
	const auto packed = Take(slots, 0);
	if (!packed) {
		return;
	}
	SetOrRemove(obj, EKey::kIngredientDelay, *packed & kIngredientDelayMask);
	SetOrRemove(obj, EKey::kIngredientLevel, (*packed >> kIngredientLevelShift) & kIngredientLevelMask);
	const int used_bits = kIngredientDelayMask | (kIngredientLevelMask << kIngredientLevelShift);
	if (const int rest = *packed & ~used_bits) {
		result.dropped.push_back({0, rest});
	}
	result.changed = true;
}

// Food's and a drink's val3: 1 was poison, more a freshness countdown.
void SplitPoison(CObjectPrototype &obj, OldSlots &slots, SlotConversion &result) {
	if (!slots[3] || *slots[3] < 0) {
		return;
	}
	const int value = *Take(slots, 3);
	if (value == 1) {
		obj.SetValue(EKey::kLiquidPoison, 1);
	} else if (value > 1) {
		obj.SetValue(EKey::kLiquidTimer, value);
	} else {
		// An item's own 0 against its prototype's poison: it is not poisoned.
		obj.RemoveValue(EKey::kLiquidPoison);
		obj.RemoveValue(EKey::kLiquidTimer);
	}
	result.changed = true;
}

// A spell number or a charge count is any positive value; -1 and 0 meant none. The spell registry is not
// filled yet when the world loads, so a spell is not checked: an unknown one is ignored at cast.
void SetPositive(CObjectPrototype &obj, const EKey key, const std::optional<int> value, SlotConversion &result) {
	if (value && *value > 0) {
		obj.SetValue(key, *value);
		result.changed = true;
	}
}

bool HasAnyKey(const CObjectPrototype &obj, const std::vector<EKey> &keys) {
	return std::any_of(keys.begin(), keys.end(), [&obj](const EKey key) { return obj.HasValue(key); });
}

// val1..val3 were the three spells. Before brewing kept its potency in a key, it overwrote val3, so an
// item whose val3 differs from its prototype's 3rd spell was brewed (its 3rd spell was lost then).
// Val0 of a potion, scroll, wand and staff was the item's level, which no code read: it is taken without a
// report, as a field the type had, not a leftover of another type.
void TakeLevel(OldSlots &slots, SlotConversion &result) {
	if (Take(slots, 0).value_or(0) != 0) {
		result.changed = true;
	}
}

// An item whose keys are already there (a zone saved by a build that wrote both) keeps them; its slots
// repeat them and are taken without a report.
void TakeAll(OldSlots &slots, SlotConversion &result) {
	for (size_t slot = 0; slot < kOldSlotCount; ++slot) {
		if (Take(slots, slot).value_or(0) != 0) {
			result.changed = true;
		}
	}
}

void SplitPotion(CObjectPrototype &obj, OldSlots &slots, const CObjectPrototype *proto, SlotConversion &result) {
	TakeLevel(slots, result);
	if (HasAnyKey(obj, {EKey::kSpell1Num, EKey::kSpell2Num, EKey::kSpell3Num, EKey::kPotionPotency})) {
		TakeAll(slots, result);
		return;
	}
	SetPositive(obj, EKey::kSpell1Num, Take(slots, 1), result);
	SetPositive(obj, EKey::kSpell2Num, Take(slots, 2), result);
	const auto third = Take(slots, 3);
	if (third && *third > 0 && proto && *third != proto->GetValue(EKey::kSpell3Num)) {
		obj.SetValue(EKey::kPotionPotency, *third);
		result.changed = true;
	} else {
		SetPositive(obj, EKey::kSpell3Num, third, result);
	}
}

// A scroll: val1..val3 the spells. A wand or staff: val1 the most charges, val2 the charges left, val3
// the spell.
void SplitSpellItem(CObjectPrototype &obj, OldSlots &slots, SlotConversion &result) {
	TakeLevel(slots, result);
	if (HasAnyKey(obj, {EKey::kSpell1Num, EKey::kSpell2Num, EKey::kSpell3Num, EKey::kMaxCharges,
						EKey::kMakerSkill})) {
		TakeAll(slots, result);
		return;
	}
	if (obj.get_type() == EObjType::kScroll) {
		SetPositive(obj, EKey::kSpell1Num, Take(slots, 1), result);
		SetPositive(obj, EKey::kSpell2Num, Take(slots, 2), result);
		SetPositive(obj, EKey::kSpell3Num, Take(slots, 3), result);
	} else {
		SetPositive(obj, EKey::kMaxCharges, Take(slots, 1), result);
		SetPositive(obj, EKey::kCurCharges, Take(slots, 2), result);
		SetPositive(obj, EKey::kSpell1Num, Take(slots, 3), result);
	}
}

std::mutex &LoadedConversionsMutex() {
	static std::mutex mutex;
	return mutex;
}

std::vector<std::pair<ObjVnum, SlotConversion>> &LoadedConversions() {
	static std::vector<std::pair<ObjVnum, SlotConversion>> conversions;
	return conversions;
}

}  // namespace

SlotConversion ConvertOldSlots(CObjectPrototype &obj, const OldSlots &slots, const CObjectPrototype *proto) {
	SlotConversion result;
	OldSlots rest = slots;
	switch (obj.get_type()) {
		case EObjType::kPotion:
			SplitPotion(obj, rest, proto, result);
			break;
		case EObjType::kScroll:
		case EObjType::kWand:
		case EObjType::kStaff:
			SplitSpellItem(obj, rest, result);
			break;
		case EObjType::kFood:
		case EObjType::kLiquidContainer:
		case EObjType::kFountain:
			SplitPoison(obj, rest, result);
			break;
		case EObjType::kMagicIngredient:
			SplitIngredientDelayAndLevel(obj, rest, result);
			break;
		default:
			break;
	}
	const auto *layout = FindLayout(obj.get_type());
	for (size_t slot = 0; slot < kOldSlotCount; ++slot) {
		if (!rest[slot]) {
			continue;
		}
		const int value = *rest[slot];
		if (layout && layout->slots[slot]) {
			SetOrRemove(obj, *layout->slots[slot], value);
			result.changed = true;
		} else if (value != 0) {
			result.dropped.push_back({slot, value});
			result.changed = true;
		}
	}
	return result;
}

OldSlots OldSlotsOf(const CObjectPrototype &proto) {
	OldSlots slots = {0, 0, 0, 0};
	const auto value = [&proto](const EKey key) { return proto.GetValue(key); };
	switch (proto.get_type()) {
		case EObjType::kPotion:
		case EObjType::kScroll:
			slots = {0, value(EKey::kSpell1Num), value(EKey::kSpell2Num), value(EKey::kSpell3Num)};
			break;
		case EObjType::kWand:
		case EObjType::kStaff:
			slots = {0, value(EKey::kMaxCharges), value(EKey::kCurCharges), value(EKey::kSpell1Num)};
			break;
		case EObjType::kFood:
		case EObjType::kLiquidContainer:
		case EObjType::kFountain:
			slots[3] = value(EKey::kLiquidPoison) ? 1 : value(EKey::kLiquidTimer);
			break;
		case EObjType::kMagicIngredient:
			slots[0] = value(EKey::kIngredientDelay) | (value(EKey::kIngredientLevel) << kIngredientLevelShift);
			break;
		default:
			break;
	}
	if (const auto *layout = FindLayout(proto.get_type())) {
		for (size_t slot = 0; slot < kOldSlotCount; ++slot) {
			if (layout->slots[slot]) {
				slots[slot] = value(*layout->slots[slot]);
			}
		}
	}
	return slots;
}

OldSlots ItemOldSlots(const CObjectPrototype &obj) {
	if (!WorldHasOldSlots(obj.get_type())) {
		return {};
	}
	auto result = OldSlotsOf(obj);
	if (obj.get_type() == EObjType::kFood) {
		result[3].reset();
	} else if (obj.get_type() == EObjType::kContainer) {
		if (obj.HasValue(EKey::kCorpse)) {
			result[2] = obj.GetValue(EKey::kCorpseMobVnum);
			result[3] = obj.GetValue(EKey::kCorpse);
		} else if (const auto owner = obj.FindValue(EKey::kPurseOwner)) {
			result[3] = *owner;
		}
	} else if (obj.get_type() == EObjType::kMagicComponent) {
		if (const auto mob = obj.FindValue(EKey::kComponentMobVnum)) {
			result[3] = *mob;
		}
	}
	return result;
}

bool WorldHasOldSlots(const EObjType type) {
	switch (type) {
		case EObjType::kPotion:
		case EObjType::kScroll:
		case EObjType::kWand:
		case EObjType::kStaff:
		case EObjType::kLiquidContainer:
		case EObjType::kFountain:
			return false;
		default:
			return true;
	}
}

bool RepeatsKeys(const CObjectPrototype &obj, const std::array<int, kOldSlotCount> &values) {
	const auto slots = ItemOldSlots(obj);
	for (size_t slot = 0; slot < kOldSlotCount; ++slot) {
		if (slots[slot].value_or(0) != values[slot]) {
			return false;
		}
	}
	return true;
}

void RestoreSlotKeys(CObjectPrototype &obj, const CObjectPrototype &proto) {
	const auto *layout = FindLayout(obj.get_type());
	if (!layout) {
		return;
	}
	for (const auto key : layout->keys) {
		if (to_underlying(key) < to_underlying(kFirstSlotKey) || obj.HasValue(key)) {
			continue;
		}
		if (const auto value = proto.FindValue(key)) {
			obj.SetValue(key, *value);
		}
	}
}

void FitLiquidWeight(CObjectPrototype &obj) {
	if (obj.get_type() != EObjType::kLiquidContainer && obj.get_type() != EObjType::kFountain) {
		return;
	}
	const int current = obj.GetValue(EKey::kLiquidCurrent);
	if (obj.get_weight() < current) {
		obj.set_weight(current + 5);
	}
}

void NoteLoadedConversion(const ObjVnum vnum, SlotConversion conversion) {
	if (!conversion.changed) {
		return;
	}
	const std::lock_guard<std::mutex> lock(LoadedConversionsMutex());
	LoadedConversions().emplace_back(vnum, std::move(conversion));
}

std::vector<std::pair<ObjVnum, SlotConversion>> TakeLoadedConversions() {
	const std::lock_guard<std::mutex> lock(LoadedConversionsMutex());
	std::vector<std::pair<ObjVnum, SlotConversion>> taken;
	taken.swap(LoadedConversions());
	return taken;
}

}  // namespace obj_values

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
