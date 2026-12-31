/**
\file inventory.h - a part of the Bylins engine.
\brief Inventory mechanic: carrying capacity, stacking, take/put, inventory display.
\details issue.handler-cleaning (Bucket 2): gathers what/how much a character can carry
 (weight + count), object stacking, taking objects into inventory, and the "inventory"
 command's output -- previously scattered across handler.cpp, base_stats and the command.
*/

#ifndef BYLINS_SRC_GAMEPLAY_MECHANICS_INVENTORY_H_
#define BYLINS_SRC_GAMEPLAY_MECHANICS_INVENTORY_H_

#include <memory>
#include <string>
#include <vector>

class CharData;
class ObjData;

// Общий выбор вещей для команд инвентаря.
// Нулевое amount означает, что количество в команде не задано.
struct ItemSelection {
	std::string name;
	int amount = 0;
	int mode = 0;

	bool Parse(CharData *ch, const char *argument, std::string &remains);
	std::vector<std::shared_ptr<ObjData>> Collect(CharData *ch, ObjData *first) const;
	std::vector<std::shared_ptr<ObjData>> CollectInRoom(CharData *ch) const;
};

// Carrying capacity (count and weight).
int CAN_CARRY_N(const CharData *ch);
int CAN_CARRY_W(const CharData *ch);
// Инвентарь забит по числу вещей; бессмертных лимит не касается.
bool IsInventoryFull(const CharData *ch);

// Whether ch may pick up obj (capacity, wear flag, class/named restrictions) -- emits the reason.
bool CanTakeObj(CharData *ch, ObjData *obj);
bool CanTakeIntoBag(CharData *ch, ObjData *obj);
void PreparePlayerPickup(CharData *ch, ObjData *object);

enum class BagFit { kFits, kFull, kNotEmpty, kForbidden };
BagFit CheckBagFit(ObjData *obj, ObjData *bag);

// Put an object into a character's inventory (capacity checks + stacking).
void PlaceObjToInventory(ObjData *object, CharData *ch);
void RemoveObjFromChar(ObjData *object, bool need_log = true);
bool IsObjsStackable(ObjData *obj_one, ObjData *obj_two);
void ArrangeObjs(ObjData *obj, ObjData **list_start);   // stack/arrange in an obj list
void can_carry_obj(CharData *ch, ObjData *obj);

// Render the character's inventory (text + list). The "inventory" command only calls this.
void ShowInventory(CharData *ch);

#endif // BYLINS_SRC_GAMEPLAY_MECHANICS_INVENTORY_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
