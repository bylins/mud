/**
\file obj_values_layout.h - a part of the Bylins engine.
\brief issue #4489: which named values (ObjVal keys) each object type carries.

Objects used to keep their type-specific data in four raw slots val0..val3, whose meaning depended on
the type. They are moving to named keys (ObjVal). This table is the one place that knows, per type:
- which keys an object of that type may carry -- anything else is pruned (remove_incorrect_keys);
- which old slot became which key -- used only to convert old data (worlds, player items) into keys.

Types that are not in the table carry no keys.
*/

#ifndef BYLINS_OBJ_VALUES_LAYOUT_H
#define BYLINS_OBJ_VALUES_LAYOUT_H

#include "engine/entities/obj_data.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace obj_values {

struct TypeLayout {
	EObjType type{EObjType::kItemUndefined};
	// Every key an object of this type may carry.
	std::vector<ObjVal::EValueKey> keys;
	// slots[i]: the key old slot val_i became; nullopt -- the slot meant nothing for this type, or its
	// old data is converted by hand (the potion, spell-item and liquid converters in db.cpp).
	std::array<std::optional<ObjVal::EValueKey>, CObjectPrototype::VALS_COUNT> slots{};
	// The type no longer keeps anything in val0..val3: savers stop writing them, and ConvertSlots clears
	// a slot with no key (data left from an earlier type the object had before OLC changed it).
	bool slots_retired{false};
	// Old slots are converted by the hand-written converters in db.cpp, which still fall back on the
	// raw slots: ConvertSlots leaves such a type alone.
	bool converted_by_hand{false};
};

struct DroppedSlot {
	size_t slot;
	int value;
};

struct SlotConversion {
	bool changed{false};
	// Slots of a retired type that had no key and still held something; they are cleared.
	std::vector<DroppedSlot> dropped;
};

// SlotKey (the key a slot moved to) is declared in obj_data.h: get_val/set_val use it.

// The key named NAME as it is written in files, zones and scripts ("DICE_COUNT"); the case of the
// letters does not matter. nullopt -- no such key.
[[nodiscard]] std::optional<ObjVal::EValueKey> KeyFromName(std::string_view name);
// The name of KEY as it is written in files, zones and scripts.
[[nodiscard]] std::string KeyName(ObjVal::EValueKey key);

// nullptr -- the type carries no keys.
[[nodiscard]] const TypeLayout *FindLayout(EObjType type);
[[nodiscard]] bool IsAllowedKey(EObjType type, ObjVal::EValueKey key);
[[nodiscard]] bool SlotsRetired(EObjType type);

// Moves old slot values into their keys, for the slots the object's type maps. A non-zero raw slot
// always means old data: once converted, the slots of such a type are zero. A key that is already
// there is overwritten -- an instance's own old slot beats the key it got from its prototype.
// Zero slots set no key: a missing key reads as 0. A retired type's slots with no key are cleared.
// Run it after the hand-written converters: food's val3 (poison) is split by ConvertDrinkPoisonField.
// A magic ingredient's val0 is split here into INGREDIENT_DELAY and INGREDIENT_LEVEL; bits above the
// level are reported as dropped.
SlotConversion ConvertSlots(CObjectPrototype &obj);
// The same for an explicit layout (tests).
SlotConversion ConvertSlots(CObjectPrototype &obj, const TypeLayout &layout);

}  // namespace obj_values

#endif  // BYLINS_OBJ_VALUES_LAYOUT_H

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
