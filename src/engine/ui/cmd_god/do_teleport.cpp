/**
\file do_teleport.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 27.10.2025.
\brief Brief description.
\detail Detail description.
*/

#include "administration/privilege.h"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/mount.h"
#include "engine/core/char_handler.h"
#include "engine/core/target_resolver.h"
#include "gameplay/mechanics/sight.h"

void DoTeleport(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	CharData *victim;
	RoomRnum target;

	char name[kMaxInputLength];
	char room_arg[kMaxInputLength];
	two_arguments(argument, name, room_arg);

	if (!*name)
		SendMsgToChar("Кого вы хотите переместить?\r\n", ch);
	else if (!(victim = target_resolver::FindCharInWorld(ch, name)))
		SendMsgToChar(CommonMsg(ECommonMsg::kNoPerson) + "\r\n", ch);
	else if (victim == ch)
		SendMsgToChar("Используйте 'прыжок' для собственного перемещения.\r\n", ch);
	else if (privilege::GodLevel(victim) >= privilege::GodLevel(ch) && !ch->IsFlagged(EPrf::kCoderinfo))
		SendMsgToChar("Попробуйте придумать что-то другое.\r\n", ch);
	else if (!*room_arg)
		act("Куда вы хотите $S переместить?", false, ch, nullptr, victim, kToChar);
	else if ((target = FindRoomRnum(ch, room_arg, 0)) != kNowhere) {
		SendMsgToChar(CommonMsg(ECommonMsg::kOk) + "\r\n", ch);
		act("$n растворил$u в клубах дыма.", false, victim, nullptr, nullptr, kToRoom);
		RemoveCharFromRoom(victim);
		PlaceCharToRoom(victim, target);
		mount::Dismount(victim);
		act("$n появил$u, окутанн$w розовым туманом.", false, victim, nullptr, nullptr, kToRoom);
		act("$n переместил$g вас!", false, ch, nullptr, (char *) victim, kToVict);
		sight::look_at_room(victim, 0);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
