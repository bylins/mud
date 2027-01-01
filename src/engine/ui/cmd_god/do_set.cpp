//
// Created by Sventovit on 05.09.2024.
//

#include "administration/karma.h"
#include "gameplay/core/experience.h"
#include "gameplay/economics/currencies.h"
#include "engine/db/global_objects.h"
#include "gameplay/mechanics/mount.h"
#include "administration/names.h"
#include "administration/privilege.h"
#include "administration/punishments.h"
#include "gameplay/mechanics/depot.h"
#include "engine/entities/char_data.h"
#include "engine/core/char_handler.h"
#include "engine/core/target_resolver.h"
#include "engine/olc/olc.h"
#include "engine/entities/char_player.h"
#include "gameplay/mechanics/glory_const.h"
#include "gameplay/mechanics/player_races.h"
#include "administration/password.h"
#include "gameplay/statistics/top.h"
#include "gameplay/fight/fight.h"
#include "gameplay/classes/pc_classes.h"
#include "gameplay/core/game_limits.h"
#include "gameplay/mechanics/weather.h"
#include "engine/db/player_index.h"

#include <fmt/format.h>

#include <memory>
#include "utils/native_text.h"

enum class ESetVict {
  kPc,
  kNpc,
  kBoth
};

enum class ESetValue {
  kMisc,
  kBinary,
  kNumber
};

struct SetCmdStruct {
  const char *cmd{nullptr};
  const char level{0};
  const ESetVict pcnpc{ESetVict::kPc};
  const ESetValue type{ESetValue::kMisc};
};

SetCmdStruct set_fields[] =
	{
		{"brief", kLvlGod, ESetVict::kPc, ESetValue::kBinary},    // 0
		{"invstart", kLvlGod, ESetVict::kPc, ESetValue::kBinary},    // 1
		{"nosummon", kLvlGreatGod, ESetVict::kPc, ESetValue::kBinary},
		{"maxhit", kLvlImplementator, ESetVict::kBoth, ESetValue::kNumber},
		{"maxmana", kLvlGreatGod, ESetVict::kBoth, ESetValue::kNumber},
		{"maxmove", kLvlImplementator, ESetVict::kBoth, ESetValue::kNumber},    // 5
		{"hit", kLvlGreatGod, ESetVict::kBoth, ESetValue::kNumber},
		{"mana", kLvlGreatGod, ESetVict::kBoth, ESetValue::kNumber},
		{"move", kLvlGreatGod, ESetVict::kBoth, ESetValue::kNumber},
		{"race", kLvlGreatGod, ESetVict::kBoth, ESetValue::kNumber},
		{"size", kLvlImplementator, ESetVict::kBoth, ESetValue::kNumber},    // 10
		{"ac", kLvlGreatGod, ESetVict::kBoth, ESetValue::kNumber},
		{"gold", kLvlImplementator, ESetVict::kBoth, ESetValue::kNumber},
		{"bank", kLvlImplementator, ESetVict::kPc, ESetValue::kNumber},
		{"exp", kLvlImplementator, ESetVict::kBoth, ESetValue::kNumber},
		{"hitroll", kLvlImplementator, ESetVict::kBoth, ESetValue::kNumber}, // 15
		{"damroll", kLvlImplementator, ESetVict::kBoth, ESetValue::kNumber},
		{"invis", kLvlImplementator, ESetVict::kPc, ESetValue::kNumber},
		{"nohassle", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary},
		{"frozen", kLvlGreatGod, ESetVict::kPc, ESetValue::kMisc},
		{"practices", kLvlGreatGod, ESetVict::kPc, ESetValue::kNumber}, // 20
		{"lessons", kLvlGreatGod, ESetVict::kPc, ESetValue::kNumber},
		{"drunk", kLvlGreatGod, ESetVict::kBoth, ESetValue::kMisc},
		{"hunger", kLvlGreatGod, ESetVict::kBoth, ESetValue::kMisc},
		{"thirst", kLvlGreatGod, ESetVict::kBoth, ESetValue::kMisc},
		{"thief", kLvlGod, ESetVict::kPc, ESetValue::kBinary}, // 25
		{"level", kLvlImplementator, ESetVict::kBoth, ESetValue::kNumber},
		{"room", kLvlImplementator, ESetVict::kBoth, ESetValue::kNumber},
		{"roomflag", kLvlGreatGod, ESetVict::kPc, ESetValue::kBinary},
		{"siteok", kLvlGreatGod, ESetVict::kPc, ESetValue::kBinary},
		{"deleted", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary}, // 30
		{"class", kLvlImplementator, ESetVict::kBoth, ESetValue::kMisc},
		{"demigod", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary},
		{"loadroom", kLvlGreatGod, ESetVict::kPc, ESetValue::kMisc},
		{"color", kLvlGod, ESetVict::kPc, ESetValue::kBinary},
		{"idnum", kLvlImplementator, ESetVict::kPc, ESetValue::kNumber}, // 35
		{"passwd", kLvlImplementator, ESetVict::kPc, ESetValue::kMisc},
		{"nodelete", kLvlGod, ESetVict::kPc, ESetValue::kBinary},
		{"sex", kLvlGreatGod, ESetVict::kBoth, ESetValue::kMisc},
		{"age", kLvlGreatGod, ESetVict::kBoth, ESetValue::kNumber},
		{"height", kLvlGod, ESetVict::kBoth, ESetValue::kNumber}, // 40
		{"weight", kLvlGod, ESetVict::kBoth, ESetValue::kNumber},
		{"godslike", kLvlImplementator, ESetVict::kBoth, ESetValue::kBinary},
		{"godscurse", kLvlImplementator, ESetVict::kBoth, ESetValue::kBinary},
		{"olc", kLvlImplementator, ESetVict::kPc, ESetValue::kNumber},
		{"name", kLvlGreatGod, ESetVict::kPc, ESetValue::kMisc}, // 45
		{"trgquest", kLvlImplementator, ESetVict::kPc, ESetValue::kMisc},
		{"mkill", kLvlImplementator, ESetVict::kPc, ESetValue::kMisc},
		{"highgod", kLvlImplementator, ESetVict::kPc, ESetValue::kMisc},
		{"hell", kLvlGod, ESetVict::kPc, ESetValue::kMisc},
		{"email", kLvlGod, ESetVict::kPc, ESetValue::kMisc}, //50
		{"religion", kLvlGod, ESetVict::kPc, ESetValue::kMisc},
		{"perslog", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary},
		{"mute", kLvlGod, ESetVict::kPc, ESetValue::kMisc},
		{"dumb", kLvlGod, ESetVict::kPc, ESetValue::kMisc},
		{"karma", kLvlImplementator, ESetVict::kPc, ESetValue::kMisc},
		{"unreg", kLvlGod, ESetVict::kPc, ESetValue::kMisc}, // 56
		{"палач", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary}, // 57
		{"killer", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary}, // 58
		{"remort", kLvlImplementator, ESetVict::kPc, ESetValue::kNumber}, // 59
		{"tester", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary}, // 60
		{"autobot", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary}, // 61
		{"currency", kLvlImplementator, ESetVict::kBoth, ESetValue::kMisc}, // 62 (generic: <text_id> <amount>, hand)
		{"scriptwriter", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary}, // 63
		{"spammer", kLvlGod, ESetVict::kPc, ESetValue::kBinary}, // 64
		{"gloryhide", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary}, // 65
		{"telegram", kLvlImplementator, ESetVict::kPc, ESetValue::kMisc}, // 66
		{"currency_bank", kLvlImplementator, ESetVict::kBoth, ESetValue::kMisc}, // 67 (generic: <text_id> <amount>, bank)
		{"position", kLvlImplementator, ESetVict::kPc, ESetValue::kNumber},
		{"skilltester", kLvlImplementator, ESetVict::kPc, ESetValue::kBinary}, //69
		{"quest", kLvlImplementator, ESetVict::kPc, ESetValue::kNumber}, //70
		{"\n", 0, ESetVict::kBoth, ESetValue::kMisc}
	};

int PerformSet(CharData *ch, CharData *vict, int mode, char *val_arg);
void RenamePlayer(CharData *ch, char *oname);

extern int _parse_name(char *arg, char *name);

void DoSet(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	CharData *vict = nullptr;
	char field[kMaxInputLength], name[kMaxInputLength], val_arg[kMaxInputLength], OName[kMaxInputLength];
	int mode, player_i = 0, retval;
	char is_file = 0, is_player = 0;

	char rest[kMaxInputLength];
	half_chop(argument, name, rest);

	if (!*name) {
		std::string fields = "Возможные поля для изменения:\r\n";
		for (int i = 0; set_fields[i].level; i++)
			if (privilege::HasPrivilege(ch, std::string(set_fields[i].cmd), 0, 1))
				fields += fmt::format("{:<15}{}", set_fields[i].cmd, (!((i + 1) % 5) ? "\r\n" : ""));
		fields += "\r\n";
		SendMsgToChar(fields, ch);
		return;
	}

	if (!strcmp(name, "file")) {
		is_file = 1;
		half_chop(rest, name, rest);
	} else if (!str_cmp(name, "player")) {
		is_player = 1;
		half_chop(rest, name, rest);
	} else if (!str_cmp(name, "mob")) {
		half_chop(rest, name, rest);
	} else
		is_player = 1;

	half_chop(rest, field, rest);
	strcpy(val_arg, rest);

	if (!*name || !*field) {
		SendMsgToChar("Usage: set [mob|player|file] <victim> <field> <value>\r\n", ch);
		return;
	}

	CharData::shared_ptr cbuf;
	// find the target
	if (!is_file) {
		if (is_player) {

			if (!(vict = target_resolver::FindPlayer(ch, name))) {
				SendMsgToChar("Нет такого игрока.\r\n", ch);
				return;
			}

			// Запрет на злоупотребление командой SET на бессмертных
			if (!GET_GOD_FLAG(ch, EGf::kDemigod)) {
				if (privilege::GodLevel(ch) <= privilege::GodLevel(vict)) {
					SendMsgToChar("Вы не можете сделать этого.\r\n", ch);
					return;
				}
			} else {
				if (GetRealLevel(vict) >= kLvlImmortal) {
					SendMsgToChar("Вы не можете сделать этого.\r\n", ch);
					return;
				}
			}
		} else    // is_mob
		{
			if (!(vict = target_resolver::FindCharInWorld(ch, name))
				|| !vict->IsNpc()) {
				SendMsgToChar("Нет такой твари Божьей.\r\n", ch);
				return;
			}
		}
	} else if (is_file)    // try to load the player off disk
	{
		if (target_resolver::FindPlayer(ch, name)) {
			SendMsgToChar("Да разуй же глаза! Оно в сети!\r\n", ch);
			return;
		}

		cbuf = std::make_unique<Player>();
		if ((player_i = LoadPlayerCharacter(name, cbuf.get(), ELoadCharFlags::kFindId)) > -1) {
			// Запрет на злоупотребление командой SET на бессмертных
			if (!GET_GOD_FLAG(ch, EGf::kDemigod)) {
				if (GetRealLevel(ch) <= GetRealLevel(cbuf) && !(privilege::IsOwner(ch))) {
					SendMsgToChar("Вы не можете сделать этого.\r\n", ch);
					return;
				}
			} else {
				if (GetRealLevel(cbuf) >= kLvlImmortal) {
					SendMsgToChar("Вы не можете сделать этого.\r\n", ch);
					return;
				}
			}
			vict = cbuf.get();
		} else {
			SendMsgToChar("Нет такого игрока.\r\n", ch);
			return;
		}
	}

	// find the command in the list
	size_t len = strlen(field);
	for (mode = 0; *(set_fields[mode].cmd) != '\n'; mode++) {
		if (!strncmp(field, set_fields[mode].cmd, len)) {
			break;
		}
	}

	// perform the set
	strcpy(OName, GET_NAME(vict));
	retval = PerformSet(ch, vict, mode, val_arg);

	// save the character if a change was made
	if (retval && !vict->IsNpc()) {
		if (retval == 2) {
			RenamePlayer(vict, OName);
		} else {
			if (!is_file && !vict->IsNpc()) {
				vict->save_char();
			}
			if (is_file) {
				// issue.3678-affect-timer: offline edit must NOT restamp the last-live-save time,
				// or it would zero the player's offline interval on the next login.
				vict->save_char(false);
				SendMsgToChar("Файл сохранен.\r\n", ch);
			}
		}
	}

	log("(GC) %s try to set: %s", GET_NAME(ch), argument);
	imm_log("%s try to set: %s", GET_NAME(ch), argument);
}

int PerformSet(CharData *ch, CharData *vict, int mode, char *val_arg) {
	int i, j, c, value = 0, return_code = 1, ptnum, times = 0;
//	bool on = false;
//	bool off = false;
	char npad[grammar::ECase::kLastCase + 1][256];
	char *reason;
	RoomRnum rnum;
	RoomVnum rvnum;
	char output[kMaxStringLength], num[kMaxInputLength];
	int rod;

	// Check to make sure all the levels are correct
	if (!privilege::IsImpl(ch)) {
		if (!vict->IsNpc() && vict != ch) {
			if (!GET_GOD_FLAG(ch, EGf::kDemigod)) {
				if (privilege::GodLevel(ch) <= privilege::GodLevel(vict) && !ch->IsFlagged(EPrf::kCoderinfo)) {
					SendMsgToChar("Это не так просто, как вам кажется...\r\n", ch);
					return (0);
				}
			} else {
				if (GetRealLevel(vict) >= kLvlImmortal || vict->IsFlagged(EPrf::kCoderinfo)) {
					SendMsgToChar("Это не так просто, как вам кажется...\r\n", ch);
					return (0);
				}
			}
		}
	}
	if (!privilege::HasPrivilege(ch, std::string(set_fields[mode].cmd), 0, 1)) {
		SendMsgToChar("Кем вы себя возомнили?\r\n", ch);
		return (0);
	}

	// Make sure the PC/NPC is correct
	if (vict->IsNpc() && (set_fields[mode].pcnpc == ESetVict::kPc)) {
		SendMsgToChar("Эта тварь недостойна такой чести!\r\n", ch);
		return (0);
	} else if (!vict->IsNpc() && (set_fields[mode].pcnpc == ESetVict::kNpc)) {
		act("Вы оскорбляете $S - $E ведь не моб!", false, ch, nullptr, vict, kToChar);
		return (0);
	}

	// Find the value of the argument
	bool on_off_mode{false};
	if (set_fields[mode].type == ESetValue::kBinary) {
		if (utils::IsAbbr("on", val_arg) || utils::IsAbbr("yes", val_arg) || utils::IsAbbr("вкл", val_arg)) {
			on_off_mode = true;
		} else if (utils::IsAbbr("off", val_arg) || utils::IsAbbr("no", val_arg) || utils::IsAbbr("выкл", val_arg)) {
			on_off_mode = false;
		} else {
			SendMsgToChar("Значение может быть 'on' или 'off'.\r\n", ch);
			return 0;
		}
		snprintf(output, sizeof(output), "%s %s для %s.", set_fields[mode].cmd, (on_off_mode ? "ON" : "OFF"), GET_PAD(vict, 1));
	} else if (set_fields[mode].type == ESetValue::kNumber) {
		value = atoi(val_arg);
		snprintf(output, sizeof(output), "У %s %s установлено в %d.", GET_PAD(vict, 1), set_fields[mode].cmd, value);
	} else {
		strcpy(output, "Хорошо.");
	}
	switch (mode) {
		case 0: on_off_mode ? vict->SetFlag(EPrf::kBrief) : vict->UnsetFlag(EPrf::kBrief);
			break;
		case 1: on_off_mode ? vict->SetFlag(EPlrFlag::kInvStart) : vict->UnsetFlag(EPlrFlag::kInvStart);
			break;
		case 2: on_off_mode ? vict->SetFlag(EPrf::KSummonable) : vict->UnsetFlag(EPrf::KSummonable);
			snprintf(output, sizeof(output), "Возможность призыва %s для %s.\r\n", (on_off_mode ? "ON" : "OFF"), GET_PAD(vict, 1));
			break;
		case 3: vict->points.max_hit = std::clamp(value, 1, 5000);
			affect_total(vict);
			break;
		case 4: break;
		case 5: vict->points.max_move = std::clamp(value, 1, 5000);
			affect_total(vict);
			break;
		case 6: vict->points.hit = std::clamp(value, -9, vict->points.max_hit);
			affect_total(vict);
			update_pos(vict);
			break;
		case 7: [[fallthrough]];
		case 8: break;
		case 9:
			// Выставляется род для РС
			rod = player_races::RaceVnumByMenuChoice(val_arg);
			if (rod == player_races::kRaceUndefined) {
				SendMsgToChar("Не было таких на земле русской!\r\n", ch);
				SendMsgToChar(player_races::FormatRacesMenu(), ch);
				return (0);
			} else {
				GET_RACE(vict) = rod;
				affect_total(vict);

			}
			break;
		case 10: vict->real_abils.size = std::clamp(value, 1, 100);
			affect_total(vict);
			break;
		case 11: vict->real_abils.armor = std::clamp(value, -100, 100);
			affect_total(vict);
			break;
		case 12: currencies::SetHand(*vict, currencies::kGold, value);
			break;
		case 13: currencies::SetBank(*vict, currencies::kGold, value);
			break;
		case 14: {
			auto new_value = static_cast<long>(value);
			new_value = std::clamp(new_value, 0L, std::max(0L, experience::GetExpUntilNextLvl(vict, kLvlImmortal) - 1)) - vict->get_exp();
			experience::gain_exp_regardless(vict, new_value);
			break;
		}
		case 15: vict->real_abils.hitroll = std::clamp(value, -20, 20);
			affect_total(vict);
			break;
		case 16: vict->real_abils.damroll = std::clamp(value, -20, 20);
			affect_total(vict);
			break;
		case 17:
			if (!privilege::IsImpl(ch) && ch != vict && !ch->IsFlagged(EPrf::kCoderinfo)) {
				SendMsgToChar("Вы не столь Божественны, как вам кажется!\r\n", ch);
				return (0);
			}
			SET_INVIS_LEV(vict, std::clamp(value, 0, GetRealLevel(vict)));
			break;
		case 18:
			if (!privilege::IsImpl(ch) && ch != vict && !ch->IsFlagged(EPrf::kCoderinfo)) {
				SendMsgToChar("Вы не столь Божественны, как вам кажется!\r\n", ch);
				return (0);
			}
			on_off_mode ? vict->SetFlag(EPrf::kNohassle) : vict->UnsetFlag(EPrf::kNohassle);
			break;
		case 19: reason = one_argument(val_arg, num);
			if (!*num) {
				SendMsgToChar(ch, "Укажите срок наказания.\r\n");
				return (0); // return(0) обходит запись в файл в do_set
			}
			if (!strcmp(num, "0")) {
				if (!punishments::SetFreeze(ch, vict, reason, times)) {
					return (0);
				}
				return (1);
			}
			times = atol(num);
			if (times == 0) {
				SendMsgToChar(ch, "Срок указан не верно.\r\n");
				return (0);
			} else {
				if (!punishments::SetFreeze(ch, vict, reason, times))
					return (0);
			}
			break;
		case 20:
		case 21: return_code = 0;
			break;
		case 22:
		case 23:
		case 24: {
			const unsigned circle_magic_number = mode - 22;
			if (circle_magic_number >= (ch)->player_specials->saved.conditions.size()) {
				SendMsgToChar("Ошибка: num >= saved.conditions.size(), сообщите кодерам.\r\n", ch);
				return 0;
			}
			if (!str_cmp(val_arg, "off") || !str_cmp(val_arg, "выкл")) {
				GET_COND(vict, circle_magic_number) = -1;
				snprintf(output, sizeof(output), "Для %s %s сейчас отключен.", GET_PAD(vict, 1), set_fields[mode].cmd);
			} else if (is_number(val_arg)) {
				value = atoi(val_arg);
				value = std::clamp(value, 0, kMaxCondition);
				GET_COND(vict, circle_magic_number) = value;
				snprintf(output, sizeof(output), "Для %s %s установлен в %d.", GET_PAD(vict, 1), set_fields[mode].cmd, value);
			} else {
				SendMsgToChar("Должно быть 'off' или значение от 0 до 24.\r\n", ch);
				return 0;
			}
			break;
		}
		case 25: on_off_mode ? vict->SetFlag(EPlrFlag::kBurglar) : vict->UnsetFlag(EPlrFlag::kBurglar);
			break;
		case 26:
			if (!ch->IsFlagged(EPrf::kCoderinfo)
				&& (value > privilege::GodLevel(ch) || value > kLvlImplementator || privilege::GodLevel(vict) > privilege::GodLevel(ch))) {
				SendMsgToChar("Вы не можете установить уровень игрока выше собственного.\r\n", ch);
				return (0);
			}
			value = std::clamp(value, 0, kLvlImplementator);
			vict->set_level(value);
			break;
		case 27:
			if ((rnum = GetRoomRnum(value)) == kNowhere) {
				SendMsgToChar("Поищите другой МУД. В этом МУДе нет такой комнаты.\r\n", ch);
				return (0);
			}
			if (vict->in_room != kNowhere) {
				RemoveCharFromRoom(vict);
			}
			PlaceCharToRoom(vict, rnum);
			mount::Dismount(vict);
			break;
		case 28: on_off_mode ? vict->SetFlag(EPrf::kRoomFlags) : vict->UnsetFlag(EPrf::kRoomFlags);
			break;
		case 29: on_off_mode ? vict->SetFlag(EPlrFlag::kSiteOk) : vict->UnsetFlag(EPlrFlag::kSiteOk);
			break;
		case 30:
			if ((privilege::IsImpl(vict) || vict->IsFlagged(EPrf::kCoderinfo)) && !privilege::IsOwner(ch)) {
				SendMsgToChar("Истинные боги вечны!\r\n", ch);
				return 0;
			}
			on_off_mode ? vict->SetFlag(EPlrFlag::kDeleted) : vict->UnsetFlag(EPlrFlag::kDeleted);
			if (vict->IsFlagged(EPlrFlag::kDeleted)) {
				if (vict->IsFlagged(EPlrFlag::kNoDelete)) {
					vict->UnsetFlag(EPlrFlag::kNoDelete);
					SendMsgToChar("NODELETE flag also removed.\r\n", ch);
				}
			}
			break;
		case 31: {
			auto class_id = FindAvailableCharClassId(val_arg);
			if (class_id == ECharClass::kUndefined) {
				SendMsgToChar("Нет такого класса в этой игре. Найдите себе другую.\r\n", ch);
				return (0);
			}
			vict->set_class(class_id);
			break;
		}
		case 32:
			// Флаг для морталов с привилегиями
			if (!privilege::IsImpl(ch) && !ch->IsFlagged(EPrf::kCoderinfo)) {
				SendMsgToChar("Вы не столь Божественны, как вам кажется!\r\n", ch);
				return 0;
			}
			if (on_off_mode) {
				SET_BIT(vict->player_specials->saved.GodsLike, EGf::kDemigod);
			} else {
				REMOVE_BIT(vict->player_specials->saved.GodsLike, EGf::kDemigod);
			}
			break;
		case 33:
			if (is_number(val_arg)) {
				rvnum = atoi(val_arg);
				if (GetRoomRnum(rvnum) != kNowhere) {
					GET_LOADROOM(vict) = rvnum;
					snprintf(output, sizeof(output), "%s будет входить в игру из комнаты #%d.",
							GET_NAME(vict), GET_LOADROOM(vict));
				} else {
					SendMsgToChar
						("Прежде чем кого-то куда-то поместить, надо это КУДА-ТО создать.\r\n"
						 "Скажите Стрибогу - пусть зоны рисует, а не пьянствует.\r\n", ch);
					return (0);
				}
			} else {
				SendMsgToChar("Должен быть виртуальный номер комнаты.\r\n", ch);
				return (0);
			}
			break;
		case 34: on_off_mode ? vict->SetFlag(EPrf::kColor1) : vict->UnsetFlag(EPrf::kColor1);
			on_off_mode ? vict->SetFlag(EPrf::kColor2) : vict->UnsetFlag(EPrf::kColor2);
			break;
		case 35:
			SendMsgToChar("Самое то чтоб поломать мад!\r\n", ch);
			return 0;
			break;
		case 36:
			if (!privilege::IsImpl(ch) && !ch->IsFlagged(EPrf::kCoderinfo) && ch != vict) {
				SendMsgToChar("Давайте не будем экспериментировать.\r\n", ch);
				return (0);
			}
			if (privilege::IsImpl(vict) && ch != vict && !privilege::IsOwner(ch)) {
				SendMsgToChar("Вы не можете ЭТО изменить.\r\n", ch);
				return (0);
			}
			if (!Password::check_password(vict, val_arg)) {
				SendMsgToChar(ch, "%s\r\n", Password::BAD_PASSWORD);
				return 0;
			}
			Password::set_password(vict, val_arg);
			Password::send_password(GET_EMAIL(vict), val_arg, std::string(GET_NAME(vict)));
			AddKarma(vict, fmt::format("{} заменен пароль богом.", GET_PAD(vict, 2)), GET_NAME(ch));
			snprintf(output, sizeof(output), "Пароль изменен на '%s'.", val_arg);
			break;
		case 37: on_off_mode ? vict->SetFlag(EPlrFlag::kNoDelete) : vict->UnsetFlag(EPlrFlag::kNoDelete);
			break;
		case 38:
			if ((i = search_block(val_arg, genders, false)) < 0) {
				SendMsgToChar
					("Может быть 'мужчина', 'женщина', или 'бесполое'(а вот это я еще не оценил :).\r\n", ch);
				return (0);
			}
			vict->set_sex(static_cast<EGender>(i));
			break;

		case 39:        // set age
			if (value < 2 || value > 200)    // Arbitrary limits.
			{
				SendMsgToChar("Поддерживаются возрасты от 2 до 200.\r\n", ch);
				return (0);
			}
			/*
		 * NOTE: May not display the exact age specified due to the integer
		 * division used elsewhere in the code.  Seems to only happen for
		 * some values below the starting age (17) anyway. -gg 5/27/98
		 */
			vict->player_data.time.birth = time(nullptr) - ((value - 17) * kSecsPerMudYear);
			break;

		case 40:        // Blame/Thank Rick Glover. :)
			GET_HEIGHT(vict) = value;
			affect_total(vict);
			break;

		case 41: GET_WEIGHT(vict) = value;
			affect_total(vict);
			break;

		case 42:
			if (on_off_mode) {
				SET_BIT(vict->player_specials->saved.GodsLike, EGf::kGodsLike);
				if (sscanf(val_arg, "%s %d", npad[0], &i) != 0)
					punishments::Get(vict, punishments::EType::kGcurse).duration = (i > 0) ? time(nullptr) + i * 60 * 60 : MAX_TIME;
				else
					punishments::Get(vict, punishments::EType::kGcurse).duration = 0;
				mudlog(fmt::format("{} установил GUDSLIKE персонажу {}.", GET_NAME(ch), GET_NAME(vict)), BRF, kLvlImplementator, SYSLOG, 0);

			} else {
				REMOVE_BIT(vict->player_specials->saved.GodsLike, EGf::kGodsLike);
			}
			break;
		case 43:
			if (on_off_mode) {
				SET_BIT(vict->player_specials->saved.GodsLike, EGf::kGodscurse);
				if (sscanf(val_arg, "%s %d", npad[0], &i) != 0) {
					punishments::Get(vict, punishments::EType::kGcurse).duration = (i > 0) ? time(nullptr) + i * 60 * 60 : MAX_TIME;
				} else {
					punishments::Get(vict, punishments::EType::kGcurse).duration = 0;
				}
			} else {
				REMOVE_BIT(vict->player_specials->saved.GodsLike, EGf::kGodscurse);
			}
			break;
		case 44:
			if (ch->IsFlagged(EPrf::kCoderinfo) || privilege::IsImpl(ch))
				GET_OLC_ZONE(vict) = value;
			else {
				SendMsgToChar("Слишком низкий уровень чтоб раздавать права OLC.\r\n", ch);
			}
			break;

		case 45:
			// изменение имени !!!

			if ((i = sscanf(val_arg, "%s %s %s %s %s %s", npad[0], npad[1], npad[2], npad[3], npad[4], npad[5])) != 6) {
				SendMsgToChar(fmt::format("Требуется указать 6 падежей, найдено {}\r\n", i), ch);
				return (0);
			}

			if (*npad[0] == '*')    // Only change pads
			{
				for (i = grammar::ECase::kGen; i <= grammar::ECase::kLastCase; i++)
					if (!_parse_name(npad[i], npad[i])) {
						vict->player_data.PNames[i] = std::string(npad[i]);
					}
				SendMsgToChar("Произведена замена падежей.\r\n", ch);
			} else {
				for (i = grammar::ECase::kFirstCase; i <= grammar::ECase::kLastCase; i++) {
					if (static_cast<int>(native_text::char_count(npad[i])) < kMinNameLength || static_cast<int>(native_text::char_count(npad[i])) > kMaxNameLength) {
						SendMsgToChar(fmt::format("Падеж номер {} некорректен.\r\n", ++i), ch);
						return (0);
					}
				}

				if (_parse_name(npad[0], npad[0]) ||
					static_cast<int>(native_text::char_count(npad[0])) < kMinNameLength ||
					static_cast<int>(native_text::char_count(npad[0])) > kMaxNameLength ||
					!IsNameAvailable(npad[0])) {
					SendMsgToChar("Некорректное имя.\r\n", ch);
					return (0);
				}

				if ((GetPlayerIdByName(npad[0]) >= 0) && !vict->IsFlagged(EPlrFlag::kDeleted)) {
					SendMsgToChar("Это имя совпадает с именем другого персонажа.\r\n"
								  "Для исключения различного рода недоразумений имя отклонено.\r\n", ch);
					return (0);
				}
				// выносим из листа неодобренных имен, если есть
				NewNames::remove(vict);

				ptnum = GetPlayerTablePosByName(GET_NAME(vict));
				if (ptnum < 0)
					return (0);

				if (!vict->IsFlagged(EPlrFlag::kFrozen)
					&& !vict->IsFlagged(EPlrFlag::kDeleted)
					&& !privilege::IsImmortal(vict)) {
					TopPlayer::Remove(vict);
				}

				for (i = grammar::ECase::kFirstCase; i <= grammar::ECase::kLastCase; i++) {
					if (!_parse_name(npad[i], npad[i])) {
						vict->player_data.PNames[i] = std::string(npad[i]);
					}
				}
				const std::string rename_note = fmt::format("Name changed from {} to {}", GET_NAME(vict), npad[0]);
				vict->set_name(npad[0]);
				AddKarma(vict, rename_note, GET_NAME(ch));

				if (!vict->IsFlagged(EPlrFlag::kFrozen)
					&& !vict->IsFlagged(EPlrFlag::kDeleted)
					&& !privilege::IsImmortal(vict)) {
					TopPlayer::Refresh(vict);
				}

				player_table.SetName(ptnum, npad[0]);

				return_code = 2;
				vict->SetFlag(EPlrFlag::kCrashSave);
			}
			break;

		case 46:

			npad[1][0] = '\0';
			if (sscanf(val_arg, "%d %s %[^\n]", &ptnum, npad[0], npad[1]) != 3) {
				if (sscanf(val_arg, "%d %s", &ptnum, npad[0]) != 2) {
					SendMsgToChar("Формат : set <имя> trgquest <quest_num> <on|off> <строка данных>\r\n", ch);
					return 0;
				}
			}

			if (!str_cmp(npad[0], "off") || !str_cmp(npad[0], "выкл")) {
				if (!vict->quested_remove(ptnum)) {
					act("$N не выполнял$G этого квеста.", false, ch, nullptr, vict, kToChar);
					return 0;
				}
			} else if (!str_cmp(npad[0], "on") || !str_cmp(npad[0], "вкл")) {
				vict->quested_add(vict, ptnum, npad[1]);
			} else {
				SendMsgToChar("Требуется on или off.\r\n", ch);
				return 0;
			}
			break;

		case 47:

			if (sscanf(val_arg, "%d %s", &ptnum, npad[0]) != 2) {
				SendMsgToChar("Формат : set <имя> mkill <MobVnum> <off|num>\r\n", ch);
				return (0);
			}
			if (!str_cmp(npad[0], "off") || !str_cmp(npad[0], "выкл"))
				vict->mobmax_remove(ptnum);
			else if ((j = atoi(npad[0])) > 0) {
				if ((c = vict->mobmax_get(ptnum)) != j)
					vict->mobmax_add(vict, ptnum, j - c, MobMax::get_level_by_vnum(ptnum));
				else {
					act("$N убил$G именно столько этих мобов.", false, ch, nullptr, vict, kToChar);
					return (0);
				}
			} else {
				SendMsgToChar("Требуется off или значение больше 0.\r\n", ch);
				return (0);
			}
			break;

		case 48: return (0);
			break;

		case 49: reason = one_argument(val_arg, num);
			if (!*num) {
				SendMsgToChar(ch, "Укажите срок наказания.\r\n");
				return (0); // return(0) обходит запись в файл в do_set
			}
			if (!str_cmp(num, "0")) {
				if (!punishments::SetHell(ch, vict, reason, times)) {
					return (0);
				}
				return (1);
			}
			times = atol(num);
			if (times == 0) {
				SendMsgToChar(ch, "Срок указан неверно.\r\n");
				return (0);
			} else {
				if (!punishments::SetHell(ch, vict, reason, times))
					return (0);
			}
			break;
		case 50:
			if (IsValidEmail(val_arg)) {
				utils::ConvertToLow(val_arg);
				AddKarma(vict, fmt::format("Email changed from {} to {}", GET_EMAIL(vict), val_arg), GET_NAME(ch));
				strncpy(GET_EMAIL(vict), val_arg, 127);
				*(GET_EMAIL(vict) + 127) = '\0';
			} else {
				SendMsgToChar("Wrong E-Mail.\r\n", ch);
				return (0);
			}
			break;

		case 51:
			// Выставляется род для РС
			rod = (*val_arg);
			if (rod != '0' && rod != '1') {
				SendMsgToChar("Не было таких на земле русской!\r\n", ch);
				SendMsgToChar("0 - Язычество, 1 - Христианство\r\n", ch);
				return (0);
			} else {
				GET_RELIGION(vict) = rod - '0';
			}
			break;

		case 52:
			// Отдельный лог команд персонажа
			if (on_off_mode) {
				SET_BIT(vict->player_specials->saved.GodsLike, EGf::kPerslog);
			} else {
				REMOVE_BIT(vict->player_specials->saved.GodsLike, EGf::kPerslog);
			}
			break;

		case 53: reason = one_argument(val_arg, num);
			if (!*num) {
				SendMsgToChar(ch, "Укажите срок наказания.\r\n");
				return (0); // return(0) обходит запись в файл в do_set
			}
			if (!str_cmp(num, "0")) {
				if (!punishments::SetMute(ch, vict, reason, times)) {
					return (0);
				}
				return (1);
			}
			times = atol(num);
			if (times == 0) {
				SendMsgToChar(ch, "Срок указан не верно.\r\n");
				return (0);
			} else {
				if (!punishments::SetMute(ch, vict, reason, times))
					return (0);
			}
			break;

		case 54: reason = one_argument(val_arg, num);
			if (!*num) {
				SendMsgToChar(ch, "Укажите срок наказания.\r\n");
				return (0); // return(0) обходит запись в файл в do_set
			}
			if (!str_cmp(num, "0")) {
				if (!punishments::SetDumb(ch, vict, reason, times)) {
					return (0);
				}
				return (1);
			}
			times = atol(num);
			if (times == 0) {
				SendMsgToChar(ch, "Срок указан не верно.\r\n");
				return (0);
			} else {
				if (!punishments::SetDumb(ch, vict, reason, times))
					return (0);
			}
			break;
		case 55: {
			if (GetRealLevel(vict) >= kLvlImmortal && !privilege::IsImpl(ch) && !ch->IsFlagged(EPrf::kCoderinfo)) {
				SendMsgToChar("Кем вы себя возомнили?\r\n", ch);
				return 0;
			}
			reason = strdup(val_arg);
			if (reason && *reason) {
				skip_spaces(&reason);
				const std::string karma_source = fmt::format("add by {}", GET_NAME(ch));
				if (!strcmp(reason, "clear")) {
					if KARMA(vict)
						free(KARMA(vict));

					KARMA(vict) = nullptr;
					act("Вы отпустили $N2 все грехи.", false, ch, nullptr, vict, kToChar);
					AddKarma(vict, "Очистка грехов", GET_NAME(ch));

				} else AddKarma(vict, karma_source, reason);
			} else {
				SendMsgToChar("Формат команды: set [ file | player ] <character> karma <reason>\r\n", ch);
				return (0);
			}
			break;
		}

		case 56:      // Разрегистрация персонажа
			reason = one_argument(val_arg, num);
			if (!punishments::SetUnregister(ch, vict, reason, 0)) return (0);
			break;

		case 57:      // Установка флага палач
			reason = one_argument(val_arg, num);
			skip_spaces(&reason);
//			AddKarma(vict, fmt::format("executor {} by {}", on_off_mode ? "on" : "off", GET_NAME(ch)).c_str(), reason);
			if (on_off_mode) {
				vict->SetFlag(EPrf::kExecutor);
			} else {
				vict->UnsetFlag(EPrf::kExecutor);
			}
			break;

		case 58: on_off_mode ? vict->SetFlag(EPlrFlag::kKiller) : vict->UnsetFlag(EPlrFlag::kKiller);
			break;
		case 59: { // флаг реморта
			if (value > 1 && value <= kMaxRemort) {
				const std::string remort_note =
					fmt::format("Иммортал {} установил реморт {}  для игрока {} ", GET_NAME(ch), value, GET_NAME(vict));
				AddKarma(vict, remort_note, GET_NAME(ch));
				AddKarma(ch, remort_note, GET_NAME(vict));
				vict->set_remort(value);
				SendMsgToGods(remort_note.c_str());
			} else {
				SendMsgToChar(ch, "Неправильно указан реморт.\r\n");
			}
			break;
		}
		case 60: // флаг тестера
			if (!str_cmp(val_arg, "off") || !str_cmp(val_arg, "выкл")) {
				REMOVE_BIT(vict->player_specials->saved.GodsLike, EGf::kAllowTesterMode);
				vict->UnsetFlag(EPrf::kTester); // обнулим реж тестер
				mudlog(fmt::format("{} убрал флаг тестера для игрока {}", GET_NAME(ch), GET_NAME(vict)), BRF, kLvlImmortal, SYSLOG, true);
			} else {
				SET_BIT(vict->player_specials->saved.GodsLike, EGf::kAllowTesterMode);
				mudlog(fmt::format("{} установил флаг тестера для игрока {}", GET_NAME(ch), GET_NAME(vict)), BRF, kLvlImmortal, SYSLOG, true);
				//			send_to_gods(buf);
			}
			break;
		case 61: on_off_mode ? vict->SetFlag(EPlrFlag::kAutobot) : vict->UnsetFlag(EPlrFlag::kAutobot);
			break;
		case 62: {
			char cur_id[64] = {0}; long amt = 0;
			if (sscanf(val_arg, "%63s %ld", cur_id, &amt) == 2 && MUD::Currencies().FindAvailableItem(cur_id).GetId() >= 0) {
				currencies::SetHand(*vict, cur_id, amt, true, true);
			} else {
				SendMsgToChar("Формат: set <имя> currency <id_валюты> <количество>.\r\n", ch);
			}
			break;
		}
		case 63: // флаг скриптера
			if (!str_cmp(val_arg, "off") || !str_cmp(val_arg, "выкл")) {
				vict->UnsetFlag(EPlrFlag::kScriptWriter);
				AddKarma(vict, "Снятие флага скриптера", GET_NAME(ch));
				mudlog(fmt::format("{} убрал флаг скриптера для игрока {}", GET_NAME(ch), GET_NAME(vict)), BRF, kLvlImmortal, SYSLOG, true);
				return (1);
			} else if (!str_cmp(val_arg, "on") || !str_cmp(val_arg, "вкл")) {
				vict->SetFlag(EPlrFlag::kScriptWriter);
				AddKarma(vict, "Установка флага скриптера", GET_NAME(ch));
				mudlog(fmt::format("{} установил  флаг скриптера для игрока {}", GET_NAME(ch), GET_NAME(vict)), BRF, kLvlImmortal, SYSLOG, true);
				return (1);
			} else {
				SendMsgToChar(ch, "Значение может быть только on/off или вкл/выкл.\r\n");
				return (0); // не пишем в пфайл ничего
			}
			break;
		case 64: on_off_mode ? vict->SetFlag(EPlrFlag::kSpamer) : vict->UnsetFlag(EPlrFlag::kSpamer);
			break;
		case 65: { // спрятать отображение славы
			if (!str_cmp(val_arg, "on") || !str_cmp(val_arg, "вкл")) {
				GloryConst::glory_hide(vict, true);
			} else {
				GloryConst::glory_hide(vict, false);
			}
			break;
		}
		case 66: { // идентификатор чата телеграма

			unsigned long int id = strtoul(val_arg, nullptr, 10);
			if (!ch->IsNpc() && id != 0) {
				SendMsgToChar(fmt::format("Telegram chat_id изменен с {} на {}\r\n", vict->player_specials->saved.telegram_id, id), ch);
				vict->setTelegramId(id);
			} else
				SendMsgToChar("Ошибка, указано неверное число или персонаж.\r\n", ch);
			break;
		}
		case 67: {
			char cur_id[64] = {0}; long amt = 0;
			if (sscanf(val_arg, "%63s %ld", cur_id, &amt) == 2 && MUD::Currencies().FindAvailableItem(cur_id).GetId() >= 0) {
				currencies::SetBank(*vict, cur_id, amt, true, true);
			} else {
				SendMsgToChar("Формат: set <имя> currency_bank <id_валюты> <количество>.\r\n", ch);
			}
			break;
		}
		case 68: {
			auto tmpval = (EPosition) value;
			if (tmpval > EPosition::kDead && tmpval < EPosition::kLast) {
				char position_name[kMaxInputLength];
				sprinttype(value, position_types, position_name);
				SendMsgToChar(fmt::format("Для персонажа {} установлена позиция: {}.\r\n", GET_NAME(vict), position_name), ch);
				vict->SetPosition(tmpval);
			} else {
				const auto msg = fmt::format("Позиция может принимать значения от {} до {}.\r\n",
											 static_cast<int>(EPosition::kPerish), static_cast<int>(EPosition::kStand));
				SendMsgToChar(msg, ch);
				return 0;
			}
			break;
		}
		case 69: // флаг скилл тестера
			if (!str_cmp(val_arg, "off") || !str_cmp(val_arg, "выкл")) {
				REMOVE_BIT(vict->player_specials->saved.GodsLike, EGf::kSkillTester);
				mudlog(fmt::format("{} убрал флаг &Rскилл тестера&n для игрока {}", GET_NAME(ch), GET_NAME(vict)), BRF, kLvlImmortal, SYSLOG, true);
			} else {
				SET_BIT(vict->player_specials->saved.GodsLike, EGf::kSkillTester);
				mudlog(fmt::format("{} установил флаг &Rскилл тестера&n для игрока {}", GET_NAME(ch), GET_NAME(vict)), BRF, kLvlImmortal, SYSLOG, true);
			}
			break;
		case 70: //quest
			vict->complete_quest(value);
			SendMsgToChar(ch, "Добавил игроку %s выполнение квеста %d\r\n", GET_NAME(vict), value);
			break;
		default: SendMsgToChar("Не могу установить это!\r\n", ch);
			return (0);
	}

	strcat(output, "\r\n");
	SendMsgToChar(utils::CAP(output), ch);
	return (return_code);
}

void RenamePlayer(CharData *ch, char *oname) {
	char filename[kMaxInputLength], ofilename[kMaxInputLength];

	// 1) Rename(if need) char and pkill file - directly
	log("Rename char %s->%s", GET_NAME(ch), oname);
	get_filename(oname, ofilename, sizeof(ofilename), kPlayersFile);
	get_filename(GET_NAME(ch), filename, sizeof(filename), kPlayersFile);
	rename(ofilename, filename);

	ch->save_char();

	// 2) Rename all other files
	get_filename(oname, ofilename, sizeof(ofilename), kTextCrashFile);
	get_filename(GET_NAME(ch), filename, sizeof(filename), kTextCrashFile);
	rename(ofilename, filename);

	get_filename(oname, ofilename, sizeof(ofilename), kTimeCrashFile);
	get_filename(GET_NAME(ch), filename, sizeof(filename), kTimeCrashFile);
	rename(ofilename, filename);

	get_filename(oname, ofilename, sizeof(ofilename), kAliasFile);
	get_filename(GET_NAME(ch), filename, sizeof(filename), kAliasFile);
	rename(ofilename, filename);

	get_filename(oname, ofilename, sizeof(ofilename), kScriptVarsFile);
	get_filename(GET_NAME(ch), filename, sizeof(filename), kScriptVarsFile);
	rename(ofilename, filename);

	// хранилища
	Depot::rename_char(ch);
	get_filename(oname, ofilename, sizeof(ofilename), kPersDepotFile);
	get_filename(GET_NAME(ch), filename, sizeof(filename), kPersDepotFile);
	rename(ofilename, filename);
	get_filename(oname, ofilename, sizeof(ofilename), kPurgeDepotFile);
	get_filename(GET_NAME(ch), filename, sizeof(filename), kPurgeDepotFile);
	rename(ofilename, filename);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
