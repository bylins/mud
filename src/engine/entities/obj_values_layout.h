/**
\file obj_values_layout.h - a part of the Bylins engine.
\brief issue #4489: which named values (ObjVal keys) each object type carries.

Objects used to keep their type-specific data in four raw slots val0..val3, whose meaning depended on
the type. They keep it in named keys (ObjVal) now. This table is the one place that knows, per type:
- which keys an object of that type may carry -- anything else is pruned (remove_incorrect_keys);
- which old slot became which key -- used only to convert old data (worlds, player items) into keys.

Types that are not in the table carry no keys; whatever their old slots held is dropped.
*/

#ifndef BYLINS_OBJ_VALUES_LAYOUT_H
#define BYLINS_OBJ_VALUES_LAYOUT_H

#include "engine/entities/obj_data.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace obj_values {

// The number of old slots, val0..val3.
constexpr size_t kOldSlotCount = 4;

struct TypeLayout {
	EObjType type{EObjType::kItemUndefined};
	// Every key an object of this type may carry.
	std::vector<ObjVal::EValueKey> keys;
	// slots[i]: the key old slot val_i became; nullopt -- the slot meant nothing for this type, or its
	// old data is split by hand in ConvertOldSlots (potions, spell items, poison, a rune's val0).
	std::array<std::optional<ObjVal::EValueKey>, kOldSlotCount> slots{};
};

// Old slots val0..val3 as an old world or item file gives them. nullopt -- the file did not give the
// slot, and the keys the object already has stay as they are.
using OldSlots = std::array<std::optional<int>, kOldSlotCount>;

struct DroppedSlot {
	size_t slot;
	int value;
};

struct SlotConversion {
	bool changed{false};
	// Slots that meant nothing for the object's type and still held something; they are dropped.
	std::vector<DroppedSlot> dropped;
};

// The key old slot SLOT of TYPE became; nullopt -- the slot meant nothing, or it is split by hand.
[[nodiscard]] std::optional<ObjVal::EValueKey> SlotKey(EObjType type, size_t slot);

// The key named NAME as it is written in files, zones and scripts ("DICE_COUNT"); the case of the
// letters does not matter. nullopt -- no such key.
[[nodiscard]] std::optional<ObjVal::EValueKey> KeyFromName(std::string_view name);
// The name of KEY as it is written in files, zones and scripts.
[[nodiscard]] std::string KeyName(ObjVal::EValueKey key);

// nullptr -- the type carries no keys.
[[nodiscard]] const TypeLayout *FindLayout(EObjType type);
[[nodiscard]] bool IsAllowedKey(EObjType type, ObjVal::EValueKey key);

// The slot list of a world prototype (YAML values:, SQLite value0..3, the legacy fifth line): its zeros
// give nothing, so keys set by extra_values or V lines stay.
[[nodiscard]] OldSlots PrototypeSlots(int val0, int val1, int val2, int val3);

// Moves old slot values into keys by the object's type, so set its type first. A given slot overwrites
// the key it maps to -- an item's own old slot beats the key it got from its prototype -- and a given 0
// removes it: an item file wrote a slot only when it differed from the prototype's. Split by hand:
// - a potion's spells (val1..val3; an item whose val3 differs from PROTO's 3rd spell was brewed and
//   val3 is its potency) and a scroll's, wand's or staff's spells and charges. Their val0 was the
//   item's level, which nothing read: it is taken unreported. An object that already has such keys
//   was converted before; its slots repeat them and are taken unreported too;
// - val3 of food and drinks: 1 poison, more a freshness timer;
// - a magic ingredient's val0: bits 0-7 the delay, bits 8-13 the minimum level; bits above are dropped.
// A slot that means nothing for the type, or a type with no layout, is dropped if it held anything.
// PROTO -- the item's prototype, nullptr for a prototype.
SlotConversion ConvertOldSlots(CObjectPrototype &obj, const OldSlots &slots, const CObjectPrototype *proto);
// The old slots PROTO had, made back from its keys (0 for a slot with no key): an old item record of
// another type than its prototype's left out the slots equal to the prototype's.
[[nodiscard]] OldSlots OldSlotsOf(const CObjectPrototype &proto);

// A way back to the engine before #4489 (until the old format is dropped). Next to the keys the
// engine also writes the old slots made from them, and the old engine reads those. The readers here
// skip such a copy: it only repeats the keys.
//
// The old slots of OBJ as the engine before #4489 kept them. Besides OldSlotsOf it knows the keys only
// an item has: a corpse's mob and mark, a purse's owner, an im ingredient's source mob. nullopt -- that
// engine had the slot in a key too, and a non-zero slot there would be migrated over the key: all four
// of a potion, scroll, wand, staff, drink container or fountain, and food's val3 (poison, freshness).
// An item record leaves such a slot out; a world writes 0.
[[nodiscard]] OldSlots ItemOldSlots(const CObjectPrototype &obj);
// Whether a world writes the values: list of TYPE. The engine before #4489 wrote none for the types it
// kept wholly in keys: potions, scrolls, wands, staves, drink containers and fountains.
[[nodiscard]] bool WorldHasOldSlots(EObjType type);
// Whether VALUES (val0..val3 as a world file gives them) are only the copy made from OBJ's keys, so
// there is nothing to convert. Call it once OBJ has its type and its extra_values or V lines.
[[nodiscard]] bool RepeatsKeys(const CObjectPrototype &obj, const std::array<int, kOldSlotCount> &values);

// The first key made from the old slots; the keys before it existed before #4489.
constexpr ObjVal::EValueKey kFirstSlotKey = ObjVal::EValueKey::kBurnHours;
// An item record from before #4489 kept its slots in ValN and only the older keys in its Vals block,
// and reading the block cleared the rest. Gives OBJ back the keys from kFirstSlotKey on that its type
// carries and PROTO has; the ValN of the record are converted after this and override them.
void RestoreSlotKeys(CObjectPrototype &obj, const CObjectPrototype &proto);

// A drink container or a fountain must weigh more than it holds: a lighter one gets the weight of its
// contents + 5. Call it once the values are all set, after the old slots are converted.
void FitLiquidWeight(CObjectPrototype &obj);

// The world loaders parse in parallel, and the conversions they did are logged and their zones queued
// for saving later, at boot (ConvertObjValues). Safe to call from any thread.
void NoteLoadedConversion(ObjVnum vnum, SlotConversion conversion);
// The conversions noted since the last call, in no particular order.
[[nodiscard]] std::vector<std::pair<ObjVnum, SlotConversion>> TakeLoadedConversions();

}  // namespace obj_values

#endif  // BYLINS_OBJ_VALUES_LAYOUT_H

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
