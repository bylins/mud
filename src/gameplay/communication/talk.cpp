/**
\file talk.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 15.09.2024.
\brief Обмен репликами, разговор и все такое.
\detail Сюда нужно поместить весь код, связанный с теллми. реплиами в комнату и т.п.
*/

#include "talk.h"
#include <fmt/format.h>
#include "engine/entities/char_data.h"
#include "administration/privilege.h"
#include "utils/grammar/gender.h"
#include "engine/ui/color.h"
#include "remember.h"
#include "gameplay/mechanics/sight.h"
#include "utils/utils_string.h"

void do_echo(CharData *ch, char *argument, int cmd, int subcmd);

// Симуляция телла от моба
void tell_to_char(CharData *keeper, CharData *ch, const char *argument, msdp::Category category) {
	char local_buf[kMaxInputLength];
	if (AFF_FLAGGED(ch, EAffect::kDeafness) || ch->IsFlagged(EPrf::kNoTell)) {
		snprintf(local_buf, sizeof(local_buf), "жестами показал$g на свой рот и уши. Ну его, болезного ..");
		do_echo(keeper, local_buf, 0, kScmdEmote);
		return;
	}
	snprintf(local_buf, kMaxInputLength,
			 "%s сказал%s вам : '%s'", GET_NAME(keeper), grammar::SexEnding((keeper)->get_sex(), 1), argument);
	msdp::SendGame(ch, category, fmt::format("{}{}{}\r\n", kColorBoldCyn, utils::CAP(local_buf), kColorNrm), keeper);
}

bool tell_can_see(CharData *ch, CharData *vict) {
	if (sight::CanSeeIgnoringLight(vict, ch) || privilege::IsImmortal(ch) || GET_INVIS_LEV(ch)) {
		return true;
	} else {
		return false;
	}
}

int is_tell_ok(CharData *ch, CharData *vict) {
	if (ch == vict) {
		SendMsgToChar("Вы начали потихоньку разговаривать с самим собой.\r\n", ch);
		return (false);
	} else if (ch->IsFlagged(EPlrFlag::kDumbed)) {
		SendMsgToChar("Вам запрещено обращаться к другим игрокам.\r\n", ch);
		return (false);
	} else if (!vict->IsNpc() && !vict->desc)    // linkless
	{
		act("$N потерял$G связь в этот момент.", false, ch, nullptr, vict, kToChar | kToSleep);
		return (false);
	} else if (vict->IsFlagged(EPlrFlag::kWriting)) {
		act("$N пишет сообщение - повторите попозже.", false, ch, nullptr, vict, kToChar | kToSleep);
		return (false);
	}

	if (privilege::IsGod(ch) || ch->IsFlagged(EPrf::kCoderinfo))
		return (true);

	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kSoundproof))
		SendMsgToChar(CommonMsg(ECommonMsg::kSoundproof) + "\r\n", ch);
	else if ((!vict->IsNpc() &&
		(vict->IsFlagged(EPrf::kNoTell) || ignores(vict, ch, EIgnore::kTell))) ||
		ROOM_FLAGGED(vict->in_room, ERoomFlag::kSoundproof)) {
		if (ch->IsNpc()) {
			if (ROOM_FLAGGED(vict->in_room, ERoomFlag::kSoundproof)) {
				log("NOTELL: name %s room %d soundproof", GET_NAME(vict), GET_ROOM_VNUM(vict->in_room));
			}
			if (vict->IsFlagged(EPrf::kNoTell))
				log("NOTELL: name %s глух как пробка", GET_NAME(vict));
		}
		act("$N не сможет вас услышать.", false, ch, nullptr, vict, kToChar | kToSleep);
	} else if (vict->GetPosition() < EPosition::kRest || AFF_FLAGGED(vict, EAffect::kDeafness))
		act("$N вас не услышит.", false, ch, nullptr, vict, kToChar | kToSleep);
	else
		return (true);

	return (false);
}

void perform_tell(CharData *ch, CharData *vict, char *arg) {
	std::string tell_text;
	if (vict->IsFlagged(EPrf::kNoInvistell)
		&& !sight::CanSee(vict, ch)
		&& GetRealLevel(ch) < kLvlImmortal
		&& !ch->IsFlagged(EPrf::kCoderinfo)) {
		act("$N не любит разговаривать с теми, кого не видит.", false, ch, nullptr, vict, kToChar | kToSleep);
		return;
	}

	// TODO: если в act() останется показ иммов, то это и эхо ниже переделать на act()
	const bool recognized = tell_can_see(ch, vict);
	if (recognized) {
		tell_text = fmt::format("{} сказал{} вам : '{}'", GET_NAME(ch), grammar::SexEnding((ch)->get_sex(), 1), arg);
	} else {
		tell_text = fmt::format("Кто-то сказал вам : '{}'", arg);
	}
	// перенос длинного телла по словам на ширину экрана получателя (режим "перенос строк")
	std::string tell_line = utils::CAP(tell_text);
	if (const auto width = LineWrapWidth(vict); width > 0) {
		tell_line = utils::WrapText(tell_line, width);
	}
	const std::string to_vict = fmt::format("{}{}{}\r\n", kColorBoldCyn, tell_line, kColorNrm);
	msdp::SendGame(vict, msdp::Category::kTell, to_vict, recognized ? ch : nullptr);
	if (!vict->IsNpc()) {
		vict->remember_add(to_vict, Remember::ALL);
	}

	if (!vict->IsNpc() && !ch->IsNpc()) {
		vict->remember_add(fmt::format("{}{} : '{}'{}\r\n", kColorBoldCyn,
									   recognized ? GET_NAME(ch) : "Кто-то", arg, kColorNrm),
						   Remember::PERSONAL);
	}

	if (ch->IsFlagged(EPrf::kNoRepeat)) {
		SendMsgToChar(CommonMsg(ECommonMsg::kOk) + "\r\n", ch);
	} else {
		// Эхо отправителю переносим по ЕГО ширине экрана -- так же, как выше переносится копия
		// получателя. Раньше эхо уходило одной строкой, и длинный телл у клиентов без переноса
		// обрезался по краю окна.
		std::string echo = fmt::format("Вы сказали {} : '{}'",
									   tell_can_see(vict, ch)
											   ? vict->player_data.PNames[grammar::ECase::kDat] : "кому-то",
									   arg);
		if (const auto width = LineWrapWidth(ch); width > 0) {
			echo = utils::WrapText(echo, width);
		}
		const std::string to_char = fmt::format("{}{}{}\r\n", kColorBoldCyn, echo, kColorNrm);
		msdp::SendGame(ch, msdp::Category::kTell, to_char, ch);
		if (!ch->IsNpc()) {
			ch->remember_add(to_char, Remember::ALL);
		}
	}

	if (!vict->IsNpc() && !ch->IsNpc()) {
		vict->set_answer_id(ch->get_uid());
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
