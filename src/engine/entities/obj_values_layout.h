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
#include <vector>

namespace obj_values {

struct TypeLayout {
	EObjType type{EObjType::kItemUndefined};
	// Every key an object of this type may carry.
	std::vector<ObjVal::EValueKey> keys;
	// slots[i]: the key old slot val_i became; nullopt -- the slot meant nothing for this type, or its
	// old data is converted by hand (the potion, spell-item and liquid converters in db.cpp).
	std::array<std::optional<ObjVal::EValueKey>, CObjectPrototype::VALS_COUNT> slots{};
	// The type no longer keeps anything in val0..val3: savers stop writing them.
	bool slots_retired{false};
};

// nullptr -- the type carries no keys.
[[nodiscard]] const TypeLayout *FindLayout(EObjType type);
[[nodiscard]] bool IsAllowedKey(EObjType type, ObjVal::EValueKey key);
[[nodiscard]] bool SlotsRetired(EObjType type);

// Moves old slot values into their keys, for the slots the object's type maps. A non-zero raw slot
// always means old data: once converted, the slots of such a type are zero. A key that is already
// there is overwritten -- an instance's own old slot beats the key it got from its prototype.
// Zero slots set no key: a missing key reads as 0. \return true if anything moved.
bool ConvertSlots(CObjectPrototype &obj);
// The same for an explicit layout (tests).
bool ConvertSlots(CObjectPrototype &obj, const TypeLayout &layout);

}  // namespace obj_values

#endif  // BYLINS_OBJ_VALUES_LAYOUT_H

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
