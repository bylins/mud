#pragma once

#include <string>

class CharData;
class ObjData;

namespace auto_bag {
void SetMode(CharData *ch, std::string label);
void Refresh(CharData *ch);
bool IsOpenBagOf(CharData *ch, ObjData *bag);
ObjData *FindOpenBag(CharData *ch, const std::string &name);

// target == nullptr: настройка игрока, "": принудительно в инвентарь.
// Для явно указанной сумки нет подмены назначения при неудаче.
enum class Pickup { kInventory, kStored, kDenied };
Pickup TryPickup(CharData *ch, ObjData *obj, ObjData *corpse, const char *target);
}  // namespace auto_bag
