/**
\file do_say.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 21.09.2024.
\brief Brief description.
\detail Detail description.
*/

#include <fmt/format.h>

#include "engine/entities/char_data.h"

void do_say(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	if (AFF_FLAGGED(ch, EAffect::kSilence)) {
		SendMsgToChar(CommonMsg(ECommonMsg::kSilenced) + "\r\n", ch);
		return;
	}

	if (ch->IsFlagged(EPlrFlag::kDumbed)) {
		SendMsgToChar("Вам запрещено обращаться к другим игрокам!\r\n", ch);
		return;
	}

	if (!*argument)
		SendMsgToChar("Вы задумались: \"Чего бы такого сказать?\"\r\n", ch);
	else {
		const std::string to_room = fmt::format("$n сказал$g : '{}'", argument);

// для возможности игнорирования теллов в клетку
// пришлось изменить act в клетку на проход по клетке
		for (const auto to : world[ch->in_room]->people) {
			if (ch == to || ignores(to, ch, EIgnore::kSay)) {
				continue;
			}
			act(to_room.c_str(), false, ch, nullptr, to, kToVict | DG_NO_TRIG | kToNotDeaf, "", msdp::Category::kSpeech);
		}

		if (ch->IsFlagged(EPrf::kNoRepeat)) {
			SendMsgToChar(CommonMsg(ECommonMsg::kOk) + "\r\n", ch);
		} else {
			delete_doubledollar(argument);
			SendWrappedToChar(fmt::format("Вы сказали : '{}'\r\n", argument), ch, msdp::Category::kSpeech);
		}
		speech_mtrigger(ch, argument);
		speech_wtrigger(ch, argument);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
