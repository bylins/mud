/**
\file room_capacity.h - a part of the Bylins engine.
\brief Вместимость комнаты: сколько игроков может находиться в ней одновременно.
\detail Вместимость задается полем комнаты capacity; флаг kTunnel ("однопроходная") равносилен вместимости 1.
Считаются только игроки: мобы, в том числе чармисы, места не занимают, а бессмертные не занимают и не
ограничены. В комнату с ограниченной вместимостью нельзя войти в состоянии боевых действий (NORENTABLE):
иначе ее можно занять, чтобы отсидеться от мести.
*/

#pragma once

#include "engine/structs/structs.h"

class CharData;
struct RoomData;

namespace room_capacity {

// Наибольшее число игроков в комнате; RoomData::kRoomCapacityUnlimited -- без ограничения.
int Limit(const RoomData *room);
// Сколько игроков занимают место в комнате (без бессмертных).
int CountOccupants(const RoomData *room);

enum class EEntryRefusal {
	kNone = 0,    // войти можно
	kNoRoom,      // комната заполнена
	kPvpState,    // ограниченная комната, а персонаж в состоянии боевых действий
};

// Может ли ch войти в комнату to_room с точки зрения ее вместимости.
EEntryRefusal CheckEntry(const CharData *ch, RoomRnum to_room);
// Сообщает ch, почему его не пустили.
void SendRefusal(CharData *ch, EEntryRefusal refusal);

} // namespace room_capacity

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
