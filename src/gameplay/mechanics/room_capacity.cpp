/**
\file room_capacity.cpp - a part of the Bylins engine.
\brief Вместимость комнаты: сколько игроков может находиться в ней одновременно.
*/

#include "room_capacity.h"

#include "administration/privilege.h"
#include "engine/db/db.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/core/comm.h"

namespace room_capacity {

int Limit(const RoomData *room) {
	if (room->get_flag(ERoomFlag::kTunnel)) {
		return 1;
	}
	return room->capacity > 0 ? room->capacity : RoomData::kRoomCapacityUnlimited;
}

int CountOccupants(const RoomData *room) {
	int count = 0;
	for (const auto tch : room->people) {
		if (!tch->IsNpc() && !privilege::IsImmortal(tch)) {
			++count;
		}
	}
	return count;
}

EEntryRefusal CheckEntry(const CharData *ch, const RoomRnum to_room) {
	if (to_room == kNowhere || ch->IsNpc() || privilege::IsImmortal(ch) || ch->in_room == to_room) {
		return EEntryRefusal::kNone;
	}
	const RoomData *room = world[to_room];
	const int limit = Limit(room);
	if (limit == RoomData::kRoomCapacityUnlimited) {
		return EEntryRefusal::kNone;
	}
	if (NORENTABLE(ch)) {
		return EEntryRefusal::kPvpState;
	}
	if (CountOccupants(room) >= limit) {
		return EEntryRefusal::kNoRoom;
	}
	return EEntryRefusal::kNone;
}

void SendRefusal(CharData *ch, const EEntryRefusal refusal) {
	switch (refusal) {
		case EEntryRefusal::kNoRoom:
			SendMsgToChar("Слишком мало места.\r\n", ch);
			break;
		case EEntryRefusal::kPvpState:
			SendMsgToChar("В связи с состоянием боевых действий эвакуация временно прекращена.\r\n", ch);
			break;
		case EEntryRefusal::kNone:
			break;
	}
}

} // namespace room_capacity

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
