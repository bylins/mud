/**
\file do_purge.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 27.10.2025.
\brief Brief description.
\detail Detail description.
*/

#include <fmt/format.h>

#include "administration/privilege.h"
#include "engine/entities/char_data.h"
#include "utils/utils_string.h"
#include "gameplay/mechanics/follow.h"
#include "engine/core/char_handler.h"
#include "engine/core/obj_handler.h"
#include "engine/core/target_resolver.h"
#include "engine/ui/cmd/do_follow.h"

void DoPurge(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	CharData *vict;
	ObjData *obj;

	std::string remains;
	const std::string name_arg = utils::ExtractFirstArgumentLower(argument, remains);

	if (!name_arg.empty()) {        // argument supplied. destroy single object or char
		vict = target_resolver::FindCharInRoom(ch, name_arg);
		if ((vict != nullptr)) {
			if (!vict->IsNpc() && privilege::GodLevel(ch) <= privilege::GodLevel(vict) && !ch->IsFlagged(EPrf::kCoderinfo)) {
				SendMsgToChar("Да я вас за это...\r\n", ch);
				return;
			}
			act("$n обратил$g в прах $N3.", false, ch, nullptr, vict, kToNotVict);
			if (!vict->IsNpc()) {
				mudlog(fmt::format("(GC) {} has purged {}.", GET_NAME(ch), GET_NAME(vict)),
					   CMP, std::max(kLvlImmortal, GET_INVIS_LEV(ch)), SYSLOG, true);
				imm_log("%s has purged %s.", GET_NAME(ch), GET_NAME(vict));
				if (vict->desc) {
					vict->desc->state = EConState::kClose;
					vict->desc->character = nullptr;
					vict->desc = nullptr;
				}
			}
			ExtractCharFromWorld(vict, false);
		} else if ((obj = get_obj_in_list_vis(ch, name_arg, world[ch->in_room]->contents)) != nullptr) {
			act("$n просто разметал$g $o3 на молекулы.", false, ch, obj, nullptr, kToRoom);
			ExtractObjFromWorld(obj);
		} else {
			SendMsgToChar("Ничего похожего с таким именем нет.\r\n", ch);
			return;
		}
		SendMsgToChar(CommonMsg(ECommonMsg::kOk) + "\r\n", ch);
	} else        // no argument. clean out the room
	{
		act("$n произнес$q СЛОВО... вас окружило пламя!", false, ch, nullptr, nullptr, kToRoom);
		SendMsgToRoom("Мир стал немного чище.\r\n", ch->in_room, false);
		for (auto it = world[ch->in_room]->contents.begin(); it != world[ch->in_room]->contents.end(); ) {
			auto obj = *it; ++it;
			ExtractObjFromWorld(obj);
		}
		const auto people_copy = world[ch->in_room]->people;
		for (const auto vict : people_copy) {
			if (vict->IsNpc()) {
				if (!vict->followers.empty()
					|| vict->has_master()) {
					follow::DieFollower(vict);
				}
				if (!vict->purged()) {
					ExtractCharFromWorld(vict, false);
				}
			}
		}
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
