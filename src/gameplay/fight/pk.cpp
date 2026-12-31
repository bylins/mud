/* ************************************************************************
*   File: pk.cpp                                        Part of Bylins    *
*  Usage: ПК система                                                      *
*                                                                         *
*  All rights reserved.  See license.doc for complete information.        *
*                                                                         *
*  CircleMUD is based on DikuMUD, Copyright (C) 1990, 1991.               *
* 									  *
*  $Author$                                                        *
*  $Date$                                           *
*  $Revision$                                                      *
************************************************************************ */

#include "pk.h"
#include "engine/network/msdp/combat_ids.h"
#include "utils/native_text.h"
#include <fmt/format.h>
#include "administration/privilege.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/mount.h"

#include "utils/buffered_file_writer.h"

#include "engine/db/global_objects.h"
#include "engine/ui/color.h"
#include "gameplay/clans/house.h"
#include "engine/core/char_equip_flags.h"
#include "engine/core/char_handler.h"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/inventory.h"
#include "utils/utils_string.h"
#include "fight.h"
#include "gameplay/classes/pc_classes.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/mechanics/groups.h"
#include "engine/db/player_index.h"
#include "utils/accum_profiler.h"

void SetWait(CharData *ch, int waittime, int victim_in_room);

#define FirstPK  1
#define SecondPK 5
#define ThirdPK     10
#define FourthPK 20
#define FifthPK  30
#define KillerPK 25 //уникальных игроков

// Временные константы в минутах реального времени
#define KILLER_UNRENTABLE  30
#define REVENGE_UNRENTABLE 10
#define CLAN_REVENGE       10
#define THIEF_UNRENTABLE   30
#define BATTLE_DURATION    3
#define SPAM_PK_TIME       30
#define PENTAGRAM_TIME     5
#define BLOODY_DURATION    30

// Временные константы в секундах реального времени
#define TIME_PK_GROUP      5

// Временные константы в часах реального времени
#define TIME_GODS_CURSE    192

#define MAX_PKILL_FOR_PERIOD 3

int pk_count(CharData *ch) {
	int i = 0;
	for (const auto &[uid, pk] : ch->pk_map) {
		i += pk.kill_num;
	}
	return i;
}

bool check_agrobd(CharData *ch) {
	if (ch->agrobd)
		return true;
	return false;
}

PkMemory *findPKEntry(CharData *agressor, CharData *victim) {
	auto it = agressor->pk_map.find(victim->get_uid());
	if (it != agressor->pk_map.end()) {
		return &it->second;
	}
	return nullptr;
}

//Количество убитых игроков (уникальное мыло) int
int pk_player_count(CharData *ch) {
	unsigned count = 0;
	for (auto it = ch->pk_map.begin(); it != ch->pk_map.end(); ++it) {
		long i = GetPtableByUnique(it->first);
		bool flag = true;
		for (auto jt = std::next(it); jt != ch->pk_map.end() && flag; ++jt) {
			long j = GetPtableByUnique(jt->first);
			flag = player_table[i].mail != player_table[j].mail;
		}
		if (flag) ++count;
	}
	return count;
}

int pk_calc_spamm(CharData *ch) {
	int count = 0;
	for (auto it = ch->pk_map.begin(); it != ch->pk_map.end(); ++it) {
		const auto &pk = it->second;
		if (time(nullptr) - pk.kill_at <= SPAM_PK_TIME * 60) {
			long i = GetPtableByUnique(it->first);
			bool spamPK = true;
			for (auto jt = std::next(it); jt != ch->pk_map.end() && spamPK; ++jt) {
				const auto &pkg = jt->second;
				long j = GetPtableByUnique(jt->first);
				// Cчитаем убийства со временем больше TIME_PK_GROUP (5 секунд) и чаров с разных мыл
				spamPK = !(MAX(pk.kill_at, pkg.kill_at) - MIN(pk.kill_at, pkg.kill_at) <= TIME_PK_GROUP
					|| player_table[i].mail == player_table[j].mail);
			}
			if (spamPK) {
				++count;
			}
		}
	}
	return (count);
}

void pk_check_spamm(CharData *ch) {
	if (pk_calc_spamm(ch) > MAX_PKILL_FOR_PERIOD) {
		SET_BIT(ch->player_specials->saved.GodsLike, EGf::kGodscurse);
		punishments::Get(ch, punishments::EType::kGcurse).duration = time(0) + TIME_GODS_CURSE * 60 * 60;
		act("Боги прокляли тот день, когда ты появился на свет!", false, ch, 0, 0, kToChar);
	}
	if (pk_player_count(ch) >= KillerPK) {
		ch->SetFlag(EPlrFlag::kKiller);
	}
}

// функция переводит переменные *pkiller и *pvictim на хозяев, если это чармы
void pk_translate_pair(CharData **pkiller, CharData **pvictim) {
	if (pkiller != nullptr && pkiller[0] != nullptr && !pkiller[0]->purged()) {
		if (pkiller[0]->IsNpc()
			&& pkiller[0]->has_master()
			&& AFF_FLAGGED(pkiller[0], EAffect::kCharmed)
			&& pkiller[0]->in_room == pkiller[0]->get_master()->in_room) {
			pkiller[0] = pkiller[0]->get_master();
		}
	}
	if (pvictim != nullptr && pvictim[0] != nullptr && !pvictim[0]->purged()) {
		if (pvictim[0]->IsNpc()
			&& pvictim[0]->has_master()
			&& (AFF_FLAGGED(pvictim[0], EAffect::kCharmed)
				|| mount::IsHorse(pvictim[0]))) {
			if (pvictim[0]->in_room == pvictim[0]->get_master()->in_room) {
				if (HERE(pvictim[0]->get_master()))
					pvictim[0] = pvictim[0]->get_master();
			}
		}

		if (!HERE(pvictim[0])) {
			pvictim[0] = nullptr;
		}
	}
}

// agressor совершил противоправные действия против victim
// выдать/обновить клан-флаг
void pk_update_clanflag(CharData *agressor, CharData *victim) {
	const long uid = victim->get_uid();

	if (privilege::IsGod(victim) && agressor->pk_map.count(uid) == 0) {
		agressor->save_char();
		agressor->agrobd = true;
		return;
	}

	auto &pk = agressor->pk_map[uid];
	pk.unique = uid;

	if (victim->desc && (!privilege::IsGod(victim))) {
		if (pk.clan_exp > time(nullptr)) {
			act("Вы продлили право клановой мести $N2!", false, victim, 0, agressor, kToChar);
			act("$N продлил$G право еще раз отомстить вам!", false, agressor, 0, victim, kToChar);
		} else {
			act("Вы получили право клановой мести $N2!", false, victim, 0, agressor, kToChar);
			act("$N получил$G право на ваш отстрел!", false, agressor, 0, victim, kToChar);
		}
	}
	pk.clan_exp = time(nullptr) + CLAN_REVENGE * 60;
	agressor->save_char();
	agressor->agrobd = true;
	return;
}

// victim убил agressor (оба в кланах)
// снять клан-флаг у agressor
void pk_clear_clanflag(CharData *agressor, CharData *victim) {
	auto it = agressor->pk_map.find(victim->get_uid());
	if (it == agressor->pk_map.end())
		return;

	auto &pk = it->second;
	if (pk.clan_exp > time(nullptr)) {
		act("Вы использовали право клановой мести $N2.", false, victim, 0, agressor, kToChar);
	}
	pk.clan_exp = 0;

	return;
}

// Продлевается время поединка и БД
void pk_update_revenge(CharData *agressor, CharData *victim, int attime, int renttime) {
	const long uid = victim->get_uid();
	auto it = agressor->pk_map.find(uid);
	if (it == agressor->pk_map.end() && !attime && !renttime) {
		return;
	}
	auto &pk = agressor->pk_map[uid];
	pk.unique = uid;
	pk.battle_exp = time(nullptr) + attime * 60;
	// Боевые действия не выдаются своим: ни согруппникам, ни содружинникам. Внутри дружины
	// ратники разберутся сами, а запирать им постой из-за того, что кто-то задел чужого
	// подчинённого или бросил на согруппника слово возврата, незачем.
	if (!group::same_group(agressor, victim) && !group::same_clan(agressor, victim)) {
		agressor->player_specials->may_rent = MAX(NORENTABLE(agressor), time(nullptr) + renttime * 60);
	}
	return;
}

// agressor совершил противоправные действия против victim
// 1. выдать флаг
// 2. начать поединок
// 3. если нужно, начать БД
void pk_increment_kill(CharData *agressor, CharData *victim, int rent, bool flag_temp) {

	if (ROOM_FLAGGED(agressor->in_room, ERoomFlag::kNoBattle) || ROOM_FLAGGED(victim->in_room, ERoomFlag::kNoBattle)) {
		may_kill_here(agressor, victim, NoArgument);
		return;
	}

	if (CLAN(agressor) && (CLAN(victim) || flag_temp)) {
		pk_update_clanflag(agressor, victim);
	} else {
		const long uid = victim->get_uid();
		if (!privilege::IsGod(victim) || agressor->pk_map.count(uid) > 0) {
			auto &pk = agressor->pk_map[uid];
			pk.unique = uid;
			if (victim->desc) {
				if (pk.kill_num > 0) {
					act("Вы получили право еще раз отомстить $N2!", false, victim, 0, agressor, kToChar);
					act("$N получил$G право еще раз отомстить вам!", false, agressor, 0, victim, kToChar);
				} else {
					act("Вы получили право отомстить $N2!", false, victim, 0, agressor, kToChar);
					act("$N получил$G право на ваш отстрел!", false, agressor, 0, victim, kToChar);
				}
			}
			pk.kill_num++;
			pk.kill_at = time(nullptr);
			// saving first agression room
			AGRESSOR(agressor) = GET_ROOM_VNUM(agressor->in_room);
			pk_check_spamm(agressor);
		}
	}

	AGRO(agressor) = MAX(AGRO(agressor), time(nullptr) + KILLER_UNRENTABLE * 60);
	agressor->agrobd = true;
	pk_update_revenge(agressor, victim, BATTLE_DURATION, rent ? KILLER_UNRENTABLE : 0);
	pk_update_revenge(victim, agressor, BATTLE_DURATION, rent ? REVENGE_UNRENTABLE : 0);
	for (int i = 0; i < EEquipPos::kNumEquipPos; i++) {
		ObjData *p_item;
		if (GET_EQ(agressor, i)) {
			p_item = GET_EQ(agressor, i);
			if (invalid_no_class(agressor, p_item)) {
				PlaceObjToInventory(UnequipChar(agressor, i, CharEquipFlags()), agressor);
				remove_otrigger(p_item, agressor);
			}
		}
		if (GET_EQ(victim, i)) {
			p_item = GET_EQ(victim, i);
			if (invalid_no_class(victim, p_item)) {
				PlaceObjToInventory(UnequipChar(victim, i, CharEquipFlags()), victim);
				remove_otrigger(p_item, victim);
			}
		}
	}
	agressor->save_char();
	victim->save_char();
	return;
}

void pk_decrement_kill(CharData *agressor, CharData *victim) {

	if (CLAN(agressor) && CLAN(victim)) {
		pk_clear_clanflag(agressor, victim);
		return;
	}

	auto it = agressor->pk_map.find(victim->get_uid());
	if (it == agressor->pk_map.end()) {
		return;
	}
	auto &pk = it->second;

	if (CLAN(agressor) && pk.clan_exp > 0) {
		pk_clear_clanflag(agressor, victim);
		return;
	}

	if (pk.thief_exp > time(nullptr)) {
		act("Вы отомстили $N2 за воровство.", false, victim, 0, agressor, kToChar);
		pk.thief_exp = 0;
		return;
	}

	if (pk.kill_num) {
		if (--(pk.kill_num) == 0) {
			act("Вы больше не можете мстить $N2.", false, victim, 0, agressor, kToChar);
		}
		pk.revenge_num = 0;
	}
	return;
}

// очередная попытка реализовать месть со стороны agressor
int pk_increment_revenge(CharData *agressor, CharData *victim) {
	auto it = victim->pk_map.find(agressor->get_uid());
	if (it == victim->pk_map.end()) {
		mudlog("Инкремент реализации без флага мести!", CMP, kLvlGod, SYSLOG, true);
		return 0;
	}
	auto &pk = it->second;
	if (CLAN(agressor) && (CLAN(victim) || pk.clan_exp > time(nullptr))) {
		pk_update_clanflag(agressor, victim);
		return 0;
	}
	if (!pk.kill_num) {
		return 0;
	}
	act("Вы использовали право мести $N2.", false, agressor, 0, victim, kToChar);
	act("$N отомстил$G вам.", false, victim, 0, agressor, kToChar);
	++(pk.revenge_num);
	return pk.revenge_num;
}

void pk_increment_gkill(CharData *agressor, CharData *victim) {
	if (!AFF_FLAGGED(victim, EAffect::kGroup)) {
		pk_increment_kill(agressor, victim, true, false);
		return;
	}

	CharData *leader;
	bool has_clanmember = false;
	if (!privilege::IsGod(victim)) {
		has_clanmember = has_clan_members_in_group(victim);
	}

	leader = victim->has_master() ? victim->get_master() : victim;

	if (AFF_FLAGGED(leader, EAffect::kGroup)
		&& leader->in_room == victim->in_room
		&& pk_action_type(agressor, leader) > PK_ACTION_FIGHT) {
		pk_increment_kill(agressor, leader, leader == victim, has_clanmember);
	}
	for (auto *f : leader->followers) {
		if (AFF_FLAGGED(f, EAffect::kGroup)
			&& f->in_room == victim->in_room
			&& pk_action_type(agressor, f) > PK_ACTION_FIGHT) {
			pk_increment_kill(agressor, f, f == victim, has_clanmember);
		}
	}
}

bool pk_agro_action(CharData *agressor, CharData *victim) {
	utils::CAccumScope profile_scope(utils::ViolenceProfiler(), "pk_agro");
	pk_translate_pair(&agressor, &victim);
	if (victim == nullptr) {
		return false;
	}

	const int pkType = pk_action_type(agressor, victim);

	// issue.spell-ally-aggression: police only a genuinely hostile PK classification here.
	// PK_ACTION_NO (self, an NPC on either side, arena / no-battle rooms, ...) is not an
	// aggressive act -- it must not trigger clan-castle eviction or PK bookkeeping. This is
	// the single chokepoint every offensive ability funnels through (melee, skills, spells)
	// and stays correct once skills and spells share one ability pipeline.
	if (pkType == PK_ACTION_NO) {
		return true;
	}
	// если клан-замок - выдворяем за пределы
	if (ROOM_FLAGGED(agressor->in_room, ERoomFlag::kHouse) && !ROOM_FLAGGED(agressor->in_room, ERoomFlag::kArena) && CLAN(agressor)) {
		if (victim->GetEnemy() != nullptr)
			stop_fighting(victim, false);
		if (agressor->GetEnemy() != nullptr)
			stop_fighting(agressor, false);
		act("$n был$g выдворен$a за пределы замка!", true, agressor, 0, 0, kToRoom);
		RemoveCharFromRoom(agressor);
		if (IsFemale(agressor)) {
			SendMsgToChar("Охолонись малая, на своих бросаться не дело!\r\n", agressor);
		} else {
			SendMsgToChar("Охолонись малец, на своих бросаться не дело!\r\n", agressor);
		}
		SendMsgToChar("Защитная магия взяла вас за шиворот и выкинула вон из замка!\r\n", agressor);
		PlaceCharToRoom(agressor, GetRoomRnum(CLAN(agressor)->out_rent));
		sight::look_at_room(agressor, GetRoomRnum(CLAN(agressor)->out_rent));
		act("$n свалил$u с небес, выкрикивая какие-то ругательства!", true, agressor, 0, 0, kToRoom);
		SetWait(agressor, 1, true);
		return false;
	}

	switch (pkType) {
		case PK_ACTION_REVENGE:
			if (pk_increment_revenge(agressor, victim) >= MAX_REVENGE) {
				pk_decrement_kill(agressor, victim);
			}
			pk_update_revenge(agressor, victim, BATTLE_DURATION, REVENGE_UNRENTABLE);
			pk_update_revenge(victim, agressor, BATTLE_DURATION, REVENGE_UNRENTABLE);
			break;
		case PK_ACTION_FIGHT: pk_update_revenge(agressor, victim, BATTLE_DURATION, REVENGE_UNRENTABLE);
			pk_update_revenge(victim, agressor, BATTLE_DURATION, REVENGE_UNRENTABLE);
			break;

		case PK_ACTION_KILL:
			if (privilege::IsGod(agressor) || privilege::IsGod(victim)) {
				break;
			}
			pk_increment_gkill(agressor, victim);
			break;
	}

	return true;
}

// * Пришлось дублировать функцию для суммона, чтобы спасти душиков, т.е я удалил проверку на душиков
int pk_action_type_summon(CharData *agressor, CharData *victim) {
	pk_translate_pair(&agressor, &victim);
	if (victim == nullptr) {
		return false;
	}

	if (!agressor || !victim || agressor == victim
		|| ROOM_FLAGGED(agressor->in_room, ERoomFlag::kArena)
		|| ROOM_FLAGGED(victim->in_room, ERoomFlag::kArena)
		|| agressor->IsNpc() || victim->IsNpc()) {
		return PK_ACTION_NO;
	}

	auto it = agressor->pk_map.find(victim->get_uid());
	if (it != agressor->pk_map.end() && it->second.battle_exp > time(nullptr)) {
		return PK_ACTION_FIGHT;
	}

	auto jt = victim->pk_map.find(agressor->get_uid());
	if (jt != victim->pk_map.end()) {
		const auto &pk = jt->second;
		if (pk.battle_exp > time(nullptr))
			return PK_ACTION_FIGHT;
		if (CLAN(agressor) &&    // атакующий должен быть в клане
			// CLAN(victim)   && // атакуемый может быть и не в клане
			// это значит, что его исключили на время
			// действия клан-флага
			pk.clan_exp > time(nullptr))
			return PK_ACTION_REVENGE;    // месть по клан-флагу
		if (pk.kill_num && !(CLAN(agressor) && CLAN(victim)) && !privilege::IsGod(agressor))
			return PK_ACTION_REVENGE;    // обычная месть
		if (pk.thief_exp > time(nullptr) && (!privilege::IsGod(agressor)))
			return PK_ACTION_REVENGE;    // месть вору
	}

	return PK_ACTION_KILL;
}

void pk_thiefs_action(CharData *thief, CharData *victim) {
	pk_translate_pair(&thief, &victim);
	if (victim == nullptr) {
//		mudlog("Противник исчез при ПК куда-то! функция 3", CMP, kLevelGod, SYSLOG, true);
		return;
	}

	switch (pk_action_type(thief, victim)) {
		case PK_ACTION_NO: return;

		case PK_ACTION_FIGHT:
		case PK_ACTION_REVENGE:
		case PK_ACTION_KILL: {
			// продлить/установить флаг воровства
			const long uid = victim->get_uid();
			if (thief->pk_map.count(uid) > 0 || privilege::IsGod(victim) || privilege::IsGod(thief)) {
				break;
			}
			auto &pk = thief->pk_map[uid];
			pk.unique = uid;
			act("$N получил$G право на ваш отстрел!", false, thief, 0, victim, kToChar);
			pk.thief_exp = time(nullptr) + THIEF_UNRENTABLE * 60;
			thief->player_specials->may_rent = MAX(NORENTABLE(thief), time(nullptr) + THIEF_UNRENTABLE * 60);
			break;
		}
	}
	return;
}

void pk_revenge_action(CharData *killer, CharData *victim) {
	if (killer) {
		pk_translate_pair(&killer, nullptr);
		if (victim == nullptr) {
			return;
		}
		if (!killer->IsNpc() && !victim->IsNpc()) {
			// один флаг отработал
			pk_decrement_kill(victim, killer);
			// остановить разборку, убийце установить признак БД
			pk_update_revenge(killer, victim, 0, REVENGE_UNRENTABLE);
		}
	}
	// завершить все поединки, в которых участвовал victim
	for (auto d = descriptor_list; d; d = d->next) {
		if (d->state != EConState::kPlaying)
			continue;
		pk_update_revenge(victim, d->character.get(), 0, 0);
		pk_update_revenge(d->character.get(), victim, 0, 0);
	}
}

int pk_action_type(CharData *agressor, CharData *victim) {
	pk_translate_pair(&agressor, &victim);

	if (!agressor || !victim || agressor == victim
		|| ROOM_FLAGGED(agressor->in_room, ERoomFlag::kArena)
		|| ROOM_FLAGGED(victim->in_room, ERoomFlag::kArena)
		|| agressor->IsNpc() || victim->IsNpc()
		|| (agressor != victim
			&& (ROOM_FLAGGED(agressor->in_room, ERoomFlag::kNoBattle) || ROOM_FLAGGED(victim->in_room, ERoomFlag::kNoBattle))))
		return PK_ACTION_NO;

	if (victim->IsFlagged(EPlrFlag::kKiller) || (AGRO(victim) && NORENTABLE(victim)))
		return PK_ACTION_FIGHT;

	auto it = agressor->pk_map.find(victim->get_uid());
	if (it != agressor->pk_map.end() && it->second.battle_exp > time(nullptr)) {
		return PK_ACTION_FIGHT;
	}

	auto jt = victim->pk_map.find(agressor->get_uid());
	if (jt != victim->pk_map.end()) {
		const auto &pk = jt->second;
		if (pk.battle_exp > time(nullptr))
			return PK_ACTION_FIGHT;
		if (CLAN(agressor) && pk.clan_exp > time(nullptr))
			return PK_ACTION_REVENGE;    // месть по клан-флагу
		if (pk.kill_num && !(CLAN(agressor) && CLAN(victim)))
			return PK_ACTION_REVENGE;    // обычная месть
		if (pk.thief_exp > time(nullptr))
			return PK_ACTION_REVENGE;    // месть вору
	}

	return PK_ACTION_KILL;
}

const char *GetPkNameColor(CharData *victim) {
	auto i = pk_count(victim);
	if (i >= FifthPK) {
		return kColorBoldRed;
	} else if (i >= FourthPK) {
		return kColorBoldMag;
	} else if (i >= ThirdPK) {
		return kColorBoldYel;
	} else if (i >= SecondPK) {
		return kColorBoldCyn;
	} else if (i >= FirstPK) {
		return kColorBoldGrn;
	} else {
		return kColorNrm;
	}
}

void AddPkAuraDescription(CharData *victim, char *str, size_t str_size) {
	auto i = pk_count(victim);
	if (i >= FifthPK) {
		snprintf(str, str_size, "%s(кровавая аура)%s", kColorRed, kColorBoldRed);
		return;
	} else if (i >= FourthPK) {
		snprintf(str, str_size, "%s(пурпурная аура)%s", kColorBoldMag, kColorBoldRed);
		return;
	} else if (i >= ThirdPK) {
		snprintf(str, str_size, "%s(желтая аура)%s", kColorBoldYel, kColorBoldRed);
		return;
	} else if (i >= SecondPK) {
		snprintf(str, str_size, "%s(голубая аура)%s", kColorBoldCyn, kColorBoldRed);
		return;
	} else if (i >= FirstPK) {
		snprintf(str, str_size, "%s(зеленая аура)%s", kColorBoldGrn, kColorBoldRed);
		return;
	} else {
		snprintf(str, str_size, "%s(чистая аура)%s", kColorBoldBlk, kColorBoldRed);
		return;
	}
}

// Печать списка пк
std::string pk_list_sprintf(CharData *ch) {
	std::string out("ПК список:\r\n"
					"              Имя    Kill Rvng Clan Batl Thif\r\n");
	for (const auto &[uid, pk] : ch->pk_map) {
		auto temp = GetPlayerNameByUnique(uid);
		// Ширину имени считает fmt: printf меряет её в байтах, и русское имя ломало столбец
		// (issue #3797).
		out += fmt::format("{:>20} {:4d} {:4d}",
						   temp.empty() ? "<УДАЛЕН>" : temp, pk.kill_num, pk.revenge_num);

		// три счётчика печатаются одинаково: сколько секунд осталось, либо прочерк
		for (const auto expire : {pk.clan_exp, pk.battle_exp, pk.thief_exp}) {
			if (expire > time(nullptr)) {
				out += fmt::format(" {:4}", static_cast<long>(expire - time(nullptr)));
			} else {
				out += "    -";
			}
		}

		out += "\r\n";
	}
	return out;
}

void do_revenge(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	int found = false;
	bool bOnlineOnly;

	if (ch->IsNpc())
		return;

	char arg1[kMaxInputLength];
	char arg2[kMaxInputLength];
	*arg1 = '\0';
	*arg2 = '\0';
	two_arguments(argument, arg1, arg2);

	// отображать только находящихся онлайн
	bOnlineOnly = !(utils::IsAbbr(arg2, "все") || utils::IsAbbr(arg2, "all"));

	std::string out;

	// "месть мне [все]"
	// кто может мне отомстить
	if (utils::IsAbbr(arg1, "мне") || utils::IsAbbr(arg1, "me")) {
		if (bOnlineOnly) {
			out += "Вам имеют право отомстить (находятся сейчас онлайн):\r\n";
		} else {
			out += "Вам имеют право отомстить (полный список):\r\n";
		}
		for (const auto &[uid, pk] : ch->pk_map) {
			// если местей нет, проверяем на БД
			if ((pk.kill_num == 0) && !(pk.battle_exp > time(nullptr))) {
				continue;
			}

			auto temp = GetPlayerNameByUnique(uid);
			if (temp.empty()) {
				continue;
			}

			native_text::capitalize_first(temp);
			// если нада исключаем тех, кто находится оффлайн
			if (bOnlineOnly) {
				for (const auto &tch : character_list) {
					if (tch->IsNpc()) {
						continue;
					}

					if (tch->get_uid() == uid) {
						found = true;
						if (pk.battle_exp > time(nullptr)) {
							out += fmt::format("  {:<40} <БОЕВЫЕ ДЕЙСТВИЯ>\r\n", temp);
						} else {
							out += fmt::format("  {:<40} {:3} {:3}\r\n", temp, pk.kill_num, pk.revenge_num);
						}
						break;
					}
				}
			} else {
				found = true;
				if (pk.battle_exp > time(nullptr)) {
					out += fmt::format("  {:<40} <БОЕВЫЕ ДЕЙСТВИЯ>\r\n", temp);
				} else {
					out += fmt::format("  {:<40} {:3} {:3}\r\n", temp, pk.kill_num, pk.revenge_num);
				}
			}
		}

		if (found) {
			SendMsgToChar(out, ch);
		} else {
			SendMsgToChar("Ни у кого нет права мести вам.\r\n", ch);
		}

		return;
	}

	found = false;
	out.clear();
	for (const auto &tch : character_list) {
		if (tch->IsNpc()) {
			continue;
		}
		if (*arg1 && !isname(GET_NAME(tch), arg1)) {
			continue;
		}

		auto it = tch->pk_map.find(ch->get_uid());
		if (it != tch->pk_map.end()) {
			auto &pk = it->second;
			if (pk.revenge_num >= MAX_REVENGE && pk.battle_exp <= time(nullptr)) {
				pk_decrement_kill(tch.get(), ch);
			}

			// Сначала проверка клан флага
			if (CLAN(ch) && pk.clan_exp > time(nullptr)) {
				out += fmt::format("  {:<40} <ВОЙНА>\r\n", GET_NAME(tch));
			} else if (pk.clan_exp > time(nullptr)) {
				out += fmt::format("  {:<40} <ВРЕМЕННЫЙ ФЛАГ>\r\n", GET_NAME(tch));
			} else if (pk.kill_num + pk.revenge_num > 0) {
				out += fmt::format("  {:<40} {:3} {:3}\r\n",
						GET_NAME(tch), pk.kill_num, pk.revenge_num);
			} else {
				continue;
			}

			found = true;
		}
	}

	// Раньше строка списка дописывалась в общий буфер и он отправлялся прямо в цикле:
	// второй враг приезжал вместе с первым, третий -- вместе с первыми двумя. Шлём один раз.
	if (found) {
		SendMsgToChar("Вы имеете право отомстить :\r\n", ch);
		SendMsgToChar(out, ch);
	} else {
		SendMsgToChar("Вам некому мстить.\r\n", ch);
	}
}

void do_forgive(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	bool bForgive = false;

	if (ch->IsNpc())
		return;

	if (NORENTABLE(ch)) {
		SendMsgToChar("Вам сначала стоит завершить боевые действия.\r\n", ch);
		return;
	}

	char name[kMaxInputLength];
	one_argument(argument, name);
	if (!*name) {
		SendMsgToChar("Кого вы хотите простить?\r\n", ch);
		return;
	}

	CharData *found = nullptr;
	for (const auto &tch : character_list) {
		if (tch->IsNpc()
			|| !sight::CanSeeIgnoringLight(ch, tch)
			|| !isname(GET_NAME(tch), name)) {
			continue;
		}

		// попытка простить самого себя
		if (ch == tch.get()) {
			bForgive = true;

			break;
		}

		found = tch.get();
		auto it = tch->pk_map.find(ch->get_uid());
		if (it != tch->pk_map.end()) {
			auto &pk = it->second;
			// может нам нечего прощать?
			if (pk.kill_num != 0) {
				bForgive = true;
			}
			pk.kill_num = 0;
			pk.kill_at = 0;
			pk.revenge_num = 0;
			pk.battle_exp = 0;
			pk.thief_exp = 0;
			pk.clan_exp = 0;
		}

		if (bForgive) {
			pk_update_revenge(ch, tch.get(), 0, 0);
		}

		break;
	}

	if (found) {
		if (bForgive) {
			act("Вы великодушно простили $N3.", false, ch, 0, found, kToChar);
			act("$N великодушно простил$G вас!", false, found, 0, ch, kToChar);
		} else {
			act("$N не нуждается в вашем прощении.", false, ch, 0, found, kToChar);
		}
	} else {
		if (bForgive) {
			SendMsgToChar("Для отпущения грехов Боги рекомендуют воспользоваться церковью.\r\n", ch);
		} else {
			SendMsgToChar("Похоже, этого игрока нет в игре.\r\n", ch);
		}
	}
}

void pk_free_list(CharData *ch) {
	ch->pk_map.clear();
}

// сохранение списка пк-местей в файл персонажа
void save_pkills(CharData *ch, BufferedFileWriter &saved) {
	saved.printf("Pkil:\n");
	for (auto it = ch->pk_map.begin(); it != ch->pk_map.end() && !ch->IsFlagged(EPlrFlag::kDeleted);) {
		auto &pk = it->second;
		if (pk.kill_num > 0 && IsCorrectUnique(pk.unique)) {
			if (pk.revenge_num >= MAX_REVENGE && pk.battle_exp <= time(nullptr)) {
				CharData *result = nullptr;
				for (const auto &tch : character_list) {
					if (!tch->IsNpc() && tch->get_uid() == pk.unique) {
						result = tch.get();
						break;
					}
				}

				if (--(pk.kill_num) == 0 && nullptr != result) {
					act("Вы больше не можете мстить $N2.", false, result, 0, ch, kToChar);
				}
				pk.revenge_num = 0;
			}

			if (pk.kill_num <= 0) {
				it = ch->pk_map.erase(it);
				continue;
			}
			saved.printf("%ld %ld %ld\n", pk.unique, pk.kill_num, pk.revenge_num);
		}
		++it;
	}
	saved.printf("~\n");
}

// Проверка может ли ch начать аргессивные действия против victim
int may_kill_here(CharData *ch, CharData *victim, char *argument) {
	if (!victim)
		return true;

	if (ch->IsFlagged(EMobFlag::kNoFight))
		return (false);

	if (victim->IsFlagged(EMobFlag::kNoFight)) {
		act("Боги предотвратили ваше нападение на $N3.", false, ch, 0, victim, kToChar);
		return (false);
	}
	//запрет на любые агры
	if (ch != victim && (ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoBattle) || ROOM_FLAGGED(victim->in_room, ERoomFlag::kNoBattle))) {
		SendMsgToChar("Высшие силы воспретили здесь сражаться!\r\n", ch);
		return (false);
	}
	// не агрим чарами <=10 на чаров >=20
	if (!victim->IsNpc() && !ch->IsNpc() && GetRealLevel(ch) <= 10
		&& GetRealLevel(victim) >= 20 && !(pk_action_type(ch, victim) & (PK_ACTION_REVENGE | PK_ACTION_FIGHT))) {
		act("Вы еще слишком слабы, чтобы напасть на $N3.", false, ch, 0, victim, kToChar);
		return (false);
	}
	// уже идёт сражение
	if ((ch->GetEnemy() && ch->GetEnemy() == victim)
		|| (victim->GetEnemy() && victim->GetEnemy() == ch)) {
		return true;
	}
	// Один из участников в мирной комнате
	if (ch != victim && !ROOM_FLAGGED(victim->in_room, ERoomFlag::kArena)
		&& (ROOM_FLAGGED(ch->in_room, ERoomFlag::kPeaceful)
			|| ROOM_FLAGGED(victim->in_room, ERoomFlag::kPeaceful))) {
		// но это специальные мобы
		if (victim->IsFlagged(EMobFlag::kHorde))
			return true;
		if (ch->IsFlagged(EMobFlag::kIgnoresPeaceRoom) && !IsCharmice(ch))
			return true;
		// моб по триггеру имеет право
		if (ch->IsNpc() && ch->get_rnum() == GetMobRnum(kDgCasterProxy))
			return true;
		// богам, мстящим и продолжающим агро-бд можно
		if (privilege::IsGod(ch) || pk_action_type(ch, victim) & (PK_ACTION_REVENGE | PK_ACTION_FIGHT))
			return true;
		SendMsgToChar("Здесь слишком мирно, чтобы начинать драку...\r\n", ch);
		return false;
	}
	//Проверка на чармиса(своего или группы)
	if (argument) {
		skip_spaces(&argument);
		if (victim && IsCharmice(victim) && victim->get_master() && !victim->get_master()->IsNpc()) {
			if (!name_cmp(victim, argument)
				&& (*argument != '@' || msdp::ResolveCombatId(ch, argument) != victim)) {
				SendMsgToChar(ch, "Для исключения незапланированной агрессии введите имя жертвы полностью.\r\n");
				return false;
			}
		}
		return true;
	}
	return true;
}

// Определяет необходимость вводить
// имя жертвы полностью для начала агродействий
bool need_full_alias(CharData *ch, CharData *opponent) {
	// Цель - НПЦ, не являющаяся чармисом игрока
	if (opponent->IsNpc() && (!opponent->has_master() || opponent->get_master()->IsNpc())) {
		return false;
	}
	// Уже воюю?
	if (ch->GetEnemy() == opponent || opponent->GetEnemy() == ch) {
		return false;
	}
	return true;
}

//Проверка, является ли строка arg полным именем ch
int name_cmp(CharData *ch, const char *arg) {
	// алиасы не бывают цветными; длина их ничем не ограничена, поэтому без буферов
	std::string remains = ch->GetCharAliases();
	while (!remains.empty()) {
		const std::string part = utils::ExtractFirstArgumentLower(remains, remains);
		if (!str_cmp(arg, part.c_str())) {
			return true;
		}
	}
	return false;
}

// Проверка потенциальной возможности агродействий
// true - агродействие разрешено, false - агродействие запрещено
int check_pkill(CharData *ch, CharData *opponent, const char *arg) {
	if (!need_full_alias(ch, opponent))
		return true;

	// Имя не указано?
	if (!*arg)
		return true;

	// Only a live, personal token resolving to this exact opponent confirms intent.
	if (*arg == '@')
		return msdp::ResolveCombatId(ch, arg) == opponent;

	while (*arg && (*arg == '.' || (*arg >= '0' && *arg <= '9')))
		++arg;

	log("check_pkill, ch: %s, opp: %s, arg: %s",
		ch ? GET_NAME(ch) : "NULL",
		opponent ? GET_NAME(opponent) : "NULL",
		arg ? arg : "NULL");
	if (name_cmp(opponent, arg))
		return true;

	// Совпадений не нашел
	SendMsgToChar(ch, "Для исключения незапланированной агрессии введите имя жертвы полностью.\r\n");
	return false;
}
int check_pkill(CharData *ch, CharData *opponent, const std::string &arg) {
	char opp_name_part[200] = "\0", opp_name[200] = "\0", *opp_name_remain;

	if (!need_full_alias(ch, opponent))
		return true;

	// Имя не указано?
	if (!arg.length())
		return true;

	if (arg.front() == '@')
		return msdp::ResolveCombatId(ch, arg) == opponent;

	std::string::const_iterator i;
	for (i = arg.begin(); i != arg.end() && (*i == '.' || (*i >= '0' && *i <= '9')); i++);

	std::string tmp(i, arg.end());
	strcpy(opp_name, GET_NAME(opponent));
	for (opp_name_remain = opp_name; *opp_name_remain;) {
		opp_name_remain = one_argument(opp_name_remain, opp_name_part);
		if (!str_cmp(tmp, opp_name_part))
			return true;
	}

	// Совпадений не нашел
	SendMsgToChar("Для исключения незапланированной агрессии введите имя жертвы полностью.\r\n", ch);
	return false;
}

// Проверяет, есть ли члены любого клан в группе чара и находятся ли они
// в одной с ним комнате
bool has_clan_members_in_group(CharData *ch) {
	CharData *leader;
	leader = ch->has_master() ? ch->get_master() : ch;

	// проверяем, был ли в группе клановый чар
	if (CLAN(leader)) {
		return true;
	} else {
		for (auto *f : leader->followers) {
			if (AFF_FLAGGED(f, EAffect::kGroup) && f->in_room == ch->in_room
				&& CLAN(f)) {
				return true;
			}
		}
	}
	return false;
}

void pkPortal(CharData *ch) {
	AGRO(ch) = MAX(AGRO(ch), time(nullptr) + PENTAGRAM_TIME * 60);
	ch->player_specials->may_rent = MAX(NORENTABLE(ch), time(nullptr) + PENTAGRAM_TIME * 60);
}

BloodyInfoMap &bloody_map = GlobalObjects::bloody_map();

//Устанавливает экстрабит кровавому стафу
void set_bloody_flag(ObjData *list, const CharData *ch) {
	if (!list) {
		return;
	}
	set_bloody_flag(list->get_contains(), ch);
	set_bloody_flag(list->get_next_content(), ch);
	const int t = list->get_type();
	if (!list->has_flag(EObjFlag::kBloody)
		&& (t == EObjType::kLightSource
			|| t == EObjType::kWand
			|| t == EObjType::kStaff
			|| t == EObjType::kWeapon
			|| t == EObjType::kArmor
			|| (t == EObjType::kContainer
				&& GET_OBJ_VAL(list, 0))
			|| t == EObjType::kLightArmor
			|| t == EObjType::kMediumArmor
			|| t == EObjType::kHeavyArmor
			|| t == EObjType::kMagicIngredient
			|| t == EObjType::kWorm)) {
		list->set_extra_flag(EObjFlag::kBloody);
		bloody_map[list].owner_unique = ch->get_uid();
		bloody_map[list].kill_at = time(nullptr);
		bloody_map[list].object = list;
	}
}

void bloody::update() {
	const long t = time(nullptr);
	BloodyInfoMap::iterator it = bloody_map.begin();
	while (it != bloody_map.end()) {
		BloodyInfoMap::iterator cur = it++;
		if (t - cur->second.kill_at >= BLOODY_DURATION * 60) {
			cur->second.object->unset_extraflag(EObjFlag::kBloody);
			bloody_map.erase(cur);
		}
	}
}

void bloody::remove_obj(const ObjData *obj) {
	BloodyInfoMap::iterator it = bloody_map.find(obj);
	if (it != bloody_map.end()) {
		it->second.object->unset_extraflag(EObjFlag::kBloody);
		bloody_map.erase(it);
	}
}

bool bloody::handle_transfer(CharData *ch, CharData *victim, ObjData *obj, ObjData *container) {
	CharData *initial_ch = ch;
	CharData *initial_victim = victim;
	if (!obj || (ch && privilege::IsGod(ch))) return true;
	pk_translate_pair(&ch, &victim);
	bool result = false;
	BloodyInfoMap::iterator it = bloody_map.find(obj);
	if (!obj->has_flag(EObjFlag::kBloody)
		|| it == bloody_map.end()) {
		result = true;
	} else {
		//Если отдаем владельцу или берет владелец
		if (victim
			&& (victim->get_uid() == it->second.owner_unique
				|| (CLAN(victim)
					&& (CLAN(victim)->is_clan_member(it->second.owner_unique)
						|| CLAN(victim)->is_alli_member(it->second.owner_unique)))
				|| player_table[GetPtableByUnique(it->second.owner_unique)].mail == GET_EMAIL(victim))) {
			remove_obj(obj); //снимаем флаг
			result = true;
		} else if (!ch && victim && (!privilege::IsGod(victim))) //лут не владельцем
		{
			if (initial_victim->IsNpc()) //чармисам брать нельзя
			{
				return false;
			}
			AGRO(victim) = MAX(AGRO(victim), KILLER_UNRENTABLE * 60 + it->second.kill_at);
			victim->player_specials->may_rent = MAX(NORENTABLE(victim), KILLER_UNRENTABLE * 60 + it->second.kill_at);
			result = true;
		} else if (ch
			&& container
			&& (container->get_carried_by() == ch
				|| container->get_worn_by() == ch)) //чар пытается положить в контейнер в инвентаре или экипировке
		{
			result = true;
		} else //нельзя передавать кровавый шмот
		{
			if (ch) {
				act("Кровь, покрывающая $o3, намертво въелась вам в руки, не давая избавиться от н$S.",
					false,
					ch,
					obj,
					0,
					kToChar);
			}
			return false;
		}
	}
	//обработка контейнеров
	for (ObjData *nobj = obj->get_contains(); nobj != nullptr && result; nobj = nobj->get_next_content()) {
		result = handle_transfer(initial_ch, initial_victim, nobj);
	}
	return result;
}

void bloody::handle_corpse(ObjData *corpse, CharData *ch, CharData *killer) {
	pk_translate_pair(&ch, &killer);
	//Если игрок убил игрока, который не был в агро бд и убитый не душегуб,
	// то с него выпадает окровавленный стаф
	if (ch && killer
		&& ch != killer
		&& !ch->IsNpc()
		&& !killer->IsNpc()
		&& !ch->IsFlagged(EPlrFlag::kKiller)
		&& !AGRO(ch)
		&& !privilege::IsGod(killer)) {
		//Проверим, может у killer есть месть на ch
		auto it = ch->pk_map.find(killer->get_uid());
		bool has_revenge = it != ch->pk_map.end()
			&& (it->second.thief_exp > time(nullptr) || it->second.kill_num);
		if (!has_revenge && corpse) //не нашли мести
			set_bloody_flag(corpse->get_contains(), ch);
	}
}

bool bloody::is_bloody(const ObjData *obj) {
	if (obj->has_flag(EObjFlag::kBloody)) {
		return true;
	}
	bool result = false;
	for (ObjData *nobj = obj->get_contains(); nobj != nullptr && !result; nobj = nobj->get_next_content()) {
		result = is_bloody(nobj);
	}
	return result;
}

bool bloody::CatchBloodyCorpse(ObjData *l) {
	bool temp_bloody = false;
	ObjData *next_element;

	if (!l->get_contains()) {
		return false;
	}

	if (bloody::is_bloody(l->get_contains())) {
		return true;
	}

	if (!l->get_contains()->get_next_content()) {
		return false;
	}

	next_element = l->get_contains()->get_next_content();
	while (next_element) {
		if (next_element->get_contains()) {
			temp_bloody = bloody::CatchBloodyCorpse(next_element->get_contains());
			if (temp_bloody) {
				return true;
			}
		}

		if (bloody::is_bloody(next_element)) {
			return true;
		}

		next_element = next_element->get_contains();
	}

	return false;
}

void UpdatePkLogs(CharData *ch, CharData *victim) {
	ClanPkLog::check(ch, victim);
	const char *room_name = "kNowhere";
	if (victim->in_room != kNowhere && world[victim->in_room]->name) {
		room_name = world[victim->in_room]->name;
	}
	const std::string kill_log = fmt::format("{} killed by {} at {} [{}] ",
											 GET_NAME(victim), GET_NAME(ch), room_name,
											 GET_ROOM_VNUM(victim->in_room));
	mudlog(kill_log, CMP, kLvlImmortal, SYSLOG, true);

	if ((!ch->IsNpc()
		|| (ch->has_master()
			&& !ch->get_master()->IsNpc()))
		&& NORENTABLE(victim)
		&& !ROOM_FLAGGED(victim->in_room, ERoomFlag::kArena)) {
		mudlog(kill_log, BRF, kLvlImplementator, SYSLOG, false);
		if (ch->IsNpc()
			&& (AFF_FLAGGED(ch, EAffect::kCharmed) || mount::IsHorse(ch))
			&& ch->has_master()
			&& !ch->get_master()->IsNpc()) {
			mudlog(fmt::format("{} is following {}.", GET_NAME(ch), GET_PAD(ch->get_master(), 2)),
				   BRF, kLvlImplementator, SYSLOG, true);
		}
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
