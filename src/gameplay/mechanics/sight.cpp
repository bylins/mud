/**
\file sight.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 11.09.2024.
\brief Mechanics of sight.
*/

#include "engine/network/msdp/msdp_notifications.h"
#include "engine/network/msdp/msdp_view_ids.h"
#include "engine/core/char_movement.h"
#include "gameplay/affects/obj_affects.h"
#include "utils/native_text.h"
#include "engine/core/target_resolver.h"
#include "sight.h"
#include "gameplay/mechanics/identify.h"
#include "gameplay/mechanics/hide.h"
#include "gameplay/mechanics/minions.h"
#include "administration/privilege.h"
#include "gameplay/economics/currencies.h"
#include "utils/grammar/gender.h"
#include "utils/grammar/cases.h"
#include "utils/grammar/declensions.h"
#include "gameplay/mechanics/mount.h"
#include "gameplay/mechanics/magic_item.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/affects/affect_messages.h"
#include "gameplay/affects/room_affect_messages.h"

#include <fmt/format.h>
#include <fmt/ranges.h>   // fmt::join

#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/db/description.h"
#include "engine/ui/color.h"
#include "engine/db/global_objects.h"
#include "engine/core/utils_char_obj.inl"
#include "dungeons.h"
#include "gameplay/crafting/mining.h"
#include "depot.h"
#include "liquid.h"
#include "engine/ui/modify.h"
#include "engine/ui/mapsystem.h"
#include "gameplay/clans/house.h"
#include "gameplay/skills/pick.h"
#include "engine/db/obj_prototypes.h"
#include "stable_objs.h"
#include "weather.h"
#include "gameplay/mechanics/illumination.h"
#include "gameplay/mechanics/awake.h"

namespace sight {

#define TAG_NIGHT       "<night>"
#define TAG_DAY         "<day>"
#define TAG_WINTERNIGHT "<winternight>"
#define TAG_WINTERDAY   "<winterday>"
#define TAG_SPRINGNIGHT "<springnight>"
#define TAG_SPRINGDAY   "<springday>"
#define TAG_SUMMERNIGHT "<summernight>"
#define TAG_SUMMERDAY   "<summerday>"
#define TAG_AUTUMNNIGHT "<autumnnight>"
#define TAG_AUTUMNDAY   "<autumnday>"

#define MAX_FIRES 6
const char *Fires[MAX_FIRES] = {"тлеет небольшая кучка угольков",
								"тлеет небольшая кучка угольков",
								"еле-еле теплится огонек",
								"догорает небольшой костер",
								"весело трещит костер",
								"ярко пылает костер"
};

const char *ObjState[8][2] = {{"рассыпается", "рассыпается"},
							  {"плачевно", "в плачевном состоянии"},
							  {"плохо", "в плохом состоянии"},
							  {"неплохо", "в неплохом состоянии"},
							  {"средне", "в рабочем состоянии"},
							  {"хорошо", "в хорошем состоянии"},
							  {"очень хорошо", "в очень хорошем состоянии"},
							  {"великолепно", "в великолепном состоянии"}
};

void list_obj_to_char(const ObjData::obj_list_t &list, CharData *ch, int mode, int show);
void do_auto_exits(CharData *ch);
void list_char_to_char_thing(const RoomData::people_t &list, CharData *ch);
bool paste_description(char *string, const char *tag, int need, std::string &out);
void look_at_char(CharData *i, CharData *ch);
std::string AddLeadingStringSpace(const std::string& text);
char *diag_obj_to_char(ObjData *obj, int mode);
void ListOneChar(CharData *i, CharData *ch, ESkill mode);

char *diag_weapon_to_char(const CObjectPrototype *obj, int show_wear);
std::string diag_armor_type_to_char(const ObjData *obj);
char *diag_timer_to_char(const ObjData *obj);
bool put_delim(std::stringstream &out, bool delim);
char *diag_uses_to_char(ObjData *obj, CharData *ch);
char *diag_shot_to_char(ObjData *obj, CharData *ch);
const char *diag_obj_timer(const ObjData *obj);

bool CanSeeAffect(const CharData *viewer, const CharData *target, EAffect affect) {
	if (!AFF_FLAGGED(target, affect)) {
		return false;
	}
	return !affects::AffectFlagsByType(affect).get(EAffFlag::kAfNeedsDetectMagic)
		|| AFF_FLAGGED(viewer, EAffect::kDetectMagic);
}

std::string BuildCompactShieldSuffix(const CharData *viewer, const CharData *target) {
	const auto mode = viewer->GetBriefShieldsMode();
	if (mode != EBriefShieldsMode::kCompact && mode != EBriefShieldsMode::kCompressed) {
		return std::string();
	}

	std::string result;
	auto append = [&result, viewer, target](EAffect affect) {
		if (!CanSeeAffect(viewer, target, affect)) {
			return;
		}
		const auto &tag = affects::AffectMsgRaw(affect, affects::EAffectMsgType::kLookTag);
		if (tag.empty()) {
			return;
		}
		if (!result.empty()) {
			result += " ";
		}
		result += tag;
	};

	// Both compact modes hide the ward/shield lines (ShowAffectAuras).
	append(EAffect::kFireShield);
	append(EAffect::kAirShield);
	append(EAffect::kIceShield);
	append(EAffect::kShadowCloak);
	append(EAffect::kMagicGlass);
	// Compressed mode also hides the cocoon/glow line and the aura line, so every affect on those lines
	// needs a tag here, or the viewer loses it.
	if (mode == EBriefShieldsMode::kCompressed) {
		append(EAffect::kGodsShield);
		if (AFF_FLAGGED(target, EAffect::kSanctuary)) {
			append(EAffect::kSanctuary);
		} else {
			append(EAffect::kPrismaticAura);
		}
		append(EAffect::kBrokenChains);
		append(EAffect::kForcesOfEvil);
	}

	return result.empty() ? std::string() : std::string(" (") + result + ")";
}

namespace {

void AppendCompactShieldSuffix(std::string &text, const CharData *viewer, const CharData *target) {
	const auto suffix = BuildCompactShieldSuffix(viewer, target);
	if (suffix.empty()) {
		return;
	}

	const std::string newline = "\r\n";
	if (text.size() >= newline.size()
		&& text.compare(text.size() - newline.size(), newline.size(), newline) == 0) {
		text.insert(text.size() - newline.size(), suffix);
	} else {
		text += suffix;
	}
}

} // namespace

void look_at_room(CharData *ch, int ignore_brief) {
	if (!ch->desc)
		return;
	ch->desc->msdp_update_room_view();
	if (is_dark(ch->in_room) && !CanSeeInDark(ch) && !CanUseFeat(ch, EFeat::kDarkReading)) {
		SendMsgToChar("Слишком темно...\r\n", ch);
		show_glow_objs(ch);
		return;
	} else if (AFF_FLAGGED(ch, EAffect::kBlind)) {
		SendMsgToChar("Вы все еще слепы...\r\n", ch);
		return;
	} else if (ch->GetPosition() < EPosition::kSleep) {
		return;
	}
	ch->desc->msdp_report("ROOM");
	if (ch->IsFlagged(EPrf::kDrawMap) && !ch->IsFlagged(EPrf::kBlindMode)) {
		MapSystem::print_map(ch);
	} else if (ch->desc->snoop_by
		&& ch->desc->snoop_by->snoop_with_map
		&& ch->desc->snoop_by->character) {
		ch->map_print_to_snooper(ch->desc->snoop_by->character.get());
	}

	SendMsgToChar("&C", ch);

	// имя комнаты бывает нулевым (конструктор RoomData ставит nullptr), а fmt на нулевом
	// char* бросает исключение -- печатаем пустую строку, как printf печатал "(null)"
	const char *room_name = world[ch->in_room]->name ? world[ch->in_room]->name : "";
	if (!ch->IsNpc() && (ch->IsFlagged(EPrf::kRoomFlags) || InTestZone(ch))) {
		// иммам рандомная * во флагах ломает мапер грят
		const bool has_flag = ROOM_FLAGGED(ch->in_room, ERoomFlag::kBfsMark) ? true : false;
		world[ch->in_room]->unset_flag(ERoomFlag::kBfsMark);

		char room_flags[kMaxInputLength];
		world[ch->in_room]->flags_sprint(room_flags, sizeof(room_flags), ";");
		SendMsgToChar(fmt::format("[{}] {} [{}]", GET_ROOM_VNUM(ch->in_room), room_name, room_flags), ch);

		if (has_flag) {
			world[ch->in_room]->set_flag(ERoomFlag::kBfsMark);
		}
	} else {
		if (ch->IsFlagged(EPrf::kMapper) && !ch->IsFlagged(EPlrFlag::kScriptWriter)
			&& !ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoMapper)) {
			RoomVnum rvn;
			if (zone_table[world[ch->in_room]->zone_rn].copy_from_zone > 0) {
				rvn = zone_table[world[ch->in_room]->zone_rn].copy_from_zone * 100 + world[ch->in_room]->vnum % 100;
			} else {
				rvn =  world[ch->in_room]->vnum;
			}
			SendMsgToChar(fmt::format("{} [{}]", room_name, rvn), ch);
		} else
			SendMsgToChar(room_name, ch);
	}

	SendMsgToChar("&w\r\n", ch);

	if (is_dark(ch->in_room) && !ch->IsFlagged(EPrf::kHolylight)) {
		SendMsgToChar("Слишком темно...\r\n", ch);
	} else if ((!ch->IsNpc() && !ch->IsFlagged(EPrf::kBrief)) || ignore_brief || ROOM_FLAGGED(ch->in_room, ERoomFlag::kDeathTrap)) {
		msdp::SendGame(ch, msdp::Category::kRoom, RoomDescription(ch));
	}

	if (ch->IsFlagged(EPrf::kAutoexit) && !ch->IsFlagged(EPlrFlag::kScriptWriter)) {
		do_auto_exits(ch);
	}

	// Отображаем аффекты комнаты. После автовыходов чтобы не ломать популярный маппер.
	// Описания живут в spell_msg.xml под ключами kRoomAffect{Visible,Invisible,SelfInvisible}
	// (issue.sight-fmt); RoomAffectsText выбирает нужный по флагам ch.
	if (const auto text = RoomAffectsText(ch, true); !text.empty()) {
		SendMsgToChar(text, ch);
	}

	if (const auto text = RoomEnvironmentText(ch); !text.empty()) {
		SendMsgToChar(text, ch);
	}
	SendMsgToChar("&Y&q", ch);
	// issue.runestones phase 3: the runestone now shows itself as a physical object in the room
	// contents below (no registry-driven room-presence hack needed).
	list_obj_to_char(world[ch->in_room]->contents, ch, 0, false);
	list_char_to_char_thing(world[ch->in_room]->people, ch);  //добавим отдельный вызов если моб типа предмет выводим желтым
	SendMsgToChar("&R&q", ch);
	list_char_to_char(world[ch->in_room]->people, ch);
	SendMsgToChar("&Q&n", ch);

	// вход в новую зону
	if (!ch->IsNpc()) {
		ZoneRnum inroom = world[ch->in_room]->zone_rn;
		if (zone_table[world[ch->get_from_room()]->zone_rn].vnum != zone_table[inroom].vnum) {
			if (ch->IsFlagged(EPrf::kShowZoneNameOnEnter))
				print_zone_info(ch);
			if ((ch->GetLevel() < kLvlImmortal) && !ch->get_master())
				++zone_table[inroom].traffic;
			if (zone_table[inroom].first_enter.empty()) {
				zone_table[inroom].first_enter = ch->get_master() ? ch->get_master()->get_name() : ch->get_name();
			}
			if (zone_table[world[ch->get_from_room()]->zone_rn].vnum >= dungeons::kZoneStartDungeons
				&& zone_table[inroom].vnum < dungeons::kZoneStartDungeons) {
				SendMsgToChar("&GВы покинули зазеркалье.\r\n&n", ch);
//				dungeons::SwapObjectDungeon(ch); перенесено на закрытие данжа
			}
		}
	}
}

std::string RoomEnvironmentText(CharData *ch) {
	std::string text;
	if (world[ch->in_room]->fires) {
		text += fmt::format("&rВ центре {}.&w\r\n", Fires[MIN(world[ch->in_room]->fires, MAX_FIRES - 1)]);
	}

	if (world[ch->in_room]->holes) {
		const int ar = round_up(world[ch->in_room]->holes / kHolesTime);
		text += fmt::format("&yЗдесь выкопана ямка глубиной примерно в {} аршин{}.&w\r\n",
								  ar, (ar == 1 ? "" : (ar < 5 ? "а" : "ов")));
	}

	if (ch->in_room != kNowhere && !ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoWeather)
		&& !ROOM_FLAGGED(ch->in_room, ERoomFlag::kIndoors)) {
		std::string ground;
		switch (real_sector(ch->in_room)) {
			case ESector::kFieldSnow:
			case ESector::kForestSnow:
			case ESector::kHillsSnow:
			case ESector::kMountainSnow: ground = "&WСнежный ковер лежит у вас под ногами.&w\r\n";
				break;
			case ESector::kFieldRain:
			case ESector::kForestRain:
			case ESector::kHillsRain: ground = "&KВы просто увязаете в грязи.&w\r\n";
				break;
			case ESector::kThickIce: ground = "&BУ вас под ногами толстый лед.&w\r\n";
				break;
			case ESector::kNormalIce: ground = "&BУ вас под ногами достаточно толстый лед.&w\r\n";
				break;
			case ESector::kThinIce: ground = "&CТоненький ледок вот-вот проломится под вами.&w\r\n";
				break;
		};
		text += ground;
	}
	return text;
}

void show_glow_objs(CharData *ch) {
	unsigned cnt = 0;
	for (auto obj : world[ch->in_room]->contents) {
		if (obj->has_flag(EObjFlag::kGlow)) {
			++cnt;
			if (cnt > 1) {
				break;
			}
		}
	}
	if (!cnt) return;

	const char *str = cnt > 1 ?
					  "Вы видите очертания каких-то блестящих предметов.\r\n" :
					  "Вы видите очертания какого-то блестящего предмета.\r\n";
	SendMsgToChar(str, ch);
}

std::string RoomDescription(CharData *ch) {
	if (is_dark(ch->in_room) && !ch->IsFlagged(EPrf::kHolylight)) {
		return {};
	}
	std::string description = GlobalObjects::descriptions().get(world[ch->in_room]->description_num);
	if (description.empty()) {
		return {};
	}
	bool found = false;
	auto *string = description.data();
	char *pos;
	if ((pos = strchr(string, '<')))
		*pos = '\0';
	std::string text = string;
	if (pos)
		*pos = '<';

	found = found || paste_description(string, TAG_WINTERNIGHT,
									   (weather_info.season == ESeason::kWinter
										   && (weather_info.sunlight == kSunSet || weather_info.sunlight == kSunDark)), text);
	found = found || paste_description(string, TAG_WINTERDAY,
									   (weather_info.season == ESeason::kWinter
										   && (weather_info.sunlight == kSunRise
											   || weather_info.sunlight == kSunLight)), text);
	found = found || paste_description(string, TAG_SPRINGNIGHT,
									   (weather_info.season == ESeason::kSpring
										   && (weather_info.sunlight == kSunSet || weather_info.sunlight == kSunDark)), text);
	found = found || paste_description(string, TAG_SPRINGDAY,
									   (weather_info.season == ESeason::kSpring
										   && (weather_info.sunlight == kSunRise
											   || weather_info.sunlight == kSunLight)), text);
	found = found || paste_description(string, TAG_SUMMERNIGHT,
									   (weather_info.season == ESeason::kSummer
										   && (weather_info.sunlight == kSunSet || weather_info.sunlight == kSunDark)), text);
	found = found || paste_description(string, TAG_SUMMERDAY,
									   (weather_info.season == ESeason::kSummer
										   && (weather_info.sunlight == kSunRise
											   || weather_info.sunlight == kSunLight)), text);
	found = found || paste_description(string, TAG_AUTUMNNIGHT,
									   (weather_info.season == ESeason::kAutumn
										   && (weather_info.sunlight == kSunSet || weather_info.sunlight == kSunDark)), text);
	found = found || paste_description(string, TAG_AUTUMNDAY,
									   (weather_info.season == ESeason::kAutumn
										   && (weather_info.sunlight == kSunRise
											   || weather_info.sunlight == kSunLight)), text);
	found = found || paste_description(string, TAG_NIGHT,
									   (weather_info.sunlight == kSunSet || weather_info.sunlight == kSunDark), text);
	found = found || paste_description(string, TAG_DAY,
									   (weather_info.sunlight == kSunRise || weather_info.sunlight == kSunLight), text);

	// Trim any LF/CRLF at the end of description
	while (!text.empty() && text.back() == '\n') {
		text.pop_back();
		if (!text.empty() && text.back() == '\r') {
			text.pop_back();
		}
	}

	text += "\r\n";
	return text;
}

/*
 * Given the argument "look at <target>", figure out what object or char
 * matches the target.  First, see if there is another char in the room
 * with the name.  Then check local objs for exdescs.
 *
 * Thanks to Angus Mezick <angus@EDGIL.CCMAIL.COMPUSERVE.COM> for the
 * suggested fix to this problem.
 * \return флаг если смотрим в клан-сундук, чтобы после осмотра не смотреть второй раз по look_in_obj
 */
bool look_at_target(CharData *ch, char *arg, int subcmd) {
	int bits, found = false, fnum, i = 0;
	CharData *found_char = nullptr;
	ObjData *found_obj = nullptr;
	const char *desc;
	char *what, whatp[kMaxInputLength], where[kMaxInputLength];
	int where_bits = EFind::kObjInventory | EFind::kObjRoom | EFind::kObjEquip | EFind::kCharInRoom | EFind::kObjExtraDesc;

	if (!ch->desc) {
		return false;
	}

	if (!*arg) {
		SendMsgToChar("На что вы так мечтаете посмотреть?\r\n", ch);
		return false;
	}

	half_chop(arg, whatp, where);
	what = whatp;
	const bool by_id = msdp::IsViewTarget(ch, what);

	if (isname(where, "земля комната room ground"))
		where_bits = EFind::kObjRoom | EFind::kCharInRoom;
	else if (isname(where, "инвентарь inventory"))
		where_bits = EFind::kObjInventory;
	else if (isname(where, "экипировка equipment"))
		where_bits = EFind::kObjEquip;

	bits = generic_find(what, where_bits, ch, &found_char, &found_obj);
	// Is the target a character?
	if (found_char != nullptr) {
		if (subcmd == kScmdLookHide && !check_moves(ch, kLookhideMoves))
			return false;
		look_at_char(found_char, ch);
		if (ch != found_char) {
			if (subcmd == kScmdLookHide && GetSkill(ch, ESkill::kPry) > 0) {
				fnum = number(1, MUD::Skill(ESkill::kPry).difficulty);
				found = CalcCurrentSkill(ch, ESkill::kPry, found_char);
				TrainSkill(ch, ESkill::kPry, found < fnum, found_char);
				if (!privilege::IsImmortal(ch))
					SetBattleLag(ch, 1);
				if (found >= fnum && (fnum < 100 || privilege::IsImmortal(ch)) && !privilege::IsImmortal(found_char))
					return false;
			}
			if (CanSee(found_char, ch))
				act("$n оглядел$g вас с головы до пят.", true, ch, nullptr, found_char, kToVict);
			act("$n посмотрел$g на $N3.", true, ch, nullptr, found_char, kToNotVict);
		}
		return false;
	}

	// Strip off "number." from 2.foo and friends.
	if (!(fnum = get_number(&what)) || by_id != msdp::IsViewTarget(ch, what)) {
		SendMsgToChar("Что осматриваем?\r\n", ch);
		return false;
	}
	// заглянуть в пентаграмму
	i = 0;
	if (!by_id && isname(whatp, "пентаграмма") && IS_SET(where_bits, EFind::kObjRoom)) {
		RoomRnum to_room = kNowhere;
		bool one_way = false;

		for (const auto &aff : world[ch->in_room]->affected) {
			if (room_affects::IsPortalAffect(aff->affect_type)) {
				if (aff->affect_type == room_affects::ERoomAffect::kNoPortalExit) {
					SendMsgToChar("Похоже, этого здесь нет!\r\n", ch);
					return false;
				}
				if (++i == fnum) {
					to_room = aff->modifier;
				}
				for (const auto &aff : world[to_room]->affected) {
					if (room_affects::IsPortalAffect(aff->affect_type)) {
						if (aff->affect_type == room_affects::ERoomAffect::kNoPortalExit) {
							one_way = true;
						}
					}
				}
			}
		}
		if (to_room != kNowhere) {
			const auto r = ch->in_room;
			SendMsgToChar("Приблизившись к пентаграмме, вы осторожно заглянули в нее.\r\n\r\n", ch);
			act("$n0 осторожно заглянул$g в пентаграмму.\r\n", true, ch, nullptr, nullptr, kToRoom);
			if (!one_way) {
				SendMsgToChar("Яркий свет, идущий с противоположного конца прохода, застилает вам глаза.\r\n\r\n", ch);
				return false;
			}
			ch->in_room = to_room;
			look_at_room(ch, 1);
			ch->in_room = r;
			return false;
		}
	}
	i = 0;
	// Does the argument match an extra desc in the room?
	if (!by_id && (desc = find_exdesc(what, world[ch->in_room]->ex_description)) != nullptr && ++i == fnum) {
		page_string(ch->desc, const_cast<char *>(desc), false);
		return false;
	}

	// Совпадает ли аргумент с ключевыми словами какой-нибудь двери в комнате?
	// Тогда покажем описание этого направления (#3209).
	for (int d = 0; !by_id && d < EDirection::kMaxDirNum; ++d) {
		const auto &exit = world[ch->in_room]->dir_option[d];
		if (!exit || !exit->keyword || !*exit->keyword) {
			continue;
		}
		if (!isname(what, exit->keyword)) {
			continue;
		}
		if (!exit->general_description.empty()) {
			SendMsgToChar(exit->general_description.c_str(), ch);
		} else {
			SendMsgToChar("Вы не видите ничего особенного.\r\n", ch);
		}
		return false;
	}

	// If an object was found back in generic_find
	if (bits && (found_obj != nullptr)) {

		if (Clan::ChestShow(found_obj, ch)) {
			return true;
		}
		if (ClanSystem::show_ingr_chest(found_obj, ch)) {
			return true;
		}
		if (Depot::is_depot(found_obj)) {
			Depot::show_depot(ch, found_obj);
			return true;
		}

		// Собственно изменение. Вместо проверки "if (!found)" юзается проверка
		// наличия описания у объекта, найденного функцией "generic_find"
		if (by_id || !(desc = find_exdesc(what, found_obj->get_ex_description()))
			|| ((found_obj->get_type() == EObjType::kNote) && !found_obj->get_action_description().empty())) {
			show_obj_to_char(found_obj, ch, 5, true, 1);    // Show no-description
		} else {
			SendMsgToChar(desc, ch);
			show_obj_to_char(found_obj, ch, 6, true, 1);    // Find hum, glow etc
		}

		char info[kMaxStringLength];
		*info = '\0';
		obj_info(ch, found_obj, info);
		SendMsgToChar(info, ch);
	} else
		SendMsgToChar("Похоже, этого здесь нет!\r\n", ch);

	return false;
}

// Appearance only. Inspecting equipment and triggering look actions require an explicit command.
std::string CharacterDescription(CharData *i) {
	if (!i->player_data.description.empty() || i->IsNpc()) {
		return i->player_data.description;
	}
	std::string look = "Это";
	if (IsFemale(i)) {
		if (GET_HEIGHT(i) <= 151) {
			if (GET_WEIGHT(i) >= 140)
				look += " маленькая плотная дамочка.\r\n";
			else if (GET_WEIGHT(i) >= 125)
				look += " маленькая женщина.\r\n";
			else
				look += " миниатюрная дамочка.\r\n";
		} else if (GET_HEIGHT(i) <= 159) {
			if (GET_WEIGHT(i) >= 145)
				look += " невысокая плотная мадам.\r\n";
			else if (GET_WEIGHT(i) >= 130)
				look += " невысокая женщина.\r\n";
			else
				look += " изящная леди.\r\n";
		} else if (GET_HEIGHT(i) <= 165) {
			if (GET_WEIGHT(i) >= 145)
				look += " среднего роста женщина.\r\n";
			else
				look += " среднего роста изящная красавица.\r\n";
		} else if (GET_HEIGHT(i) <= 175) {
			if (GET_WEIGHT(i) >= 150)
				look += " высокая дородная баба.\r\n";
			else if (GET_WEIGHT(i) >= 135)
				look += " высокая стройная женщина.\r\n";
			else
				look += " высокая изящная женщина.\r\n";
		} else {
			if (GET_WEIGHT(i) >= 155)
				look += " очень высокая крупная дама.\r\n";
			else if (GET_WEIGHT(i) >= 140)
				look += " очень высокая стройная женщина.\r\n";
			else
				look += " очень высокая худощавая женщина.\r\n";
		}
	} else {
		if (GET_HEIGHT(i) <= 165) {
			if (GET_WEIGHT(i) >= 170)
				look += " маленький, похожий на колобок, мужчина.\r\n";
			else if (GET_WEIGHT(i) >= 150)
				look += " маленький плотный мужчина.\r\n";
			else
				look += " маленький плюгавенький мужичонка.\r\n";
		} else if (GET_HEIGHT(i) <= 175) {
			if (GET_WEIGHT(i) >= 175)
				look += " невысокий коренастый крепыш.\r\n";
			else if (GET_WEIGHT(i) >= 160)
				look += " невысокий крепкий мужчина.\r\n";
			else
				look += " невысокий худощавый мужчина.\r\n";
		} else if (GET_HEIGHT(i) <= 185) {
			if (GET_WEIGHT(i) >= 180)
				look += " среднего роста коренастый мужчина.\r\n";
			else if (GET_WEIGHT(i) >= 165)
				look += " среднего роста крепкий мужчина.\r\n";
			else
				look += " среднего роста худощавый мужчина.\r\n";
		} else if (GET_HEIGHT(i) <= 195) {
			if (GET_WEIGHT(i) >= 185)
				look += " высокий крупный мужчина.\r\n";
			else if (GET_WEIGHT(i) >= 170)
				look += " высокий стройный мужчина.\r\n";
			else
				look += " длинный, худощавый мужчина.\r\n";
		} else {
			if (GET_WEIGHT(i) >= 190)
				look += " огромный мужик.\r\n";
			else if (GET_WEIGHT(i) >= 180)
				look += " очень высокий, крупный амбал.\r\n";
			else
				look += " длиннющий, похожий на жердь мужчина.\r\n";
		}
	}
	return look;
}

void look_at_char(CharData *i, CharData *ch) {
	int j, found, push_count = 0;
	ObjData *tmp_obj, *push = nullptr;

	if (!ch->desc)
		return;

	if (!i->player_data.description.empty()) {
		if (i->IsNpc())
			SendMsgToChar(ch, " * %s", i->player_data.description.c_str());
		else
			SendMsgToChar(ch, "*\r\n%s*\r\n", AddLeadingStringSpace(i->player_data.description).c_str());
	} else if (!i->IsNpc()) {
		SendMsgToChar("\r\n" + CharacterDescription(i), ch);
	} else
		act("\r\nНичего необычного в $n5 вы не заметили.", false, i, nullptr, ch, kToVict);

	if (AFF_FLAGGED(i, EAffect::kHaemorrhage)) {
		act("$n покрыт$a кровоточащими ранами!", false, i, nullptr, ch, kToVict);
	}
	if (AFF_FLAGGED(i, EAffect::kLacerations)) {
		act("$n покрыт$a рваными ранами!", false, i, nullptr, ch, kToVict);
	}
	// issue #4260: раны от когтей костяной свиты -- свой аффект, но в осмотре их видно так же,
	// как раньше, когда они делили kLacerations с умением татя.
	if (AFF_FLAGGED(i, EAffect::kClawWounds)) {
		act("$n покрыт$a глубокими ранами от когтей!", false, i, nullptr, ch, kToVict);
	}

	if (AFF_FLAGGED(i, EAffect::kCharmed)
		&& i->get_master() == ch) {
		if (IsCharmExpiring(i)) {
			act("$n скоро перестанет следовать за вами.", false, i, nullptr, ch, kToVict);
		} else {
			for (const auto &aff : i->affected) {
				if (IS_SET(aff->battleflag, kAfCharmBond)) {
					// Формат выбираем целиком: fmt проверяет строку формата на этапе компиляции
					const std::string charm_msg = IsPoly(i)
						? fmt::format("$n будут слушаться вас еще {} {}.", aff->duration/2,
									  grammar::GetDeclensionInNumber(aff->duration/2, grammar::EWhat::kHour))
						: fmt::format("$n будет слушаться вас еще {} {}.", aff->duration/2,
									  grammar::GetDeclensionInNumber(aff->duration/2, grammar::EWhat::kHour));
					act(charm_msg.c_str(), false, i, nullptr, ch, kToVict);
					break;
				}
			}
		}
	}

	if (mount::IsHorse(i)
		&& i->get_master() == ch) {
		std::string horse = "\r\nЭто ваш скакун. Он ";
		if (GET_HORSESTATE(i) <= 0)
			horse += "загнан.\r\n";
		else if (GET_HORSESTATE(i) <= 20)
			horse += "весь в мыле.\r\n";
		else if (GET_HORSESTATE(i) <= 80)
			horse += "в хорошем состоянии.\r\n";
		else
			horse += "выглядит совсем свежим.\r\n";
		SendMsgToChar(horse, ch);
	};

	diag_char_to_char(i, ch);

	found = false;
	for (j = 0; !found && j < EEquipPos::kNumEquipPos; j++) {
		if (GET_EQ(i, j) && CanSeeObj(ch, GET_EQ(i, j)))
			found = true;
	}
	if (found) {
		SendMsgToChar("\r\n", ch);
		act("$n одет$a :", false, i, nullptr, ch, kToVict);
		for (j = 0; j < EEquipPos::kNumEquipPos; j++) {
			if (GET_EQ(i, j) && CanSeeObj(ch, GET_EQ(i, j))) {
				SendMsgToChar(where[j], ch);
				if (i->has_master()
					&& i->IsNpc()) {
					show_obj_to_char(GET_EQ(i, j), ch, 1, ch == i->get_master(), 1);
				} else {
					show_obj_to_char(GET_EQ(i, j), ch, 1, ch == i, 1);
				}
			}
		}
	}

	if (ch != i && (GetSkill(ch, ESkill::kPry) || privilege::IsImmortal(ch))) {
		found = false;
		act("\r\nВы попытались заглянуть в $s ношу:", false, i, nullptr, ch, kToVict);
		for (tmp_obj = i->carrying; tmp_obj; tmp_obj = tmp_obj->get_next_content()) {
			if (CanSeeObj(ch, tmp_obj) && (number(0, 30) < GetRealLevel(ch))) {
				if (!push) {
					push = tmp_obj;
					push_count = 1;
				} else if (!IsObjsStackable(tmp_obj, push)
					|| GET_OBJ_VNUM(push) == 100) {
					show_obj_to_char(push, ch, 1, ch == i, push_count);
					push = tmp_obj;
					push_count = 1;
				} else
					push_count++;
				found = true;
			}
		}
		if (push && push_count)
			show_obj_to_char(push, ch, 1, ch == i, push_count);
		if (!found)
			SendMsgToChar("...и ничего не обнаружили.\r\n", ch);
	}
}

void list_char_to_char_thing(const RoomData::people_t &list, CharData *ch) {
	for (const auto i : list) {
		if (ch != i) {
			if (GET_RACE(i) == ENpcRace::kConstruct) {
				ListOneChar(i, ch, ESkill::kAny);
			}
		}
	}
}

// Emits a description line for every room-affect on ch's room that has a
// kRoomAffect{Visible,Invisible,SelfInvisible} message in spell_msg.xml
// (issue.sight-fmt). Replaces the per-spell switch + 3 static arrays that
// previously lived in constants.cpp; new room-affects only need their XML
// rows added, not a code change.
//
// Lookup priority per affect (sheaf-direct, no kDefault fallback):
//   pk_unique != 0:
//     detect_magic:          kRoomAffectPkInvisible -> kRoomAffectPkVisible
//                            -> (fall through to the regular chain below)
//     !detect_magic:         kRoomAffectPkVisible -> (fall through to regular)
//   regular chain:
//     detect_magic && caster:  kRoomAffectSelfInvisible
//                              -> kRoomAffectInvisible
//                              -> kRoomAffectVisible
//     detect_magic && !caster: kRoomAffectInvisible
//                              -> kRoomAffectVisible
//     !detect_magic:           kRoomAffectVisible (no fallback)
//
// Each step falls through only on empty results, so a spell that wants to
// stay silent to non-detect-magic viewers (kRuneLabel, kForbidden) simply
// omits kRoomAffectVisible; a spell with one universal description
// (kLight, kHypnoticPattern, ...) sets only kRoomAffectVisible and the
// detect-magic lookups fall through to it. The Pk override is data-driven
// via Affect::pk_unique (set by SpellPortal when pkPortal fires); only
// kPortalTimer ships Pk variants today. kPortal still has no row and is
// rendered separately.
//
// Per-affect filters:
//   * kPortalTimer with affect_type == kNoPortalExit: silent (one-way side).
//
// Each visible description gets, for detect-magic viewers (and immortals), a
// star rating [*..*****] on the same line showing how close the room affect's
// recorded modifier (seal strength) is to its ceiling, the room affect's own
// <seal_strength cap="N"> in room_affects.xml (5/4/3/2/1 stars at
// >99/>80/>60/>40/>20 percent). Room affects with no cap (cap == 0) get no
// rating -- it only makes sense relative to a known ceiling. Stars rather than prose because the
// description hooks (which file, which sheaf, which key) would have to be
// invented per spell, and the indicator only matters for testers / debuggers.
//
// kPortalTimer adds one extra debug line for immortals/testers:
// "[timer: <duration> into: <destination-vnum>]", echoing the immortals-only
// "(время: %d, куда: %d)" suffix that used to live in look_at_room.
std::string RoomAffectsText(CharData *ch, bool include_debug) {
	std::ostringstream buffer;

	const bool has_detect_magic =
			AFF_FLAGGED(ch, EAffect::kDetectMagic) || privilege::IsImmortal(ch);
	const auto viewer_uid = ch->get_uid();
	const bool is_immortal_or_tester =
			privilege::IsImmortal(ch) || ch->IsFlagged(EPrf::kTester);

	for (const auto &af : world[ch->in_room]->affected) {
		// One-way portal: side flagged kNoPortalExit shows nothing (mirrors
		// the old look_at_room behaviour). kPortalTimer-only special case.
		if (af->affect_type == room_affects::ERoomAffect::kNoPortalExit) {
			continue;
		}

		const bool is_caster = (af->caster_id == viewer_uid);
		const bool is_pk = (af->pk_unique != 0);

		// issue.affect-migration: room-affect display text comes from the room-affect message system,
		// keyed by the affect's ERoomAffect identity. (The spell-side room messages were removed in the
		// room-affect message migration's Phase 4, so the old spell-sheaf fallback is dead.)
		auto pick = [&](room_affects::ERoomAffectMsgType room_slot) -> const std::string * {
			const std::string &r = room_affects::RoomAffectMsgRaw(af->affect_type, room_slot);
			return r.empty() ? nullptr : &r;
		};

		const std::string *text = nullptr;
		// Pk override chain (issue.affect-flags): tried before the regular keys.
		if (is_pk) {
			if (has_detect_magic) {
				text = pick(room_affects::ERoomAffectMsgType::kRoomAffectPkInvisible);
			}
			if (!text) {
				text = pick(room_affects::ERoomAffectMsgType::kRoomAffectPkVisible);
			}
		}
		// Regular chain (fall-through when no Pk variant).
		if (!text && has_detect_magic && is_caster) {
			text = pick(room_affects::ERoomAffectMsgType::kRoomAffectSelfInvisible);
		}
		if (!text && has_detect_magic) {
			text = pick(room_affects::ERoomAffectMsgType::kRoomAffectInvisible);
		}
		if (!text) {
			text = pick(room_affects::ERoomAffectMsgType::kRoomAffectVisible);
		}
		if (text) {
			// Star-rating marker (seal strength) on the SAME line as the affect text,
			// detect-magic / immortal only (issue.dispellbug).
			const char *stars = nullptr;
			// issue.affects-improve: the seal-strength cap is the affect's own modifier ceiling
			// (room_affects.xml <seal_strength cap=...>), read by affect identity -- no spell lookup.
			const int cap = room_affects::RoomAffectSealCap(af->affect_type);
			if (has_detect_magic && cap > 0) {
				const int pct = (af->modifier * 100) / cap;
				stars =
						pct > 99 ? "*****"
						: pct > 80 ? "****"
						: pct > 60 ? "***"
						: pct > 40 ? "**"
						: pct > 20 ? "*"
						: nullptr;
			}
			buffer << *text;
			if (stars) {
				buffer << " [" << stars << "]";
			}
			buffer << "\r\n";
			// kPortalTimer debug suffix: timer (room-tick pulses) + destination vnum.
			// Replaces the immortals-only "(время: %d, куда: %d)" suffix that used to
			// be inlined into the main description in look_at_room.
			if (include_debug && room_affects::IsPortalAffect(af->affect_type) && is_immortal_or_tester) {
				char debug_buf[128];
				snprintf(debug_buf, sizeof(debug_buf),
						 "[timer: %d into: %d]\r\n",
						 af->duration, world[af->modifier]->vnum);
				buffer << debug_buf;
			}
		}
	}

	auto affects = buffer.str();
	if (!affects.empty()) {
		affects.append("\r\n");
	}
	return affects;
}

// Дописывает в out кусок описания под тегом tag; 'R' сразу после тега означает,
// что кусок заменяет собой всё собранное ранее. Хвост после следующего такого же
// тега отрезается.
bool paste_description(char *string, const char *tag, int need, std::string &out) {
	if (!*string || !*tag) {
		return false;
	}

	char *pos = str_str(string, tag);
	if (!pos) {
		return false;
	}
	if (!need) {
		return false;
	}

	for (; *pos && *pos != '>'; pos++);

	if (*pos) {
		pos++;
	}

	if (*pos == 'R') {
		pos++;
		out.clear();
	}

	out += pos;
	// str_str ищет без учёта регистра и по символам, а не байтам -- поэтому не find()
	const auto cut = str_str(out, tag);
	if (cut != std::string::npos) {
		out.erase(cut);
	}

	return true;
}

void do_auto_exits(CharData *ch) {
	int door, slen = 0;
	char buf[kMaxInputLength];

	*buf = '\0';
	for (door = 0; door < EDirection::kMaxDirNum; door++) {
		// Наконец-то добавлена отрисовка в автовыходах закрытых дверей
		if (EXIT(ch, door) && EXIT(ch, door)->to_room() != kNowhere) {
			if (EXIT_FLAGGED(EXIT(ch, door), EExitFlag::kClosed)) {
				// Печатаем первую БУКВУ направления: под UTF-8 у русской буквы два байта, и %c
				// выводил половину (issue #3681).
				slen += snprintf(buf + slen, sizeof(buf) - slen, "(");
				slen += static_cast<int>(native_text::copy_lower_char(dirs[door], buf + slen));
				slen += snprintf(buf + slen, sizeof(buf) - slen, ") ");
			} else if (!EXIT_FLAGGED(EXIT(ch, door), EExitFlag::kHidden)) {
				if (world[EXIT(ch, door)->to_room()]->zone_rn == world[ch->in_room]->zone_rn) {
					slen += static_cast<int>(native_text::copy_lower_char(dirs[door], buf + slen));
					slen += snprintf(buf + slen, sizeof(buf) - slen, " ");
				} else {
					slen += static_cast<int>(native_text::copy_upper_char(dirs[door], buf + slen));
					slen += snprintf(buf + slen, sizeof(buf) - slen, " ");
				}
			}
		}
	}
	SendMsgToChar(fmt::format("&c[ Exits: {}]&w\r\n", *buf ? buf : "None! "), ch);
}


void list_obj_to_char(ObjData *list, CharData *ch, int mode, int show) {
	ObjData *i, *push = nullptr;
	bool found = false;
	int push_count = 0;
	std::ostringstream buffer;

	bool clan_chest = false;
	if (mode == 1 && (show == 3 || show == 4)) {
		clan_chest = true;
	}

	for (i = list; i; i = i->get_next_content()) {
		if (CanSeeObj(ch, i)) {
			if (!push) {
				push = i;
				push_count = 1;
			} else if ((!IsObjsStackable(i, push))
				|| (quest_item(i))) {
				if (clan_chest) {
					buffer << show_obj_to_char(push, ch, mode, show, push_count);
				} else
					show_obj_to_char(push, ch, mode, show, push_count);
				push = i;
				push_count = 1;
			} else
				push_count++;
			found = true;
		}
	}
	if (push && push_count) {
		if (clan_chest) {
			buffer << show_obj_to_char(push, ch, mode, show, push_count);
		} else
			show_obj_to_char(push, ch, mode, show, push_count);
	}
	if (!found && show) {
		if (show == 1)
			SendMsgToChar(" Внутри ничего нет.\r\n", ch);
		else if (show == 2)
			SendMsgToChar(" Вы ничего не несете.\r\n", ch);
		else if (show == 3) {
			SendMsgToChar(" Пусто...\r\n", ch);
			return;
		}
	}
	if (clan_chest)
		page_string(ch->desc, buffer.str());
}

void list_obj_to_char(const ObjData::obj_list_t &list, CharData *ch, int mode, int show) {
	ObjData *push = nullptr;
	int push_count = 0;

	for (auto i : list) {
		if (CanSeeObj(ch, i)) {
			if (!push) {
				push = i;
				push_count = 1;
			} else if ((!IsObjsStackable(i, push))
				|| (quest_item(i))) {
				show_obj_to_char(push, ch, mode, show, push_count);
				push = i;
				push_count = 1;
			} else
				push_count++;
		}
	}
	if (push && push_count) {
		show_obj_to_char(push, ch, mode, show, push_count);
	}
}

void list_char_to_char(const RoomData::people_t &list, CharData *ch) {
	for (const auto i : list) {
		if (ch != i) {
			if (HERE(i) && (GET_RACE(i) != ENpcRace::kConstruct)
				&& (CanSee(ch, i)
					|| awaking(i, kAwHide | kAwInvis | kAwCamouflage))) {
				ListOneChar(i, ch, ESkill::kAny);
			} else if (is_dark(i->in_room)
				&& i->in_room == ch->in_room
				&& !CanSeeInDark(ch)
				&& AFF_FLAGGED(i, EAffect::kInfravision)) {
				SendMsgToChar("Пара светящихся глаз смотрит на вас.\r\n", ch);
			}
		}
	}
}

// issue.room-affect-trigger-improve (door affects): the description(s) of any affect on `exit` as seen
// by `viewer` when looking that way. An affect is shown if it has a non-empty kRoomAffectVisible line
// (the open trace -- anyone sees it); otherwise, only to a viewer with detect magic AND only when the
// affect's potency does not exceed the viewer's detect-magic potency (a stronger ward hides from weak
// detection), using its kRoomAffect(Self)Invisible line. Immortals see everything. Empty if nothing shows.
std::string DoorAffectLook(CharData *viewer, const RoomData::exit_data_ptr &exit) {
	std::string out;
	if (!exit) {
		return out;
	}
	const bool imm = privilege::IsImmortal(viewer);
	bool has_detect = imm;
	float detect_potency = 0.0f;
	if (!imm) {
		for (const auto &a : viewer->affected) {
			if (a->affect_type == EAffect::kDetectMagic) {
				has_detect = true;
				detect_potency = a->potency;
				break;
			}
		}
	}
	using room_affects::ERoomAffectMsgType;
	for (const auto &af : exit->affected) {
		const std::string &vis = room_affects::RoomAffectMsgRaw(af->affect_type, ERoomAffectMsgType::kRoomAffectVisible);
		if (!vis.empty()) {
			out += vis;
			out += "\r\n";
			continue;
		}
		if (has_detect && (imm || af->potency <= detect_potency)) {
			const bool is_caster = (af->caster_id == viewer->get_uid());
			const std::string &inv = room_affects::RoomAffectMsgRaw(af->affect_type,
					is_caster ? ERoomAffectMsgType::kRoomAffectSelfInvisible : ERoomAffectMsgType::kRoomAffectInvisible);
			if (!inv.empty()) {
				out += inv;
				out += "\r\n";
			}
		}
	}
	return out;
}

void look_in_direction(CharData *ch, int dir, int info_is) {
	int count = 0, probe, percent;
	RoomData::exit_data_ptr rdata;

	if (CAN_GO(ch, dir)
		|| (EXIT(ch, dir)
			&& EXIT(ch, dir)->to_room() != kNowhere)) {
		rdata = EXIT(ch, dir);
		std::string out = fmt::format("&y{}:&w ", dirs_rus[dir]);
		if (EXIT_FLAGGED(rdata, EExitFlag::kClosed)) {
			if (rdata->keyword) {
				out += fmt::format(" закрыто ({}).\r\n", rdata->keyword);
			} else {
				out += " закрыто (вероятно дверь).\r\n";
			}

			const int skill_pick = GetSkill(ch, ESkill::kPickLock);
			if (EXIT_FLAGGED(rdata, EExitFlag::kLocked) && skill_pick) {
				// Продолжение пишется поверх последнего CRLF -- как и раньше с buf + count - 2
				out.erase(out.size() - 2);
				if (EXIT_FLAGGED(rdata, EExitFlag::kPickroof)) {
					out += "&C вы никогда не сможете ЭТО взломать!&w\r\n";
				} else if (EXIT_FLAGGED(rdata, EExitFlag::kBrokenLock)) {
					out += "&r Замок сломан... &w\r\n";
				} else {
					const PickProbabilityInformation &pbi = get_pick_probability(ch, rdata->lock_complexity);
					out += pbi.text + "\r\n";
				}
			}

			SendMsgToChar(out, ch);
			// issue.room-affect-trigger-improve (door affects): show any visible enchantment on the door.
			if (const std::string da = DoorAffectLook(ch, rdata); !da.empty()) { SendMsgToChar(da.c_str(), ch); }
			return;
		}

		if (is_dark(rdata->to_room())) {
			out += " слишком темно.\r\n";
			SendMsgToChar(out, ch);
			if (info_is & EXIT_SHOW_LOOKING) {
				SendMsgToChar("&R&q", ch);
				count = 0;
				for (const auto tch : world[rdata->to_room()]->people) {
					percent = number(1, MUD::Skill(ESkill::kLooking).difficulty);
					probe = CalcCurrentSkill(ch, ESkill::kLooking, tch);
					TrainSkill(ch, ESkill::kLooking, probe >= percent, tch);
					if (HERE(tch) && InvisOk(ch, tch) && probe >= percent
						&& (percent < 100 || privilege::IsImmortal(ch))) {
						// Если моб не вещь и смотрящий не им
						if (GET_RACE(tch) != ENpcRace::kConstruct || privilege::IsImmortal(ch)) {
							ListOneChar(tch, ch, ESkill::kLooking);
							count++;
						}
					}
				}

				if (!count) {
					SendMsgToChar("Вы ничего не смогли разглядеть!\r\n", ch);
				}
				SendMsgToChar("&Q&n", ch);
			}
		} else {
			if (!rdata->general_description.empty()) {
				out += rdata->general_description + "\r\n";
			} else {
				// имя комнаты бывает нулевым (конструктор RoomData)
				const char *name = world[rdata->to_room()]->name;
				out += name ? name : "";
				out += "\r\n";
			}
			SendMsgToChar(out, ch);
			// issue.room-affect-trigger-improve (door affects): show any visible enchantment on the exit.
			if (const std::string da = DoorAffectLook(ch, rdata); !da.empty()) { SendMsgToChar(da.c_str(), ch); }
			SendMsgToChar("&R&q", ch);
			list_char_to_char(world[rdata->to_room()]->people, ch);
			SendMsgToChar("&Q&n", ch);
		}
	} else if (info_is & EXIT_SHOW_WALL)
		SendMsgToChar("И что вы там мечтаете увидеть?\r\n", ch);
}

bool quest_item(ObjData *obj) {
	if ((obj->has_flag(EObjFlag::kNodecay)) && (!(CAN_WEAR(obj, EWearFlag::kTake)))) {
		return true;
	}
	return false;
}

void look_in_obj(CharData *ch, char *arg) {
	ObjData *obj = nullptr;
	CharData *dummy = nullptr;
	char whatp[kMaxInputLength], where[kMaxInputLength];
	int amt, bits;
	int where_bits = EFind::kObjInventory | EFind::kObjRoom | EFind::kObjEquip;

	if (!*arg) {
		SendMsgToChar("Смотреть во что?\r\n", ch);
		msdp::NotifyContainer(ch, nullptr, msdp::Inspection::kMissing);
		return;
	}
	half_chop(arg, whatp, where);

	if (isname(where, "земля комната room ground"))
		where_bits = EFind::kObjRoom;
	else if (isname(where, "инвентарь inventory"))
		where_bits = EFind::kObjInventory;
	else if (isname(where, "экипировка equipment"))
		where_bits = EFind::kObjEquip;

	bits = generic_find(arg, where_bits, ch, &dummy, &obj);

	if ((obj == nullptr) || !bits) {
		msdp::NotifyContainer(ch, nullptr, msdp::Inspection::kMissing);
		SendMsgToChar(fmt::format("Вы не видите здесь '{}'.\r\n", arg), ch);
	} else if (obj->get_type() != EObjType::kLiquidContainer
		&& obj->get_type() != EObjType::kFountain
		&& obj->get_type() != EObjType::kContainer) {
		msdp::NotifyContainer(ch, obj, msdp::Inspection::kNotContainer);
		SendMsgToChar("Ничего в нем нет!\r\n", ch);
	} else {
		if (Clan::ChestShow(obj, ch)) {
			return;
		}
		if (ClanSystem::show_ingr_chest(obj, ch)) {
			return;
		}
		if (Depot::is_depot(obj)) {
			Depot::show_depot(ch, obj);
			return;
		}

		if (obj->get_type() == EObjType::kContainer) {
			if (IS_SET(obj->GetValue(ObjVal::EValueKey::kContainerFlags), (EContainerFlag::kShutted))) {
				msdp::NotifyContainer(ch, obj, msdp::Inspection::kClosed);
				act("Закрыт$A.", false, ch, obj, nullptr, kToChar);
				const int skill_pick = GetSkill(ch, ESkill::kPickLock);
				std::string locked = fmt::format("Заперт{}.", grammar::ObjSexEnding((obj)->get_sex(), 6));
				if (IS_SET(obj->GetValue(ObjVal::EValueKey::kContainerFlags), (EContainerFlag::kLockedUp)) && skill_pick) {
					if (IS_SET(obj->GetValue(ObjVal::EValueKey::kContainerFlags), (EContainerFlag::kUncrackable)))
						locked += "&C Вы никогда не сможете ЭТО взломать!&w\r\n";
					else if (IS_SET(obj->GetValue(ObjVal::EValueKey::kContainerFlags), (EContainerFlag::kLockIsBroken)))
						locked += "&r Замок сломан... &w\r\n";
					else {
						const PickProbabilityInformation &pbi = get_pick_probability(ch, obj->GetValue(ObjVal::EValueKey::kLockDifficulty));
						locked += pbi.text + "\r\n";
					}
					SendMsgToChar(locked, ch);
				}
			} else {
				msdp::NotifyContainer(ch, obj, msdp::Inspection::kOpen);
				SendMsgToChar(OBJN(obj, ch, grammar::ECase::kNom), ch);
				switch (bits) {
					case EFind::kObjInventory: SendMsgToChar("(в руках)\r\n", ch);
						break;
					case EFind::kObjRoom: SendMsgToChar("(на земле)\r\n", ch);
						break;
					case EFind::kObjEquip: SendMsgToChar("(в амуниции)\r\n", ch);
						break;
					default: SendMsgToChar("(неведомо где)\r\n", ch);
						break;
				}
				if (!obj->get_contains())
					SendMsgToChar(" Внутри ничего нет.\r\n", ch);
				else {
					if (obj->GetValue(ObjVal::EValueKey::kCarryWeight) > 0 && bits != EFind::kObjRoom) {
						/* amt - индекс массива из 6 элементов (0..5) с описанием наполненности
						   с помощью нехитрых мат. преобразований мы получаем соотношение веса и максимального объема контейнера,
						   выраженные числами от 0 до 5. (причем 5 будет лишь при полностью полном контейнере)
						*/
						amt = std::clamp((obj->get_weight() * 100) / (obj->GetValue(ObjVal::EValueKey::kCarryWeight) * 20), 0, 5);
						SendMsgToChar(fmt::format("Заполнен{} содержимым {}:\r\n",
												  grammar::ObjSexEnding((obj)->get_sex(), 6), fullness[amt]), ch);
					}
					list_obj_to_char(obj->get_contains(), ch, 1, bits != EFind::kObjRoom);
				}
			}
		} else {
			// item must be a fountain or drink container
			const auto detail = drinkcon::daig_filling_drink(obj, ch);
			msdp::NotifyContainer(ch, obj, msdp::Inspection::kDrink, detail);
			SendMsgToChar(fmt::format("{}.\r\n", detail), ch);

		}
	}
}

void skip_hide_on_look(CharData *ch) {
	if (AFF_FLAGGED(ch, EAffect::kHide) &&
		((!GetSkill(ch, ESkill::kPry) ||
			((number(1, 100) -
				CalcCurrentSkill(ch, ESkill::kPry, nullptr) - 2 * (ch->get_wis() - 9)) > 0)))) {
		RemoveAffectFromChar(ch, EAffect::kHide);
		MakeVisible(ch, EAffect::kHide);
	}
}

// mode 1 show_state 3 для хранилище (4 - хранилище ингров)
std::string ObjectAppearance(ObjData *object, CharData *ch) {
	std::string out;
	if (object->has_flag(EObjFlag::kInvisible)) {
		out += fmt::format(" (невидим{})", grammar::ObjSexEnding((object)->get_sex(), 6));
	}
	if (object->has_flag(EObjFlag::kBless)
		&& AFF_FLAGGED(ch, EAffect::kDetectAlign))
		out += " ..голубая аура!";
	if (object->has_flag(EObjFlag::kMagic)
		&& AFF_FLAGGED(ch, EAffect::kDetectMagic))
		out += " ..желтая аура!";
	if (object->has_flag(EObjFlag::kPoisoned)
		&& AFF_FLAGGED(ch, EAffect::kDetectPoison)) {
		out += fmt::format("..отравлен{}!", grammar::ObjSexEnding((object)->get_sex(), 6));
	}
	if (object->has_flag(EObjFlag::kGlow))
		out += " ..блестит!";
	if (object->has_flag(EObjFlag::kHum) && !AFF_FLAGGED(ch, EAffect::kDeafness))
		out += " ..шумит!";
	if (object->has_flag(EObjFlag::kFire))
		out += " ..горит!";
	if (object->has_flag(EObjFlag::kBloody)) {
		out += fmt::format(" &R..покрыт{} кровью!&w", grammar::ObjSexEnding((object)->get_sex(), 6));
	}
	return out;
}

std::string show_obj_to_char(ObjData *object, CharData *ch, int mode, int show_state, int how) {
	std::string out;
	if ((mode < 5) && (ch->IsFlagged(EPrf::kRoomFlags) || InTestZone(ch)))
		// Поле под внум -- на всю разрешённую ширину (kMaxProtoNumber = 9999999): предметы из зон
		// от тысячной уже семизначные, и в пятизначном поле строка съезжала, ломая колонку.
		out = fmt::format("[{:7}] ", GET_OBJ_VNUM(object));

	if (mode == 0
		&& !object->get_description().empty()) {
		out += object->get_description();
		out += char_get_custom_label(object, ch);
	} else if (!object->get_short_description().empty() && ((mode == 1) || (mode == 2) || (mode == 3) || (mode == 4))) {
		out += object->get_short_description();
		out += char_get_custom_label(object, ch);
	} else if (mode == 5) {
		if (object->get_type() == EObjType::kNote) {
			if (!object->get_action_description().empty()) {
				page_string(ch->desc, "Вы прочитали следующее :\r\n\r\n"
									  + AddLeadingStringSpace(object->get_action_description()) + "\r\n");
			} else {
				SendMsgToChar("Чисто.\r\n", ch);
			}
			return "";
		} else if (object->get_type() == EObjType::kBandage) {
			out = fmt::format("Бинты для перевязки ран ('перевязать').\r\nОсталось применений: {}, восстановление: {}",
							  object->get_weight(), object->GetValue(ObjVal::EValueKey::kBandageHeal) * 10);
		} else if (object->get_type() == EObjType::kBook && !GetBookContents(object, ch).empty()) {
			// issue #3877: осмотр книги не говорил о ней ничего -- что внутри, знало только
			// опознание. Заголовок берём из общего справочника типов книг.
			out = fmt::format("{}.\r\n{}", GetBookTypeName(static_cast<EBook>(object->GetValue(ObjVal::EValueKey::kBookKind))),
							  GetBookContents(object, ch));
		} else if (object->get_type() != EObjType::kLiquidContainer) {
			out = "Вы не видите ничего необычного.";
		} else        // ITEM_TYPE == kLiquidContainer||FOUNTAIN
		{
			out = "Это емкость для жидкости.";
		}
	}

	if (show_state && show_state != 3 && show_state != 4) {
		std::string state;
		if (mode == 1 && how <= 1) {
			if (object->get_type() == EObjType::kLightSource) {
				const int burn_hours = object->GetValue(ObjVal::EValueKey::kBurnHours);
				if (burn_hours == -1)
					state = " (вечный свет)";
				else if (burn_hours == 0)
					state = fmt::format(" (погас{})", grammar::ObjSexEnding((object)->get_sex(), 4));
				else
					state = fmt::format(" ({} {})", burn_hours,
										grammar::GetDeclensionInNumber(burn_hours, grammar::EWhat::kHour));
			} else {
				if (obj_affects::PoisonSpell(object) != ESpell::kUndefined) {
					state = fmt::format(" &g*&w{}", diag_obj_to_char(object, 1));
				} else {
					// diag_obj_to_char сама начинается с пробела, а всё, что дописывается следом,
					// свой пробел тоже приносит: лишний тут давал "бочка  <великолепно>" и
					// "сундук <хорошо>  (есть содержимое)".
					state = diag_obj_to_char(object, 1);
					// В списке предметов от наполнения остаётся только пометка "(пусто)". Полная
					// фраза ("наполнена меньше, чем на четверть черной вязкой жидкостью") удлиняла
					// строку вдвое, а посмотреть её можно, осмотрев ёмкость.
					if (object->get_type() == EObjType::kLiquidContainer
						&& object->GetValue(ObjVal::EValueKey::kLiquidCurrent) <= 0) {
						std::string tmp = drinkcon::daig_filling_drink(object, ch);
						native_text::copy_lower_char(tmp.data(), tmp.data());
						state += fmt::format(" ({})", tmp);
					}
				}
			}
			if ((object->get_type() == EObjType::kContainer)
				&& !IS_SET(object->GetValue(ObjVal::EValueKey::kContainerFlags), (EContainerFlag::kShutted))) // если закрыто, содержимое не показываем
			{
				if (object->get_contains()) {
					state += " (есть содержимое)";
				} else {
					// Пустоту не показываем у запертого замком и у трупа: у трупа в этом слоте была метка 1.
					if (!IS_CORPSE(object) && object->GetValue(ObjVal::EValueKey::kLockDifficulty) < 1)
						state += fmt::format(" (пуст{})", grammar::ObjSexEnding((object)->get_sex(), 6));
				}
			}
			if ((object->get_type() == EObjType::kNote) && !object->get_action_description().empty()) {
				state += " (что-то накарябано)";
			}
		} else if (mode >= 2 && how <= 1) {
			std::string obj_name = OBJN(object, ch, grammar::ECase::kNom);
			native_text::capitalize_first(obj_name);
			if (object->get_type() == EObjType::kLightSource) {
				const int burn_hours = object->GetValue(ObjVal::EValueKey::kBurnHours);
				if (burn_hours == -1) {
					state = fmt::format("\r\n{} дает вечный свет.", obj_name);
				} else if (burn_hours == 0) {
					state = fmt::format("\r\n{} погас{}.", obj_name, grammar::ObjSexEnding((object)->get_sex(), 4));
				} else {
					state = fmt::format("\r\n{} будет светить {} {}.", obj_name, burn_hours,
										grammar::GetDeclensionInNumber(burn_hours, grammar::EWhat::kHour));
				}
			} else if (object->get_current_durability() < object->get_maximum_durability()) {
				state = fmt::format("\r\n{} {}.", obj_name, diag_obj_to_char(object, 2));
			}
		}
		out += state;
	}
	if (how > 1) {
		out += fmt::format(" [{}]", how);
	}
	// Короткая пометка: аффект вещи погасила другая вещь. Полный список со сроками видно при осмотре
	// и опознании.
	if (mode != 3 && how <= 1 && object->has_suppressed_affects()) {
		out += " <магия подавлена>";
	}
	if (mode != 3 && how <= 1) {
		out += ObjectAppearance(object, ch);
	}

	if (mode == 1) {
		// клан-сундук, выводим список разом постранично
		if (show_state == 3) {
			out += fmt::format(" [{} {}]\r\n",
							   object->get_rent_on() * kClanStorehouseCoeff / 100,
							   MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(
								   object->get_rent_on() * kClanStorehouseCoeff / 100, grammar::ECase::kNom));
			return out;
		}
			// ингры
		else if (show_state == 4) {
			out += fmt::format(" [{} {}]\r\n", object->get_rent_off(),
							   MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(
								   object->get_rent_off(), grammar::ECase::kNom));
			return out;
		}
	}

	out += "\r\n";
	if (mode >= 5) {
		out += diag_weapon_to_char(object, true);
		out += diag_armor_type_to_char(object);
		out += diag_timer_to_char(object);
		out += "\r\n";
		//strcat(buf, diag_uses_to_char(object, ch)); // commented by WorM перенес в obj_info чтобы заряды рун было видно на базаре/ауке
		out += obj_affects::Diag(object, ch);
	}
	page_string(ch->desc, out);
	return "";
}

void print_zone_info(CharData *ch) {
	ZoneData *zone = &zone_table[world[ch->in_room]->zone_rn];
	std::stringstream out;
	out << "\r\n" << zone->name;

	bool delim = false;
	if (!zone->is_town) {
		delim = put_delim(out, delim);
		out << "средний уровень: " << zone->mob_level;
	}
	if (zone->group > 1) {
		delim = put_delim(out, delim);
		out << "групповая на " << zone->group
			<< " " << grammar::GetDeclensionInNumber(zone->group, grammar::EWhat::kPeople);
	}
	if (delim) {
		out << ")";
	}
	out << ".\r\n";

	SendMsgToChar(out.str(), ch);
}

bool put_delim(std::stringstream &out, bool delim) {
	if (!delim) {
		out << " (";
	} else {
		out << ", ";
	}
	return true;
}

const char *find_exdesc(const char *word, const std::vector<ExtraDescription> &list) {
	for (const auto &i : list) {
		if (isname(word, i.keyword)) {
			return i.description.c_str();
		}
	}

	return nullptr;
}

/**
* При чтении писем и осмотре чара в его описании подставляем в начало каждой строки пробел
* (для дурных тригов), пользуясь случаем передаю привет проне!
*/
std::string AddLeadingStringSpace(const std::string& text) {
	if (!text.empty()) {
		std::string tmp(" ");
		tmp += text;
		utils::ReplaceAll(tmp, "\n", "\n ");
		return tmp;
	}
	return "";
}

char *diag_obj_to_char(ObjData *obj, int mode) {
	static char out_str[80] = "\0";
	const char *color;
	int percent;

	if (obj->get_maximum_durability() > 0)
		percent = 100 * obj->get_current_durability() / obj->get_maximum_durability();
	else
		percent = -1;

	if (percent >= 100) {
		percent = 7;
		color = kColorWht;
	} else if (percent >= 90) {
		percent = 6;
		color = kColorBoldGrn;
	} else if (percent >= 75) {
		percent = 5;
		color = kColorGrn;
	} else if (percent >= 50) {
		percent = 4;
		color = kColorBoldYel;
	} else if (percent >= 30) {
		percent = 3;
		color = kColorBoldRed;
	} else if (percent >= 15) {
		percent = 2;
		color = kColorBoldRed;
	} else if (percent > 0) {
		percent = 1;
		color = kColorRed;
	} else {
		percent = 0;
		color = kColorBoldBlk;
	}

	if (mode == 1)
		snprintf(out_str, sizeof(out_str), " %s<%s>%s", color, ObjState[percent][0], kColorNrm);
	else if (mode == 2)
		strcpy(out_str, ObjState[percent][1]);
	return out_str;
}

std::string HealthDescription(CharData *i) {
	const auto maximum = i->get_real_max_hit();
	const auto percent = maximum > 0 ? (100LL * i->get_hit()) / maximum : -1;
	if (percent >= 100) {
		return fmt::format("невредим{}", grammar::SexEnding((i)->get_sex(), 6));
	} else if (percent >= 90) {
		return fmt::format("слегка поцарапан{}", grammar::SexEnding((i)->get_sex(), 6));
	} else if (percent >= 75) {
		return fmt::format("легко ранен{}", grammar::SexEnding((i)->get_sex(), 6));
	} else if (percent >= 50) {
		return fmt::format("ранен{}", grammar::SexEnding((i)->get_sex(), 6));
	} else if (percent >= 30) {
		return fmt::format("тяжело ранен{}", grammar::SexEnding((i)->get_sex(), 6));
	} else if (percent >= 15) {
		return fmt::format("смертельно ранен{}", grammar::SexEnding((i)->get_sex(), 6));
	} else if (percent >= 0) {
		return "в ужасном состоянии";
	}
	return "умирает";
}

void diag_char_to_char(CharData *i, CharData *ch) {
	// CAP(std::string) возвращает копию, а не правит на месте
	std::string out = utils::CAP(PersonName(i, ch, 0));

	// Состояние жизни красим тем же градиентом, каким показаны хиты в бою -- в промпте
	// (iosystem.cpp) и в списке группы (groups.cpp). Без цвета строка при осмотре сливается
	// с описанием персонажа. Красится только само состояние, имя и поза остаются как были.
	out += GetWarmValueColor(i->get_hit(), i->get_real_max_hit());

	out += " " + HealthDescription(i);
	out += "&w";

	if (!mount::IsOnHorse(i))
		switch (i->GetPosition()) {
			case EPosition::kPerish: out += ".";
				break;
			case EPosition::kIncap: out += IsPoly(i) ? ", лежат без сознания." : ", лежит без сознания.";
				break;
			case EPosition::kStun: out += IsPoly(i) ? ", лежат в обмороке." : ", лежит в обмороке.";
				break;
			case EPosition::kSleep: out += IsPoly(i) ? ", спят." : ", спит.";
				break;
			case EPosition::kRest: out += IsPoly(i) ? ", отдыхают." : ", отдыхает.";
				break;
			case EPosition::kSit: out += IsPoly(i) ? ", сидят." : ", сидит.";
				break;
			case EPosition::kStand: out += IsPoly(i) ? ", стоят." : ", стоит.";
				break;
			case EPosition::kFight:
				if (i->GetEnemy())
					out += IsPoly(i) ? ", сражаются." : ", сражается.";
				else
					out += IsPoly(i) ? ", махают кулаками." : ", махает кулаками.";
				break;
			default: return;
				break;
		}
	else
		out += IsPoly(i) ? ", сидят верхом." : ", сидит верхом.";

	if (AFF_FLAGGED(ch, EAffect::kDetectPoison))
		if (AFF_FLAGGED(i, EAffect::kPoisoned)) {
			out += fmt::format(" (отравлен{})", grammar::SexEnding((i)->get_sex(), 6));
		}

	out += "\r\n";
	SendMsgToChar(out, ch);

}

//ф-ция вывода доп инфы об объекте
//buf это буфер в который дописывать инфу, в нем уже может быть что-то иначе надо перед вызовом присвоить *buf='\0'
void obj_info(CharData *ch, ObjData *obj, char buf[kMaxStringLength]) {
	int j;
	int buf_size = kMaxStringLength;
	size_t buf_len = strlen(buf);
	if (CanUseFeat(ch, EFeat::kSkilledTrader) || ch->IsFlagged(EPrf::kHolylight) || GetSkill(ch, ESkill::kJewelry)) {
		buf_len += snprintf(buf + buf_len, buf_size - buf_len, "Материал : %s", kColorCyn);
		sprinttype(obj->get_material(), material_name, buf + buf_len);
		buf_len = strlen(buf);
		buf_len += snprintf(buf + buf_len, buf_size - buf_len, "\r\n%s", kColorNrm);
	}

	if (obj->get_type() == EObjType::kMagicComponent
		&& (CanUseFeat(ch, EFeat::kHerbalist)
			|| ch->IsFlagged(EPrf::kHolylight))) {
		for (j = 0; imtypes[j].id != obj->GetValue(ObjVal::EValueKey::kComponentType) && j <= top_imtypes;) {
			j++;
		}
		buf_len += snprintf(buf + buf_len, buf_size - buf_len, "Это ингредиент вида '%s'.\r\n", imtypes[j].name);
		const int imquality = obj->GetValue(ObjVal::EValueKey::kComponentPower);
		if (GetRealLevel(ch) >= imquality) {
			buf_len += snprintf(buf + buf_len, buf_size - buf_len, "Качество ингредиента ");
			if (imquality > 25)
				strcat(buf + buf_len, "наилучшее.\r\n");
			else if (imquality > 20)
				strcat(buf + buf_len, "отличное.\r\n");
			else if (imquality > 15)
				strcat(buf + buf_len, "очень хорошее.\r\n");
			else if (imquality > 10)
				strcat(buf + buf_len, "выше среднего.\r\n");
			else if (imquality > 5)
				strcat(buf + buf_len, "весьма посредственное.\r\n");
			else
				strcat(buf + buf_len, "хуже не бывает.\r\n");
		} else {
			strcat(buf + buf_len, "Вы не в состоянии определить качество этого ингредиента.\r\n");
		}
		buf_len = strlen(buf);
	}

	//|| EPrf::FLAGGED(ch, EPrf::HOLYLIGHT)
	if (CanUseFeat(ch, EFeat::kJeweller)) {
		buf_len += snprintf(buf + buf_len, buf_size - buf_len, "Слоты : %s", kColorCyn);
		if (obj->has_flag(EObjFlag::kHasThreeSlots)) {
			strcat(buf, "доступно 3 слота\r\n");
		} else if (obj->has_flag(EObjFlag::kHasTwoSlots)) {
			strcat(buf, "доступно 2 слота\r\n");
		} else if (obj->has_flag(EObjFlag::kHasOneSlot)) {
			strcat(buf, "доступен 1 слот\r\n");
		} else {
			strcat(buf, "нет слотов\r\n");
		}
		buf_len = strlen(buf);
		buf_len += snprintf(buf + buf_len, buf_size - buf_len, "\r\n%s", kColorNrm);
	}
	if (AUTH_CUSTOM_LABEL(obj, ch) && !obj->get_custom_label()->text_label.empty()) {
		if (!obj->get_custom_label()->clan_abbrev.empty()) {
			strcat(buf, "Метки дружины: ");
		} else {
			strcat(buf, "Ваши метки: ");
		}
		buf_len = strlen(buf);
		buf_len += snprintf(buf + buf_len, buf_size - buf_len, "%s\r\n", obj->get_custom_label()->text_label.c_str());
	}
	buf_len += snprintf(buf + buf_len, buf_size - buf_len, "%s", diag_uses_to_char(obj, ch));
	buf_len += snprintf(buf + buf_len, buf_size - buf_len, "%s", diag_shot_to_char(obj, ch));
	if (GET_OBJ_VNUM(obj) >= DUPLICATE_MINI_SET_VNUM) {
		buf_len += snprintf(buf + buf_len, buf_size - buf_len, "Светится белым сиянием.\r\n");
	}

	if (((obj->get_type() == EObjType::kLiquidContainer)
		&& (obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) > 0))
		|| (obj->get_type() == EObjType::kFood)) {
		buf_len += snprintf(buf + buf_len, buf_size - buf_len, "Качество: %s\r\n", drinkcon::diag_liquid_timer(obj));
	}
}

// issue.ext-affects: render the affect "aura" look lines for char i as seen by ch. All text is data --
// each affect's sheaf in affect_msg.xml (kLook/kLookPoly) plus the shared kDefault sheaf, whose
// kShieldFrame/kAuraFrame are fmt templates with {list} (the joined fragments) and {noun} (the
// count-picked group noun). Composition, gender ($a), poly choice and the count pick stay here; the
// line structure ("..." prefixes, spacing, word order) lives in the data. Shared by both ListOneChar
// display paths (the old code had two drifted copies); produces their union -- the commander stag (was
// PC-only) and the black forces-of-evil aura (was NPC-long-descr-only) now show everywhere. Honours
// brief-shield modes.
static void ShowAffectAuras(CharData *i, CharData *ch) {
	using affects::AffectMsg;
	using EAMT = affects::EAffectMsgType;
	const auto brief = ch->GetBriefShieldsMode();
	std::string line;

	// cocoon + sanctuary/prismatic glow: each kLook is a complete "...fragment " (structure in data)
	if (AFF_FLAGGED(i, EAffect::kGodsShield)) {
		line += AffectMsg(EAffect::kGodsShield, EAMT::kLook);
	}
	if (AFF_FLAGGED(i, EAffect::kSanctuary)) {
		line += AffectMsg(EAffect::kSanctuary, IsPoly(i) ? EAMT::kLookPoly : EAMT::kLook);
	} else if (AFF_FLAGGED(i, EAffect::kPrismaticAura)) {
		line += AffectMsg(EAffect::kPrismaticAura, IsPoly(i) ? EAMT::kLookPoly : EAMT::kLook);
	}
	if (!line.empty() && brief != EBriefShieldsMode::kCompressed) {
		act(line.c_str(), false, i, nullptr, ch, kToVict);
	}

	// shadow mantle: a ward like the fire shield and the magic mirror, so the compact modes show its tag
	// (BuildCompactShieldSuffix) instead of the line
	if (AFF_FLAGGED(i, EAffect::kShadowCloak)
		&& brief != EBriefShieldsMode::kCompact && brief != EBriefShieldsMode::kCompressed
		&& !AffectMsg(EAffect::kShadowCloak, EAMT::kLook).empty()) {
		act(AffectMsg(EAffect::kShadowCloak, EAMT::kLook).c_str(), false, i, nullptr, ch, kToVict);
	}

	// elemental shields -> kShieldFrame template "{list} {noun}"
	std::vector<std::string> frags;
	if (AFF_FLAGGED(i, EAffect::kAirShield)) frags.push_back(AffectMsg(EAffect::kAirShield, EAMT::kLook));
	if (AFF_FLAGGED(i, EAffect::kFireShield)) frags.push_back(AffectMsg(EAffect::kFireShield, EAMT::kLook));
	if (AFF_FLAGGED(i, EAffect::kIceShield)) frags.push_back(AffectMsg(EAffect::kIceShield, EAMT::kLook));
	if (!frags.empty()) {
		line = fmt::format(fmt::runtime(AffectMsg(EAffect::kUndefined, EAMT::kShieldFrame)),
				fmt::arg("list", fmt::join(frags, ", ")),
				fmt::arg("noun", AffectMsg(EAffect::kUndefined,
						frags.size() == 1 ? EAMT::kShieldNoun : EAMT::kShieldNounMany)));
		if (brief != EBriefShieldsMode::kCompact && brief != EBriefShieldsMode::kCompressed) {
			act(line.c_str(), false, i, nullptr, ch, kToVict);
		}
	}

	// auras -> kAuraFrame template. Who may see each one is the affect's kAfNeedsDetectMagic
	// (CanSeeAffect), a game rule the display modes never change.
	frags.clear();
	if (CanSeeAffect(ch, i, EAffect::kMagicGlass)
		&& brief != EBriefShieldsMode::kCompact && brief != EBriefShieldsMode::kCompressed) {
		frags.push_back(AffectMsg(EAffect::kMagicGlass, EAMT::kLook));
	}
	if (CanSeeAffect(ch, i, EAffect::kBrokenChains)) {
		frags.push_back(AffectMsg(EAffect::kBrokenChains, EAMT::kLook));
	}
	if (CanSeeAffect(ch, i, EAffect::kForcesOfEvil)) {
		frags.push_back(AffectMsg(EAffect::kForcesOfEvil, EAMT::kLook));
	}
	if (!frags.empty()) {
		line = fmt::format(fmt::runtime(AffectMsg(EAffect::kUndefined, EAMT::kAuraFrame)),
				fmt::arg("list", fmt::join(frags, ", ")),
				fmt::arg("noun", AffectMsg(EAffect::kUndefined,
						frags.size() == 1 ? EAMT::kAuraNoun : EAMT::kAuraNounMany)));
		if (brief != EBriefShieldsMode::kCompressed) {
			act(line.c_str(), false, i, nullptr, ch, kToVict);
		}
	}

	// status afflictions: each kLook is a complete "...fragment", concatenated into one line
	line.clear();
	if (CanSeeAffect(ch, i, EAffect::kHold)) {
		line += AffectMsg(EAffect::kHold, EAMT::kLook);
	}
	if (CanSeeAffect(ch, i, EAffect::kSilence) && !AFF_FLAGGED(i, EAffect::kStrangled)) {
		line += AffectMsg(EAffect::kSilence, EAMT::kLook);
	}
	if (AFF_FLAGGED(i, EAffect::kBlind)) line += AffectMsg(EAffect::kBlind, EAMT::kLook);
	if (AFF_FLAGGED(i, EAffect::kDeafness)) line += AffectMsg(EAffect::kDeafness, EAMT::kLook);
	if (AFF_FLAGGED(i, EAffect::kStrangled) && AFF_FLAGGED(i, EAffect::kSilence)) {
		line += AffectMsg(EAffect::kStrangled, EAMT::kLook);
	}
	if (AFF_FLAGGED(i, EAffect::kCommander)) line += AffectMsg(EAffect::kCommander, EAMT::kLook);
	if (!line.empty()) {
		act(line.c_str(), false, i, nullptr, ch, kToVict);
	}
}

// Длинное описание моба заменяет строку с его занятием.
CharacterActivity VisibleActivity(CharData *target) {
	if (UsesLongDescription(target)) {
		return {Activity::kNone};
	}
	if (target->GetPosition() == EPosition::kFight) {
		return {target->GetEnemy() ? Activity::kFighting : Activity::kNone};
	}
	if (auto *horse = mount::IsOnHorse(target) ? mount::GetHorse(target) : nullptr) {
		return {AFF_FLAGGED(horse, EAffect::kFly) ? Activity::kFlyingMount : Activity::kRiding, horse};
	}
	if (mount::IsHorse(target) && AFF_FLAGGED(target, EAffect::kTethered)) {
		return {Activity::kTethered};
	}
	const auto sector = real_sector(target->in_room);
	if (sector == ESector::kUnderwater) {
		return {Activity::kSwimming};
	}
	if (sector == ESector::kOnlyFlying
		|| (target->GetPosition() > EPosition::kSleep && AFF_FLAGGED(target, EAffect::kFly))) {
		return {Activity::kFlying};
	}
	if (sector == ESector::kWaterSwim || sector == ESector::kWaterNoswim) {
		return {Activity::kSwimming};
	}
	return {Activity::kNone};
}

bool UsesLongDescription(CharData *i) {
	return i->IsNpc()
		&& !i->player_data.long_descr.empty()
		&& i->GetPosition() == GET_DEFAULT_POS(i)
		&& !AFF_FLAGGED(i, EAffect::kCharmed)
		&& !mount::IsHorse(i);
}

// Only effects represented by ListOneChar and ShowAffectAuras. CanSeeAffect
// alone is not a visibility whitelist: it does not exclude private buffs.
std::vector<std::string> VisibleCharacterAffects(CharData *viewer, CharData *target) {
	std::vector<std::string> result;
	auto add = [&](EAffect affect, const char *name) {
		if (CanSeeAffect(viewer, target, affect)) {
			result.emplace_back(name);
		}
	};
	add(EAffect::kInvisible, "INVISIBLE");
	add(EAffect::kHide, "HIDE");
	add(EAffect::kDisguise, "DISGUISE");
	add(EAffect::kGodsShield, "GODS_SHIELD");
	if (AFF_FLAGGED(target, EAffect::kSanctuary)) {
		add(EAffect::kSanctuary, "SANCTUARY");
	} else {
		add(EAffect::kPrismaticAura, "PRISMATIC_AURA");
	}
	add(EAffect::kShadowCloak, "SHADOW_CLOAK");
	add(EAffect::kAirShield, "AIR_SHIELD");
	add(EAffect::kFireShield, "FIRE_SHIELD");
	add(EAffect::kIceShield, "ICE_SHIELD");
	add(EAffect::kMagicGlass, "MAGIC_GLASS");
	add(EAffect::kBrokenChains, "BROKEN_CHAINS");
	add(EAffect::kForcesOfEvil, "FORCES_OF_EVIL");
	add(EAffect::kHold, "HOLD");
	if (AFF_FLAGGED(target, EAffect::kStrangled)) {
		if (AFF_FLAGGED(target, EAffect::kSilence)) {
			add(EAffect::kStrangled, "STRANGLED");
		}
	} else {
		add(EAffect::kSilence, "SILENCE");
	}
	add(EAffect::kBlind, "BLIND");
	add(EAffect::kDeafness, "DEAFNESS");
	add(EAffect::kCommander, "COMMANDER");
	if (target->IsNpc()) {
		add(EAffect::kHorse, "SADDLED");
	}
	if (UsesLongDescription(target)) {
		add(EAffect::kFly, "FLY");
	} else {
		add(EAffect::kCharmed, "CHARMED");
		if (AFF_FLAGGED(target, EAffect::kFly) && target->GetPosition() > EPosition::kSleep
			&& target->GetPosition() != EPosition::kFight
			&& !mount::IsOnHorse(target) && real_sector(target->in_room) != ESector::kOnlyFlying
			&& real_sector(target->in_room) != ESector::kUnderwater) {
			add(EAffect::kFly, "FLY");
		}
		if (AFF_FLAGGED(viewer, EAffect::kDetectPoison) && IsAffectedWithFlag(target, kAfPoison)) {
			result.emplace_back("POISONED");
		}
		if (target->IsNpc() && target->GetPosition() != EPosition::kFight
			&& AFF_FLAGGED(viewer, EAffect::kDetectMagic) && IsAffected(target, EAffect::kCapable)) {
			result.emplace_back("MAGIC_AURA");
		}
	}
	return result;
}

void ListOneChar(CharData *i, CharData *ch, ESkill mode) {
	char aura_txt[128];
	const char *positions[] =
		{
			"лежит здесь, мертвый. ",
			"лежит здесь, при смерти. ",
			"лежит здесь, без сознания. ",
			"лежит здесь, в обмороке. ",
			"спит здесь. ",
			"отдыхает здесь. ",
			"сидит здесь. ",
			"СРАЖАЕТСЯ! ",
			"стоит здесь. "
		};

	// Здесь и далее при использовании IsPoly() - патч для отображения позиций мобов типа "они" -- Ковшегуб
	const char *poly_positions[] =
		{
			"лежат здесь, мертвые. ",
			"лежат здесь, при смерти. ",
			"лежат здесь, без сознания. ",
			"лежат здесь, в обмороке. ",
			"спят здесь. ",
			"отдыхают здесь. ",
			"сидят здесь. ",
			"СРАЖАЮТСЯ! ",
			"стоят здесь. "
		};

	if (mount::IsHorse(i) && mount::IsOnHorse(i->get_master())) {
		if (ch == i->get_master()) {
			if (!IsPoly(i)) {
				act("$N несет вас на своей спине.", false, ch, nullptr, i, kToChar);
			} else {
				act("$N несут вас на своей спине.", false, ch, nullptr, i, kToChar);
			}
		}

		return;
	}

	if (mode == ESkill::kLooking) {
		if (HERE(i) && InvisOk(ch, i) && GetRealLevel(ch) >= (i->IsNpc() ? 0 : GET_INVIS_LEV(i))) {
			if (GET_RACE(i) == ENpcRace::kConstruct && privilege::IsImmortal(ch)) {
				SendMsgToChar(fmt::format("Вы разглядели {}.(предмет)\r\n", GET_PAD(i, 3)), ch);
			} else {
				SendMsgToChar(fmt::format("Вы разглядели {}.\r\n", GET_PAD(i, 3)), ch);
			}
		}
		return;
	}

	Bitvector mode_flags{0};
	if (!CanSee(ch, i)) {
		mode_flags =
			check_awake(i, kAcheckAffects | kAcheckLight | kAcheckHumming | kAcheckGlowing | kAcheckWeight);
		std::string presence;
		if (IS_SET(mode_flags, kAcheckAffects)) {
			REMOVE_BIT(mode_flags, kAcheckAffects);
			presence += fmt::format("магический ореол{}", mode_flags ? ", " : " ");
		}
		if (IS_SET(mode_flags, kAcheckLight)) {
			REMOVE_BIT(mode_flags, kAcheckLight);
			presence += fmt::format("яркий свет{}", mode_flags ? ", " : " ");
		}
		if (IS_SET(mode_flags, kAcheckGlowing)
			&& IS_SET(mode_flags, kAcheckHumming)
			&& !AFF_FLAGGED(ch, EAffect::kDeafness)) {
			REMOVE_BIT(mode_flags, kAcheckGlowing);
			REMOVE_BIT(mode_flags, kAcheckHumming);
			presence += fmt::format("шум и блеск экипировки{}", mode_flags ? ", " : " ");
		}
		if (IS_SET(mode_flags, kAcheckGlowing)) {
			REMOVE_BIT(mode_flags, kAcheckGlowing);
			presence += fmt::format("блеск экипировки{}", mode_flags ? ", " : " ");
		}
		if (IS_SET(mode_flags, kAcheckHumming)
			&& !AFF_FLAGGED(ch, EAffect::kDeafness)) {
			REMOVE_BIT(mode_flags, kAcheckHumming);
			presence += fmt::format("шум экипировки{}", mode_flags ? ", " : " ");
		}
		if (IS_SET(mode_flags, kAcheckWeight)
			&& !AFF_FLAGGED(ch, EAffect::kDeafness)) {
			REMOVE_BIT(mode_flags, kAcheckWeight);
			presence += fmt::format("бряцание металла{}", mode_flags ? ", " : " ");
		}
		presence += "выдает чье-то присутствие.\r\n";
		SendMsgToChar(utils::CAP(presence), ch);
		return;
	}

	if (ch->in_room == i->in_room && UsesLongDescription(i)) {
		std::string line;
		if (ch->IsFlagged(EPrf::kRoomFlags) || InTestZone(ch)) {
			line = fmt::format("[{:7}] ", GET_MOB_VNUM(i));
		}

		if (AFF_FLAGGED(ch, EAffect::kDetectMagic)
			&& !AFF_FLAGGED(ch, EAffect::kDetectAlign)) {
			if (AFF_FLAGGED(i, EAffect::kForcesOfEvil)) {
				line += "(черная аура) ";
			}
		}
		if (AFF_FLAGGED(ch, EAffect::kDetectAlign)) {
			if (i->IsNpc()) {
				if (NPC_FLAGGED(i, ENpcFlag::kAirCreature))
					line += "&B(аура воздуха)&R ";
				else if (NPC_FLAGGED(i, ENpcFlag::kWaterCreature))
					line += "&C(аура воды)&R ";
				else if (NPC_FLAGGED(i, ENpcFlag::kFireCreature))
					line += "&M(аура огня)&R ";
				else if (NPC_FLAGGED(i, ENpcFlag::kEarthCreature))
					line += "&G(аура земли)&R ";
			}
		}
		if (AFF_FLAGGED(i, EAffect::kInvisible))
			line += fmt::format("(невидим{}) ", grammar::SexEnding((i)->get_sex(), 6));
		if (AFF_FLAGGED(i, EAffect::kHide))
			line += fmt::format("(спрятал{}) ", grammar::SexEnding((i)->get_sex(), 2));
		if (AFF_FLAGGED(i, EAffect::kDisguise))
			line += fmt::format("(замаскировал{}) ", grammar::SexEnding((i)->get_sex(), 2));
		if (AFF_FLAGGED(i, EAffect::kFly))
			line += IsPoly(i) ? "(летят) " : "(летит) ";
		if (AFF_FLAGGED(i, EAffect::kHorse))
			line += "(под седлом) ";

		line += i->player_data.long_descr;
		AppendCompactShieldSuffix(line, ch, i);
		msdp::SendGame(ch, msdp::Category::kRoom, line, i);

		ShowAffectAuras(i, ch);

		return;
	}

	std::string name;
	if (i->IsNpc()) {
		name = i->get_npc_name() + " ";
		if (AFF_FLAGGED(i, EAffect::kHorse))
			name += "(под седлом) ";
		// CAP(std::string) возвращает копию, а не правит на месте
		name = utils::CAP(name);
	} else {
		name = fmt::format("{}{} ", i->race_or_title(), i->IsFlagged(EPlrFlag::kKiller) ? " <ДУШЕГУБ>" : "");
	}

	std::string line = AFF_FLAGGED(i, EAffect::kCharmed) ? "*" : "";
	line += name;
	if (AFF_FLAGGED(i, EAffect::kInvisible))
		line += fmt::format("(невидим{}) ", grammar::SexEnding((i)->get_sex(), 6));
	if (AFF_FLAGGED(i, EAffect::kHide))
		line += fmt::format("(спрятал{}) ", grammar::SexEnding((i)->get_sex(), 2));
	if (AFF_FLAGGED(i, EAffect::kDisguise))
		line += fmt::format("(замаскировал{}) ", grammar::SexEnding((i)->get_sex(), 2));
	if (!i->IsNpc() && !i->desc)
		line += fmt::format("(потерял{} связь) ", grammar::SexEnding((i)->get_sex(), 1));
	if (!i->IsNpc() && i->IsFlagged(EPlrFlag::kWriting))
		line += "(пишет) ";

	if (i->GetPosition() != EPosition::kFight) {
		const auto [activity, horse] = VisibleActivity(i);
		if (horse) {
			line += fmt::format("{} здесь верхом на {}. ",
					activity == Activity::kFlyingMount ? "летает" : "сидит", PersonName(horse, ch, 5));
		} else if (activity == Activity::kTethered) {
			line += fmt::format("привязан{} здесь. ", grammar::SexEnding((i)->get_sex(), 6));
		} else if (activity == Activity::kFlying) {
			line += IsPoly(i) ? "летают здесь. " : "летает здесь. ";
		} else if (activity == Activity::kSwimming) {
			line += IsPoly(i) ? "плавают здесь. " : "плавает здесь. ";
		} else {
			line += IsPoly(i) ? poly_positions[static_cast<int>(i->GetPosition())] : positions[static_cast<int>(i->GetPosition())];
		}
		if (AFF_FLAGGED(ch, EAffect::kDetectMagic) && i->IsNpc() && IsAffected(i, EAffect::kCapable))
			line += "(аура магии) ";
	} else {
		if (i->GetEnemy()) {
			line += IsPoly(i) ? "сражаются с " : "сражается с ";
			if (i->in_room != i->GetEnemy()->in_room)
				line += "чьей-то тенью";
			else if (i->GetEnemy() == ch)
				line += "ВАМИ";
			else
				line += GET_PAD(i->GetEnemy(), 4);
			if (mount::IsOnHorse(i))
				line += fmt::format(", сидя верхом на {}! ", PersonName(mount::GetHorse(i), ch, 5));
			else
				line += "! ";
		} else        // NIL fighting pointer
		{
			line += IsPoly(i) ? "колотят по воздуху" : "колотит по воздуху";
			if (mount::IsOnHorse(i))
				line += fmt::format(", сидя верхом на {}. ", PersonName(mount::GetHorse(i), ch, 5));
			else
				line += ". ";
		}
	}

	if (AFF_FLAGGED(ch, EAffect::kDetectMagic)
		&& !AFF_FLAGGED(ch, EAffect::kDetectAlign)) {
		if (AFF_FLAGGED(i, EAffect::kForcesOfEvil))
			line += "(черная аура) ";
	}
	if (AFF_FLAGGED(ch, EAffect::kDetectAlign)) {
		if (i->IsNpc()) {
			if (alignment::IsEvil(i)) {
				if (AFF_FLAGGED(ch, EAffect::kDetectMagic)
					&& AFF_FLAGGED(i, EAffect::kForcesOfEvil))
					line += "(иссиня-черная аура) ";
				else
					line += "(темная аура) ";
			} else if (alignment::IsGood(i)) {
				if (AFF_FLAGGED(ch, EAffect::kDetectMagic)
					&& AFF_FLAGGED(i, EAffect::kForcesOfEvil))
					line += "(серая аура) ";
				else
					line += "(светлая аура) ";
			} else {
				if (CanSeeAffect(ch, i, EAffect::kForcesOfEvil))
					line += "(черная аура) ";
			}
		} else {
			AddPkAuraDescription(i, aura_txt, sizeof(aura_txt));
			line += aura_txt;
			line += " ";
		}
	}
	// issue.affect-migration: one affect-category test (kAfPoison) instead of enumerating every poison
	// affect/spell -- every poison affect_type carries the kAfPoison flag (affects.xml; aconitum via poison.cpp).
	if (AFF_FLAGGED(ch, EAffect::kDetectPoison))
		if (IsAffectedWithFlag(i, kAfPoison))
			line += fmt::format("(отравлен{}) ", grammar::SexEnding((i)->get_sex(), 6));

	AppendCompactShieldSuffix(line, ch, i);
	line += "\r\n";
	msdp::SendGame(ch, msdp::Category::kRoom, line, i);

	ShowAffectAuras(i, ch);
}

char *diag_weapon_to_char(const CObjectPrototype *obj, int show_wear) {
	static char out_str[kMaxStringLength];
	int need_str = 0;

	*out_str = '\0';
	if (obj->get_type() == EObjType::kWeapon) {
		// Спрашиваем именно про класс оружия, а не про "скилл вообще". Раньше проверка
		// отсекала только kUndefined (-1), а у оружия с незаданным классом spec_param
		// равен нулю -- это ESkill::kGlobalCooldown, служебное умение с именем
		// "!cooldown". Игрок видел 'Принадлежит к классу "!cooldown"', и жалоба об этом
		// от тестера и пришла, а заготовленное сообщение про неизвестный тип не
		// показывалось никогда.
		const auto skill = static_cast<ESkill>(obj->get_spec_param());
		if (IsWeaponSkill(skill)) {
			snprintf(out_str, sizeof(out_str), "Принадлежит к классу \"%s\".\r\n", MUD::Skill(skill).name.c_str());
		} else {
			snprintf(out_str, sizeof(out_str), "!! Не принадлежит к известным типам оружия - сообщите Богам (skill=%d) !!\r\n", obj->get_spec_param());
		}
	}
	size_t str_len = strlen(out_str);
	if (show_wear) {
		if (CAN_WEAR(obj, EWearFlag::kFinger)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на палец.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kNeck)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на шею.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kBody)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на туловище.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kHead)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на голову.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kLegs)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на ноги.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kFeet)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно обуть.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kHands)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на кисти.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kArms)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на руки.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kShoulders)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на плечи.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kWaist)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на пояс.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kQuiver)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно использовать как колчан.\r\n");
		}
		if (CAN_WEAR(obj, EWearFlag::kWrist)) {
			str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно надеть на запястья.\r\n");
		}
		if (show_wear > 1) {
			if (CAN_WEAR(obj, EWearFlag::kShield)) {
				need_str = std::max(0, calc_str_req((obj->get_weight() + 1) / 2, STR_HOLD_W));
				str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len,
						"Можно использовать как щит (требуется %d %s).\r\n",
						need_str,
						grammar::GetDeclensionInNumber(need_str, grammar::EWhat::kStr));
			}
			if (CAN_WEAR(obj, EWearFlag::kWield)) {
				need_str = std::max(0, calc_str_req(obj->get_weight(), STR_WIELD_W));
				str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len,
						"Можно взять в правую руку (требуется %d %s).\r\n",
						need_str,
						grammar::GetDeclensionInNumber(need_str, grammar::EWhat::kStr));
			}
			if (CAN_WEAR(obj, EWearFlag::kHold)) {
				need_str = std::max(0, calc_str_req(obj->get_weight(), STR_HOLD_W));
				str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len,
						"Можно взять в левую руку (требуется %d %s).\r\n",
						need_str,
						grammar::GetDeclensionInNumber(need_str, grammar::EWhat::kStr));
			}
			if (CAN_WEAR(obj, EWearFlag::kBoth)) {
				need_str = std::max(0, calc_str_req(obj->get_weight(), STR_BOTH_W));
				str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len,
						"Можно взять в обе руки (требуется %d %s).\r\n",
						need_str,
						grammar::GetDeclensionInNumber(need_str, grammar::EWhat::kStr));
			}
		} else {
			if (CAN_WEAR(obj, EWearFlag::kShield)) {
				str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно использовать как щит.\r\n");
			}
			if (CAN_WEAR(obj, EWearFlag::kWield)) {
				str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно взять в правую руку.\r\n");
			}
			if (CAN_WEAR(obj, EWearFlag::kHold)) {
				str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно взять в левую руку.\r\n");
			}
			if (CAN_WEAR(obj, EWearFlag::kBoth)) {
				str_len += snprintf(out_str + str_len, sizeof(out_str) - str_len, "Можно взять в обе руки.\r\n");
			}
		}
	}
	return (out_str);
}

std::string diag_armor_type_to_char(const ObjData *obj) {
	if (obj->get_type() == EObjType::kLightArmor) {
		return "Легкий тип доспехов.\r\n";
	}
	if (obj->get_type() == EObjType::kMediumArmor) {
		return "Средний тип доспехов.\r\n";
	}
	if (obj->get_type() == EObjType::kHeavyArmor) {
		return "Тяжелый тип доспехов.\r\n";
	}
	return "";
}

char *diag_timer_to_char(const ObjData *obj) {
	static char out_str[kMaxStringLength];
	*out_str = 0;
	snprintf(out_str, sizeof(out_str), "Состояние: %s.", diag_obj_timer(obj));
	return (out_str);
}

char *diag_uses_to_char(ObjData *obj, CharData *ch) {
	static char out_str[kMaxStringLength];

	*out_str = 0;
	if (obj->get_type() == EObjType::kMagicIngredient
		&& IS_SET(obj->get_spec_param(), kItemCheckUses)
		&& IS_MANA_CASTER(ch)) {
		int i = -1;
		if ((i = GetObjRnum(obj->GetValue(ObjVal::EValueKey::kIngredientProto))) >= 0) {
			snprintf(out_str, sizeof(out_str), "Прототип: %s%s%s.\r\n",
					kColorBoldCyn, obj_proto[i]->get_PName(grammar::ECase::kNom).c_str(), kColorNrm);
		}
		size_t str_len = strlen(out_str);
		snprintf(out_str + str_len, sizeof(out_str) - str_len, "Осталось применений: %s%d&n.\r\n",
				obj->GetValue(ObjVal::EValueKey::kIngredientUses) > 100 ? "&G" : "&R", obj->GetValue(ObjVal::EValueKey::kIngredientUses));
	}
	return (out_str);
}

char *diag_shot_to_char(ObjData *obj, CharData *ch) {
	static char out_str[kMaxStringLength];

	*out_str = 0;
	if (obj->get_type() == EObjType::kMagicContaner
		&& (ch->GetClass() == ECharClass::kRanger || ch->GetClass() == ECharClass::kCharmer || IS_MANA_CASTER(ch))) {
		snprintf(out_str, sizeof(out_str), "Осталось стрел: %s%d&n.\r\n",
				obj->GetValue(ObjVal::EValueKey::kArrowCount) > 3 ? "&G" : "&R",
				obj->GetValue(ObjVal::EValueKey::kArrowCount));
	}
	return (out_str);
}

// Чтобы можно было получить только строку состяния
const char *diag_obj_timer(const ObjData *obj) {
	int prot_timer;
	if (obj->get_rnum() != kNothing) {
		if (stable_objs::IsTimerUnlimited(obj)) {
			return "нерушимо";
		}

		if (obj->get_craft_timer() > 0) {
			prot_timer = obj->get_craft_timer();// если вещь скрафчена, смотрим ее таймер а не у прототипа
		} else {
			prot_timer = obj_proto[obj->get_rnum()]->get_timer();
		}

		if (!prot_timer) {
			return "Прототип предмета имеет нулевой таймер!\r\n";
		}

		const int tm = (obj->get_timer() * 100 / prot_timer); // если вещь скрафчена, смотрим ее таймер а не у прототипа
		return print_obj_state(tm);
	}
	return "";
}

const char *print_obj_state(int tm_pct) {
	if (tm_pct < 20)
		return "ужасно";
	else if (tm_pct < 40)
		return "скоро сломается";
	else if (tm_pct < 60)
		return "плоховато";
	else if (tm_pct < 80)
		return "средне";
		//else if (tm_pct <=100) // у только что созданной шмотки значение 100% первый тик, потому <=
		//	return "идеально";
	else if (tm_pct < 1000) // проблема крафта, на хаймортах таймер больще прототипа
		return "идеально";
	else return "нерушимо";
}

// Это не совсем механика зрения, нужен отдельный модуль на тему "кто кого (не)видит"
// Но пока эти функции распиханы по всему коду, начиная с handler, по этому временно - тут
void Appear(CharData *ch, bool keep_equipment_stealth) {
	const bool appear_msg = AFF_FLAGGED(ch, EAffect::kInvisible)
		|| AFF_FLAGGED(ch, EAffect::kDisguise)
		|| AFF_FLAGGED(ch, EAffect::kHide);
	const bool had_stealth = appear_msg || AFF_FLAGGED(ch, EAffect::kSneak);

	// issue.equipment-affects-improve: keep item-sourced (permanent) stealth affects alive -- a
	// fight only suppresses their flag (see affect_total's GET_ENEMY check); deleting the affect
	// here made an equipped invisibility "wear off" and require re-equip. Castable/skill stealth
	// (no kAfFromEquipment) still breaks on action.
	RemoveAffectFromCharExceptEquipment(ch, EAffect::kInvisible);
	RemoveAffectFromCharExceptEquipment(ch, EAffect::kHide);
	RemoveAffectFromCharExceptEquipment(ch, EAffect::kSneak);
	RemoveAffectFromCharExceptEquipment(ch, EAffect::kDisguise);

	AFF_FLAGS(ch).unset(EAffect::kInvisible);
	AFF_FLAGS(ch).unset(EAffect::kHide);
	AFF_FLAGS(ch).unset(EAffect::kSneak);
	AFF_FLAGS(ch).unset(EAffect::kDisguise);

	// Вне боя волшебство надетой вещи подавлять нечем, а снятый здесь флаг возвращал только
	// полный пересчёт -- и с тех пор, как его не стало в хербите, вещевая незаметность лежала до
	// перенадевания вещи. Защёлка kEafInvisible тут не помогает: её взводит вход в бой
	// (SetFighting), а подножка зовёт Appear сама, боя не заводя, так что возвращать в
	// stop_fighting уже нечего. Поэтому вне боя зовём пересчёт сразу: он поднимет флаги заново из
	// живых источников (узел с kAfFromEquipment/kAfFromSet или флаги самой вещи) и не вернёт
	// снятое умением или кастом -- их узлов уже нет. В бою флаг так и остаётся снятым: его
	// подавляет сам affect_total по GET_ENEMY, а после боя возвращает защёлка.
	if (keep_equipment_stealth && had_stealth && !ch->GetEnemy()) {
		affect_total(ch);
	}

	// Объявлять появление, только если персонаж и вправду стал видимым: вещевую незаметность
	// пересчёт только что вернул, и "появился из пустоты" было бы неправдой.
	const bool visible_now = !AFF_FLAGGED(ch, EAffect::kInvisible)
		&& !AFF_FLAGGED(ch, EAffect::kDisguise)
		&& !AFF_FLAGGED(ch, EAffect::kHide);

	if (appear_msg && visible_now) {
		if (ch->IsNpc() || GetRealLevel(ch) < kLvlImmortal) {
			act("$n медленно появил$u из пустоты.", false, ch, nullptr, nullptr, kToRoom);
		} else {
			act("Вы почувствовали странное присутствие $n1.",
				false, ch, nullptr, nullptr, kToRoom);
		}
	}
}

bool CanSeeInDark(const CharData *ch) {
	return AFF_FLAGGED(ch, EAffect::kInfravision) || (!ch->IsNpc() && ch->IsFlagged(EPrf::kHolylight));
}

bool InvisOk(const CharData *sub, const CharData *obj) {
	return !AFF_FLAGGED(sub, EAffect::kBlind)
		&& ((!AFF_FLAGGED(obj, EAffect::kInvisible)
			|| AFF_FLAGGED(sub, EAffect::kDetectInvisible))
			&& ((!AFF_FLAGGED(obj, EAffect::kHide)
				&& !AFF_FLAGGED(obj, EAffect::kDisguise))
				|| AFF_FLAGGED(sub, EAffect::kDetectLife)));
}

bool MortCanSee(const CharData *sub, const CharData *obj, bool consider_light) {
	return HERE(obj)
		&& InvisOk(sub, obj)
		&& (!consider_light
			|| !is_dark((obj)->in_room)
			|| AFF_FLAGGED((sub), EAffect::kInfravision));
}

bool MaySee(const CharData *ch, const CharData *sub, const CharData *obj) {
	return !(GET_INVIS_LEV(ch) > 30)
		&& !AFF_FLAGGED(sub, EAffect::kBlind)
		&& (!is_dark(sub->in_room)
			|| AFF_FLAGGED(sub, EAffect::kInfravision))
		&& (!AFF_FLAGGED(obj, EAffect::kInvisible)
			|| AFF_FLAGGED(sub, EAffect::kDetectInvisible));
}

bool ImmCanSee(const CharData *sub, const CharData *obj, bool consider_light) {
	return MortCanSee(sub, obj, consider_light)
		|| (!sub->IsNpc()
			&& sub->IsFlagged(EPrf::kHolylight));
}

bool CanSee(const CharData *sub, const CharData *obj) {
	return sub == obj
		|| ((GetRealLevel(sub) >= (obj->IsNpc() ? 0 : GET_INVIS_LEV(obj)))
			&& ImmCanSee(sub, obj));
}

// issue.utils-cleaning: the "see without light" variant -- folds the old CAN_SEE_CHAR macro
// (same as CanSee but skips the room-darkness check via consider_light=false).
bool CanSeeIgnoringLight(const CharData *sub, const CharData *obj) {
	return sub == obj
		|| ((GetRealLevel(sub) >= (obj->IsNpc() ? 0 : GET_INVIS_LEV(obj)))
			&& ImmCanSee(sub, obj, false));
}

const char *PersonName(const CharData *ch, const CharData *viewer, int pad) {
	return CanSee(viewer, ch) ? GET_PAD(ch, pad) : grammar::SomebodyInCase(pad);
}

bool MortCanSeeObj(const CharData *sub, const ObjData *obj) {
	return INVIS_OK_OBJ(sub, obj)
		&& !AFF_FLAGGED(sub, EAffect::kBlind)
		&& (!is_dark(obj->get_in_room())
			|| obj->has_flag(EObjFlag::kGlow)
			|| (IS_CORPSE(obj)
				&& AFF_FLAGGED(sub, EAffect::kInfravision))
			|| CanUseFeat(sub, EFeat::kDarkReading));
}

bool CanSeeObj(const CharData *sub, const ObjData *obj) {
	return (obj->get_worn_by() == sub
		|| obj->get_carried_by() == sub
		|| (obj->get_in_obj()
			&& (obj->get_in_obj()->get_worn_by() == sub
				|| obj->get_in_obj()->get_carried_by() == sub))
		|| MortCanSeeObj(sub, obj)
		|| (!sub->IsNpc()
			&& (sub)->IsFlagged(EPrf::kHolylight)));
}

}  // namespace sight

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
