#pragma once

#include <list>
#include <memory>
#include <string>

class CharData;
class ObjData;

namespace msdp {
enum class Category { kPlain, kRoom, kSpeech, kTell, kCombat, kPayment, kReward };

// Вызываем после проверок адресата и подстановок имён. Без подписки сохраняем обычный вывод.
void SendGame(const CharData *recipient, Category category, const char *text, CharData *source = nullptr);
inline void SendGame(const CharData *recipient, Category category, const std::string &text, CharData *source = nullptr) {
	SendGame(recipient, category, text.c_str(), source);
}

enum class RoomEvent { kEnter, kLeave, kCombatStart, kCombatEnd };
void NotifyRoom(RoomEvent event, CharData *actor, CharData *target = nullptr);

// Called by the inspection paths only after the corresponding access checks.
enum class Inspection { kOpen, kClosed, kDenied, kMissing, kNotContainer, kDrink };
void NotifyContainer(CharData *viewer, ObjData *container, Inspection status, const std::string &detail = {});
void NotifyDepot(CharData *viewer, ObjData *container, const std::list<std::shared_ptr<ObjData>> &contents);
}  // namespace msdp
