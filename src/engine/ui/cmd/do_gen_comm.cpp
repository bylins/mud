/**
\file do_gen_comm.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 24.09.2024.
\brief Brief description.
\detail Detail description.
*/

#include <fmt/format.h>

#include "do_gen_comm.h"
#include "administration/privilege.h"
#include "utils/native_text.h"
#include "utils/grammar/gender.h"
#include "gameplay/mechanics/sight.h"

#include "engine/entities/char_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/core/char_movement.h"
#include "gameplay/economics/auction.h"
#include "gameplay/communication/remember.h"
#include "gameplay/core/remort.h"

struct communication_type {
  const char *muted_msg;
  const char *action;
  const char *no_channel;
  const char *color;
  const char *you_action;
  const char *hi_action;
  int min_lev;
  int move_cost;
  EPrf noflag;
};

std::string format_gossip_name(CharData *ch, CharData *vict);
std::string format_gossip(CharData *ch, CharData *vict, int cmd, const char *argument);

// \todo Тут в одну команду свалено вообще все крики и до кучи аукцион.
// По-хорошему, надо распилить на несколько команд, а саму посылку сообщения всем вытащить в communication
void do_gen_comm(CharData *ch, char *argument, int/* cmd*/, int subcmd) {
	DescriptorData *i;
	char color_on[24];
	int ign_flag;
	/*
	 * com_msgs: Message if you can't perform the action because of mute
	 *           name of the action
	 *           message if you're not on the channel
	 *           a color string.
	 *           Вы ....
	 *           Он(а) ....
	 *           min access level.
	 *           mov cost.
	 */

	struct communication_type com_msgs[] =
		{
			{"Вы не можете орать.\r\n",    // holler
			 "орать",
			 "Вы вне видимости канала.",
			 "&Y",
			 "заорали",
			 "заорал$g",
			 4,
			 25,
			 EPrf::kNoHoller},

			{"Вам запрещено кричать.\r\n",    // shout
			 "кричать",
			 "Вы вне видимости канала.\r\n",
			 "&Y",
			 "закричали",
			 "закричал$g",
			 2,
			 10,
			 EPrf::kNoShout},

			{"Вам недозволено болтать.\r\n",    // gossip
			 "болтать",
			 "Вы вне видимости канала.\r\n",
			 "&y",
			 "заметили",
			 "заметил$g",
			 3,
			 15,
			 EPrf::kNoGossip},

			{"Вам не к лицу торговаться.\r\n",    // auction
			 "торговать",
			 "Вы вне видимости канала.\r\n",
			 "&Y",
			 "попробовали поторговаться",
			 "вступил$g в торг",
			 2,
			 0,
			 EPrf::kNoAuction},
		};

	// Мобы орут и болтают в свой канал: его слышат все, кто не отключил "режим мобы", и он
	// попадает во "вспомнить мобы". Игрокам в него не написать.
	const bool mob_channel = ch->IsNpc() && (subcmd == kScmdGossip || subcmd == kScmdHoller);

	// to keep pets, etc. from being ordered to shout
//  if (!ch->desc)
	if (AFF_FLAGGED(ch, EAffect::kCharmed))
		return;

	if (AFF_FLAGGED(ch, EAffect::kSilence)) {
		SendMsgToChar(CommonMsg(ECommonMsg::kSilenced) + "\r\n", ch);
		return;
	}

	if (ch->IsFlagged(EPlrFlag::kDumbed)) {
		SendMsgToChar("Вам запрещено обращаться к другим игрокам!\r\n", ch);
		return;
	}

	if (ch->IsFlagged(EPlrFlag::kMuted) && subcmd != kScmdAuction) {
		SendMsgToChar(com_msgs[subcmd].muted_msg, ch);
		return;
	}
	//if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kSoundproof) || ROOM_FLAGGED(ch->in_room, ERoomFlag::kTribune))
	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kSoundproof)) {
		SendMsgToChar(CommonMsg(ECommonMsg::kSoundproof) + "\r\n", ch);
		return;
	}

	if (GetRealLevel(ch) < com_msgs[subcmd].min_lev && !remort::GetRealRemort(ch)) {
		SendMsgToChar(fmt::format("Вам стоит достичь хотя бы {} уровня, чтобы вы могли {}.\r\n",
								  com_msgs[subcmd].min_lev, com_msgs[subcmd].action), ch);
		return;
	}

	// make sure the char is on the channel
	if (ch->IsFlagged(com_msgs[subcmd].noflag)) {
		SendMsgToChar(com_msgs[subcmd].no_channel, ch);
		return;
	}

	// skip leading spaces
	skip_spaces(&argument);

	// make sure that there is something there to say!
	if (!*argument && subcmd != kScmdAuction) {
		SendMsgToChar(fmt::format("ЛЕГКО! Но, Ярило вас побери, ЧТО {}???\r\n", com_msgs[subcmd].action), ch);
		return;
	}

	// set up the color on code
	strcpy(color_on, com_msgs[subcmd].color);

	// Анти-БУКОВКИ :coded by Делан

#define MAX_UPPERS_CHAR_PRC 30
#define MAX_UPPERS_SEQ_CHAR 3

	if ((subcmd != kScmdAuction) && (!privilege::IsImmortal(ch)) && (!ch->IsNpc())) {
		const unsigned int bad_smb_procent = MAX_UPPERS_CHAR_PRC;
		int bad_simb_cnt = 0, bad_seq_cnt = 0;

		// фильтруем верхний регистр
		// Counted and folded per character (issue #3681): a byte-wise scan cannot see an
		// uppercase Cyrillic letter at all, so the filter silently stopped working for Russian.
		// The denominator is the character count for the same reason -- with byte lengths the
		// percentage would be halved for Russian text.
		const size_t total_chars = native_text::char_count(argument);
		for (auto letter : native_text::chars(argument)) {
			if (native_text::is_upper_char(letter.data())) {
				bad_simb_cnt++;
				bad_seq_cnt++;
			} else
				bad_seq_cnt = 0;

			if ((bad_seq_cnt > 1) &&
				(((bad_simb_cnt * 100 / total_chars) > bad_smb_procent) ||
					(bad_seq_cnt > MAX_UPPERS_SEQ_CHAR))) {
				// letter указывает внутрь argument; свёртка регистра не меняет длину.
				char *at = argument + (letter.data() - argument);
				native_text::copy_lower_char(at, at);
			}
		}
		// фильтруем одинаковые сообщения в эфире
		if (!str_cmp(ch->get_last_tell().c_str(), argument)) {
			SendMsgToChar("Но вы же недавно говорили тоже самое?!\r\n", ch);
			return;
		}
		ch->set_last_tell(argument);
	}

	// в этой проверке заодно списываются мувы за крики, поэтому она должна идти последней
	if (!check_moves(ch, com_msgs[subcmd].move_cost))
		return;

	char out_str[kMaxStringLength];

	// first, set up strings to be given to the communicator
	if (subcmd == kScmdAuction) {
		auction_drive(ch, argument);
		return;
	} else {
		/* Непонятный запрет
		if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kTribune))
		{
			SendMsgToChar(CommonMsg(ECommonMsg::kSoundproof) + "\r\n", ch);
			return;
		}
		*/
		if (ch->IsFlagged(EPrf::kNoRepeat))
			SendMsgToChar(CommonMsg(ECommonMsg::kOk) + "\r\n", ch);
		else {
			const std::string echo = fmt::format("{}Вы {} : '{}'{}", color_on,
												 com_msgs[subcmd].you_action, argument, "&w");
			act(echo, false, ch, nullptr, nullptr, kToChar | kToSleep);

			if (!ch->IsNpc()) {
				ch->remember_add(echo + "\r\n", Remember::ALL);
			}
		}
		switch (subcmd) {
			case kScmdShout: ign_flag = EIgnore::kShout;
				break;
			case kScmdGossip:
				if (ch->IsFlagged(EPlrFlag::kSpamer))
					return;
				ign_flag = EIgnore::kGossip;
				break;
			case kScmdHoller:
				if (ch->IsFlagged(EPlrFlag::kSpamer))
					return;
				ign_flag = EIgnore::kHoller;
				break;
			default: ign_flag = 0;
		}
		snprintf(out_str, kMaxStringLength, "$n %s : '%s'", com_msgs[subcmd].hi_action, argument);
		if (mob_channel) {
			std::string name = GET_NAME(ch);
			native_text::capitalize_first(name);
			Remember::add_mob_message(fmt::format("{}{} {}{} : '{}'{}\r\n", color_on, name,
				subcmd == kScmdGossip ? "заметил" : "заорал",
				grammar::VisSexEnding(true, ch->get_sex(), 1), argument, "&w"));
		}
		if (!ch->IsNpc() && (subcmd == kScmdGossip || subcmd == kScmdHoller)) {
			// Четыре почти одинаковые ветки (пол x канал) свёрнуты в одну: различаются
			// только глагол и окончание.
			const char *verb = subcmd == kScmdGossip ? "заметил" : "заорал";
			ch->remember_add(fmt::format("{}{} {}{} :'{}'{}\r\n", color_on, GET_NAME(ch), verb,
										 IsFemale(ch) ? "а" : "", argument, "&w"),
							 Remember::GOSSIP);
		}
	}
	// now send all the strings out
	for (i = descriptor_list; i; i = i->next) {
		if  (i->state == EConState::kPlaying && i != ch->desc && i->character &&
			!i->character->IsFlagged(mob_channel ? EPrf::kNoMobChannel : com_msgs[subcmd].noflag) &&
			!i->character->IsFlagged(EPlrFlag::kWriting) &&
			!ROOM_FLAGGED(i->character->in_room, ERoomFlag::kSoundproof)
			&& i->character->GetPosition() > EPosition::kSleep) {
			if (ignores(i->character.get(), ch, ign_flag)) {
				continue;
			}

			if (subcmd == kScmdShout
				&& ((world[ch->in_room]->zone_rn != world[i->character->in_room]->zone_rn)
					|| !AWAKE(i->character))) {
				continue;
			}

			SendMsgToChar(color_on, i->character.get());
			act(out_str, false, ch, nullptr, i->character.get(), kToVict | kToSleep | kToNotDeaf);
			SendMsgToChar("&w", i->character.get());
			const std::string text = format_gossip(ch, i->character.get(), subcmd, argument);
			i->character->remember_add(text, Remember::ALL);
		}
	}
}

/**
* Болтовня ch, пишущаяся во вспом все к vict'иму. Изврат конечно, но переделывать
* систему в do_gen_comm чет облом пока, а возвращать сформированную строку из act() не хочется.
*/
std::string format_gossip(CharData *ch, CharData *vict, int cmd, const char *argument) {
	return fmt::format("{}{} {}{} : '{}'{}\r\n",
					   (cmd == kScmdGossip ? "&y" : "&Y"),
					   format_gossip_name(ch, vict).c_str(),
					   (cmd == kScmdGossip ? "заметил" : "заорал"),
					   grammar::VisSexEnding(sight::CanSee((vict), (ch)), (ch)->get_sex(), 1),
					   argument,
					   "&w");
}

/**
* Формирование имени болтающего/орущего при записе во 'вспом все' в обход act().
* Иммы видны всегда, кто-ты с большой буквы.
*/
std::string format_gossip_name(CharData *ch, CharData *vict) {
	if (ch->get_name().empty()) {
		log("SYSERROR: мы не должны были сюда попасть, func: %s", __func__);
		return "";
	}
	std::string name = privilege::IsImmortal(ch) ? GET_NAME(ch) : sight::PersonName(ch, vict, 0);
	native_text::capitalize_first(name);
	return name;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
