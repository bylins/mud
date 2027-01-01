#pragma once

#include <memory>
#include <string>

class CharData;
class ObjData;

namespace auto_bag {
void SetMode(CharData *ch, std::string label);
void Refresh(CharData *ch);
bool IsBag(ObjData *obj);
bool IsOpenBagOf(CharData *ch, ObjData *bag);
ObjData *FindOpenBag(CharData *ch, const std::string &name);

// Вариант без предлога сохраняет исходную команду. Ошибка с явно указанной
// сумкой никогда не должна приводить к работе с инвентарём.
enum class Direction { kFrom, kInto };
struct BagArgument {
	std::shared_ptr<ObjData> bag;
	std::string args;

	bool Parse(CharData *ch, const char *argument, Direction direction, size_t max_words = 1);
};

void ReportBatch(CharData *ch, const char *action, std::size_t selected, int done, int full = 0);

// target == nullptr: настройка игрока, "": принудительно в инвентарь.
// Для явно указанной сумки нет подмены назначения при неудаче.
enum class Pickup { kInventory, kStored, kDenied };
Pickup TryPickup(CharData *ch, ObjData *obj, ObjData *corpse, const char *target);
}  // namespace auto_bag
