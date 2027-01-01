#pragma once

#include <list>
#include <memory>
#include <string>

class CharData;
class ObjData;

namespace msdp {
enum class RoomEvent { kEnter, kLeave, kCombatStart, kCombatEnd };
void NotifyRoom(RoomEvent event, CharData *actor, CharData *target = nullptr);

// Сообщаем результат осмотра после проверки прав игрока.
enum class Inspection { kOpen, kClosed, kDenied, kMissing, kNotContainer, kDrink };
void NotifyContainer(CharData *viewer, ObjData *container, Inspection status, const std::string &detail = {});
void NotifyDepot(CharData *viewer, ObjData *container, const std::list<std::shared_ptr<ObjData>> &contents);
}  // namespace msdp
