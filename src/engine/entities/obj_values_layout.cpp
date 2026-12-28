/**
\file obj_values_layout.cpp - a part of the Bylins engine.
\brief issue #4489: which named values (ObjVal keys) each object type carries.
*/

#include "engine/entities/obj_values_layout.h"

#include <algorithm>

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

std::vector<TypeLayout> BuildLayouts() {
	std::vector<TypeLayout> layouts;
	auto add = [&layouts](EObjType type, const std::vector<EKey> &keys, bool slots_retired) {
		TypeLayout layout;
		layout.type = type;
		layout.keys = keys;
		layout.slots_retired = slots_retired;
		layouts.push_back(std::move(layout));
	};
	add(EObjType::kPotion, kDrinkKeys, true);
	add(EObjType::kLiquidContainer, kDrinkKeys, true);
	add(EObjType::kFountain, kDrinkKeys, true);
	add(EObjType::kScroll, kSpellItemKeys, true);
	add(EObjType::kWand, kSpellItemKeys, true);
	add(EObjType::kStaff, kSpellItemKeys, true);
	// Food's poison and freshness moved out of val3; val0 (fullness) is still a slot.
	add(EObjType::kFood, {EKey::kLiquidTimer, EKey::kLiquidPoison}, false);
	return layouts;
}

const std::vector<TypeLayout> &Layouts() {
	static const std::vector<TypeLayout> layouts = BuildLayouts();
	return layouts;
}

}  // namespace

const TypeLayout *FindLayout(const EObjType type) {
	for (const auto &layout : Layouts()) {
		if (layout.type == type) {
			return &layout;
		}
	}
	return nullptr;
}

bool IsAllowedKey(const EObjType type, const ObjVal::EValueKey key) {
	const auto *layout = FindLayout(type);
	return layout && std::find(layout->keys.begin(), layout->keys.end(), key) != layout->keys.end();
}

bool SlotsRetired(const EObjType type) {
	const auto *layout = FindLayout(type);
	return layout && layout->slots_retired;
}

bool ConvertSlots(CObjectPrototype &obj, const TypeLayout &layout) {
	bool moved = false;
	for (size_t slot = 0; slot < layout.slots.size(); ++slot) {
		if (!layout.slots[slot]) {
			continue;
		}
		const int value = obj.GetRawVal(slot);
		if (value != 0) {
			obj.SetValue(*layout.slots[slot], value);
			obj.SetRawVal(slot, 0);
			moved = true;
		}
	}
	return moved;
}

bool ConvertSlots(CObjectPrototype &obj) {
	const auto *layout = FindLayout(obj.get_type());
	return layout && ConvertSlots(obj, *layout);
}

}  // namespace obj_values

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
