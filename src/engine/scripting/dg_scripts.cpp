/**************************************************************************
*  File: dg_scripts.cpp                                   Part of Bylins  *
*  Usage: contains general functions for using scripts.                   *
*                                                                         *
*                                                                         *
*  $Author$                                                        *
*  $Date$                                           *
*  $Revision$                                                      *
**************************************************************************/

#include "engine/network/msdp/msdp_services.h"
#include "gameplay/quests/journal.h"
#include "dg_scripts.h"

#include <set>
#include <utility>
#include "engine/scripting/lua/lua_line_numbers.h"
#include "gameplay/affects/affect_messages.h"
#include "gameplay/core/experience.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/economics/currencies.h"
#include "engine/db/global_objects.h"
#include "utils/grammar/gender.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/follow.h"
#include "gameplay/mechanics/mount.h"
#include "engine/db/global_objects.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/utils_find_obj_id_by_vnum.h"
#include "engine/core/char_equip_flags.h"
#include "engine/core/char_handler.h"
#include "engine/core/obj_handler.h"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/illumination.h"
#include "gameplay/mechanics/inventory.h"
#include "utils/utils_parse.h"
#include "engine/entities/obj_values_layout.h"
#include "utils/native_text.h"
#include "dg_event.h"
#include "engine/ui/color.h"
#include "gameplay/clans/house.h"
#include "engine/ui/modify.h"
#include "gameplay/mechanics/dungeons.h"
#include "gameplay/mechanics/named_stuff.h"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/mechanics/noob.h"
#include "dg_db_scripts.h"
#include "dg_domination_helper.h"
#include "gameplay/mechanics/bonus.h"
#include "engine/olc/olc.h"
#include "administration/privilege.h"
#include "gameplay/fight/fight_hit.h"
#include "engine/core/utils_char_obj.inl"
#include "engine/core/target_resolver.h"
#include "gameplay/mechanics/stable_objs.h"
#include <algorithm>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include "gameplay/mechanics/weather.h"
#include "utils/utils_time.h"
#include "gameplay/statistics/money_drop.h"
#include "gameplay/core/game_limits.h"
#include "gameplay/mechanics/armor.h"
#include "gameplay/classes/recalc_mob_params_by_vnum.h"
#include "engine/observability/helpers.h"
#include "utils/tracing/trace_manager.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/mechanics/room_capacity.h"
#include "gameplay/core/remort.h"
#include "gameplay/mechanics/luck.h"

extern int CalcSaving(CharData *killer, CharData *victim, ESaving saving, bool need_log);
extern std::list<combat_list_element> combat_list;

constexpr long long kPulsesPerMudHour = kSecsPerMudHour*kPassesPerSec;

inline bool IS_CHARMED(CharData* ch) {return (mount::IsHorse(ch) || AFF_FLAGGED(ch, EAffect::kCharmed));}

// Вывод сообщений о неверных управляющих конструкциях DGScript
#define DG_CODE_ANALYZE

// external vars from triggers.cpp
extern const char *trig_types[], *otrig_types[], *wtrig_types[];
const char *attach_name[] = {"mob", "obj", "room", "unknown!!!"};

int last_trig_vnum = 0;
int curr_trig_vnum = 0;
int last_trig_line_num = 0;

// списки сущностей с триггерами смены времени
std::unordered_set<CharData *> timechange_mobs;
std::unordered_set<ObjData *> timechange_objs;
std::unordered_set<RoomData *> timechange_rooms;

void timechange_register_mob(CharData *ch) { timechange_mobs.insert(ch); }
void timechange_unregister_mob(CharData *ch) { timechange_mobs.erase(ch); }

void timechange_register_obj(ObjData *obj) { timechange_objs.insert(obj); }
void timechange_unregister_obj(ObjData *obj) { timechange_objs.erase(obj); }

void timechange_register_room(RoomData *room) { timechange_rooms.insert(room); }
void timechange_unregister_room(RoomData *room) { timechange_rooms.erase(room); }

// other external vars

extern void add_trig_to_owner(int vnum_owner, int vnum_trig, int vnum);
extern const char *item_types[];
extern const char *genders[];
extern const char *exit_bits[];
extern IndexData *mob_index;
extern bool CanTakeObj(CharData *ch, ObjData *obj);
extern void split_or_clan_tax(CharData *ch, long amount);

// external functions
void free_varlist(struct TriggerVar *vd);
int obj_room(ObjData *obj);
Trigger *read_trigger(int nr);
ObjData *get_object_in_equip(CharData *ch, char *name);
void ExtractTrigger(Trigger *trig);
int eval_lhs_op_rhs(const char *expr, char *result, size_t result_size, void *go, Script *sc, Trigger *trig, int type);
const char *skill_percent(Trigger *trig, CharData *ch, char *skill);
bool feat_owner(Trigger *trig, CharData *ch, char *feat);
const char *spell_count(Trigger *trig, CharData *ch, char *spell);
const char *spell_knowledge(Trigger *trig, CharData *ch, char *spell);
int find_eq_pos(CharData *ch, ObjData *obj, char *local_arg);
void ResetZone(int znum);

void DoRestore(CharData *ch, char *argument, int, int subcmd);
void do_mpurge(CharData *ch, char *argument, int cmd, int subcmd);
void do_mjunk(CharData *ch, char *argument, int cmd, int subcmd);
void DoArenaRestore(CharData *ch, char *argument, int, int);
// function protos from this file
void extract_value(Script *sc, Trigger *trig, char *cmd);
int script_driver(void *go, Trigger *trig, int type, int mode);
int trgvar_in_room(int vnum);
void do_worldecho(char *msg);

/*
Костыль, но всеж.
*/
bool CharacterLinkDrop = false;


void script_log(const char *msg, LogMode type) {
	std::string text = fmt::format("SCRIPT LOG {}", msg);
	// Внутри движка ссылка на сущность хранится как <метка UID><номер> (см. dg_scripts.h).
	// В лог сырые управляющие байты писать нельзя -- меняем метку на пробел, номер остаётся
	// читаемым. Все четыре метки меньше 0x80, внутри многобайтовых UTF-8 последовательностей
	// такие значения не встречаются, так что кириллица не задета.
	std::replace_if(text.begin(), text.end(),
					[](char c) {
						return c == UID_OBJ || c == UID_ROOM || c == UID_CHAR || c == UID_CHAR_ALL;
					},
					' ');

	log("%s", text.c_str());
	mudlog(text, type ? type : NRM, kLvlBuilder, ERRLOG, true);
}

/*
 *  Logs any errors caused by scripts to the system log.
 *  Will eventually allow on-line view of script errors.
 */
void trig_log(Trigger *trig, std::string msg, LogMode type) {
	script_log(fmt::format("(Trigger: {}, VNum: {}) : {} [строка: {}]",
						   GET_TRIG_NAME(trig), GET_TRIG_VNUM(trig), msg, last_trig_line_num).c_str(),
			   type);
}

// Начисление или списание валюты триггером -- в денежный лог, как у %actor.gold% (#4055). Пишется
// фактическое изменение кошелька: потолок валюты или отказ стража (слава) его урезают. Самому игроку
// не пишем: сказать ему -- дело автора триггера.
static void LogTriggerCurrency(CharData *ch, const currencies::CurrencyInfo &currency, long change, Trigger *trig) {
	if (change == 0 || ch->IsNpc()) {
		return;
	}
	const long amount = change > 0 ? change : -change;
	mudlog(fmt::format("<{}> {{{}}} {} триггером {} {}. [Trigger: {}, Vnum: {}]",
					   GET_PAD(ch, 0), GET_ROOM_VNUM(ch->in_room), change > 0 ? "получил" : "потерял",
					   amount, currency.GetNameWithAmount(amount, grammar::ECase::kAcc),
					   GET_TRIG_NAME(trig), GET_TRIG_VNUM(trig)),
		   NRM, kLvlGreatGod, MONEY_LOG, true);
}

// issue #4207: тихий близнец trig_log -- пишет только в файл сислога, без потока богам.
// Нужен для диагностики, которая выдаёт строку на каждое исполнение: в ERRLOG такое уходит
// богам на экран и забивает его.
void trig_log_quiet(Trigger *trig, const std::string &msg) {
	if (!trig) {
		return;
	}
	std::string text = fmt::format("SCRIPT LOG (Trigger: {}, VNum: {}) : {} [строка: {}]",
								   GET_TRIG_NAME(trig), GET_TRIG_VNUM(trig), msg, last_trig_line_num);
	// Метки UID -- управляющие байты, в лог их писать нельзя (см. script_log).
	std::replace_if(text.begin(), text.end(),
					[](char c) {
						return c == UID_OBJ || c == UID_ROOM || c == UID_CHAR || c == UID_CHAR_ALL;
					},
					' ');
	log("%s", text.c_str());
}

// issue #4163: цель в триггере положено указывать UID'ом (%actor%, %self%, %obj%), а не текстом
// (.%actor.iname%). Текст движок ищет заново и сравнивает по началу слова, поэтому имя игрока
// совпадает с алиасом моба, который с этого имени начинается, а в списке комнаты чужие и ведомые
// НПС стоят раньше игрока (#3984) -- команда уходит не туда. Переписать 2287 таких строк мира
// разом нельзя, поэтому места называет сам движок: по одной строке на место за загрузку. Писать
// на каждое исполнение нельзя -- те же строки выдают награды постоянно, и лог захлебнется.
void script_log_text_target(Trigger *trig, std::string_view command, std::string_view target) {
	if (!trig) {
		return;
	}
	static std::set<std::pair<int, int>> reported;
	if (!reported.emplace(GET_TRIG_VNUM(trig), last_trig_line_num).second) {
		return;
	}
	trig_log(trig, fmt::format("{}: цель задана текстом ({}) -- нужен UID, см. справку по триггерам",
							   command, target));
}

cmdlist_element::shared_ptr find_end(Trigger *trig, cmdlist_element::shared_ptr cl);
cmdlist_element::shared_ptr find_done(Trigger *trig, cmdlist_element::shared_ptr cl);
cmdlist_element::shared_ptr find_case(Trigger *trig, cmdlist_element::shared_ptr cl, void *go, Script *sc, int type, char *cond);
cmdlist_element::shared_ptr find_else_end(Trigger *trig, cmdlist_element::shared_ptr cl, void *go, Script *sc, int type);
cmdlist_element::shared_ptr find_continue_done(cmdlist_element::shared_ptr cl);

std::list<TriggerVar> worlds_vars;

// Для отслеживания работы команд "wat" и "mat"
int reloc_target = -1;
Trigger *cur_trig = nullptr;

GlobalTriggersStorage::~GlobalTriggersStorage() {
	// notify all observers that of each trigger that they are going to be removed
	for (const auto &i : m_observers) {
		for (const auto &observer : i.second) {
			observer->notify(i.first);
		}
	}
}

bool GlobalTriggersStorage::add(Trigger *trigger) {
	if (!trigger) {
		return false;
	}

	const bool inserted = m_triggers.insert(trigger).second;
	if (!inserted) {
		return false;
	}

	auto &triggers_with_rnum = m_rnum2triggers_set[trigger->get_rnum()];
	const bool rnum_inserted = triggers_with_rnum.insert(trigger).second;
	if (!rnum_inserted) {
		m_triggers.erase(trigger);
		if (triggers_with_rnum.empty()) {
			m_rnum2triggers_set.erase(trigger->get_rnum());
		}
		return false;
	}

	return true;
}

void GlobalTriggersStorage::remove(Trigger *trigger) {
	// notify all observers that this trigger is going to be removed.
	const auto observers_list_i = m_observers.find(trigger);
	if (observers_list_i != m_observers.end()) {
		for (const auto &observer : m_observers[trigger]) {
			observer->notify(trigger);
		}

		m_observers.erase(observers_list_i);
	}

	// then erase trigger
	m_triggers.erase(trigger);
	m_rnum2triggers_set[trigger->get_rnum()].erase(trigger);
	if (m_rnum2triggers_set[trigger->get_rnum()].size() == 0) {
		m_rnum2triggers_set.erase(trigger->get_rnum());
	}
}

void GlobalTriggersStorage::shift_rnums_from(const Rnum rnum) {
	// TODO: Get rid of this function when index will not has to be sorted by rnums
	//       Actually we need to get rid of rnums at all.
	std::list<Trigger *> to_rebind;
	for (const auto trigger : m_triggers) {
		// Граница включающая: прототип, стоявший РОВНО на rnum, тоже уезжает на rnum+1
		// (см. цикл пересборки trig_index в trigedit_save), а новый триггер занимает его
		// место. Живой экземпляр с таким же rnum надо сдвинуть вместе с прототипом, иначе
		// он начинает указывать на чужую строку индекса. Остальные поправки на том же
		// месте вызова (команды 'T' в зонах, триги в чужих trigedit'ах) давно считают
		// границу по >=.
		if (trigger->get_rnum() >= rnum) {
			to_rebind.push_back(trigger);
		}
	}

	for (const auto trigger : to_rebind) {
		remove(trigger);
		trigger->set_rnum(1 + trigger->get_rnum());
		add(trigger);
	}
}

void GlobalTriggersStorage::register_remove_observer(Trigger *trigger,
													 const TriggerEventObserver::shared_ptr &observer) {
	const auto i = m_triggers.find(trigger);
	if (i != m_triggers.end()) {
		m_observers[trigger].insert(observer);
	}
}

void GlobalTriggersStorage::unregister_remove_observer(Trigger *trigger,
													   const TriggerEventObserver::shared_ptr &observer) {
	const auto i = m_observers.find(trigger);
	if (i != m_observers.end()) {
		i->second.erase(observer);

		if (i->second.empty()) {
			m_observers.erase(i);
		}
	}
}

obj2triggers_t &obj2triggers = GlobalObjects::obj_triggers();
GlobalTriggersStorage &trigger_list = GlobalObjects::trigger_list();    // all attached triggers

int trgvar_in_room(int vnum) {
	const int rnum = GetRoomRnum(vnum);

	if (kNowhere == rnum) {
		script_log("people.vnum: world[rnum] does not exist");
		return (-1);
	}

	int count = 0;
	for (const auto &ch : world[rnum]->people) {
		if (!GET_INVIS_LEV(ch)) {
			++count;
		}
	}

	return count;
};

ObjData *get_obj_in_list(const char *name, ObjData *list) {
	ObjData *i;
	long id;

	if (*name == UID_OBJ) {
		id = atoi(name + 1);

		for (i = list; i; i = i->get_next_content()) {
			if (id == i->get_uid()) {
				return i;
			}
		}
	} else {
		for (i = list; i; i = i->get_next_content()) {
			if (isname(name, i->get_aliases())) {
				return i;
			}
		}
	}

	return nullptr;
}

ObjData *get_obj_in_list(const char *name, const ObjData::obj_list_t &list) {
	long id;

	if (*name == UID_OBJ) {
		id = atoi(name + 1);
		for (auto i : list) {
			if (id == i->get_uid()) {
				return i;
			}
		}
	} else {
		for (auto i : list) {
			if (isname(name, i->get_aliases())) {
				return i;
			}
		}
	}

	return nullptr;
}

ObjData *get_object_in_equip(CharData *ch, const char *name) {
	int j, n = 0, number;
	ObjData *obj;
	char tmpname[kMaxInputLength];
	char *tmp = tmpname;
	long id;

	if (*name == UID_OBJ) {
		id = atoi(name + 1);

		for (j = 0; j < EEquipPos::kNumEquipPos; j++)
			if ((obj = GET_EQ(ch, j)))
				if (id == obj->get_uid())
					return (obj);
	} else {
		snprintf(tmp, sizeof(tmpname), "%s", name);
		if (!(number = get_number(&tmp)))
			return nullptr;

		for (j = 0; (j < EEquipPos::kNumEquipPos) && (n <= number); j++) {
			obj = GET_EQ(ch, j);
			if (!obj) {
				continue;
			}

			if (isname(tmp, obj->get_aliases())) {
				++n;
				if (n == number) {
					return (obj);
				}
			}
		}
	}

	return nullptr;
}

int count_char_vnum(MobVnum mvn) {
	Characters::list_t mobs;

	character_list.get_mobs_by_vnum(mvn, mobs);
	return static_cast<int>(mobs.size());
}

int CountGameObjs(ObjRnum rnum) {
	std::list<ObjData *> objs;

	world_objects.GetObjListByRnum(rnum, objs);
	return static_cast<int>(objs.size());
}

// return room with UID n
RoomData *find_room(long n) {
	n = GetRoomRnum(n - kRoomToBase);

	if ((n >= kFirstRoom) && (n <= top_of_world))
		return world[n];

	return nullptr;
}

/************************************************************
 * search by VNUM routines
 ************************************************************/

/**
 * Возвращает id моба указанного внума.
 * \param num - если есть и больше 0 - возвращает id не первого моба, а указанного порядкового номера.
 */
int find_id_by_char_vnum(int vnum, int num = 0) {
	int count = 0;
	Characters::list_t mobs;
	character_list.get_mobs_by_vnum(vnum, mobs);

	if (!mobs.empty()) {
		for (auto it : mobs) {
			if (count++ == num) {
				return it->get_uid();
			}
		}
	}
	return -1;
}

/**
 * Возвращает id объекта указанного внума.
 * \param num - если есть и больше 0 - возвращает id не первого моба, а указанного порядкового номера.
 */
int find_id_by_obj_vnum(int vnum, int num = 0) {
	int count = 0;
	std::list<ObjData *> objs;
	world_objects.GetObjListByVnum(vnum, objs);

	if (!objs.empty()) {
		for (auto it : objs) {
			if (count++ == num) {
				return it->get_uid();
			}
		}
	}
	return -1;
}

// return room with VNUM n
// Внимание! Для комнаты UID = ROOM_ID_BASE+VNUM, т.к.
// RNUM может быть независимо изменен с помощью OLC
int find_vnumum(long n) {
	//  return (GetRoomRnum (n) != kNowhere) ? ROOM_ID_BASE + n : -1;
	return (GetRoomRnum(n) != kNowhere) ? n : -1;
}

int find_room_uid(long n) {
	return (GetRoomRnum(n) != kNowhere) ? kRoomToBase + n : 0;
}

/************************************************************
 * generic searches based only on name
 ************************************************************/

// Чисто-цифровая строка (без UID-префикса) -- это vnum, а не имя/UID.
// Используется в process_attach/detach/run для предупреждения билдеров
// о паттернах вида "detach <trig> %vnum%" -- они проваливаются в O(N)
// сканы по character_list / object_list, прежде чем дойти до get_room.
// См. issue #3232 (488мс на одну зону вместо 4мс).
bool is_plain_vnum_string(const char *name) {
	if (!name || !*name) {
		return false;
	}
	for (const char *p = name; *p; ++p) {
		if (*p < '0' || *p > '9') {
			return false;
		}
	}
	return true;
}

// search the entire world for a char, and return a pointer
CharData *get_char(const char *name) {
	CharData *i;

	// Отсекаем поиск левых UID-ов.
	if ((*name == UID_OBJ) || (*name == UID_ROOM))
		return nullptr;

	if (*name == UID_CHAR || *name == UID_CHAR_ALL) {
			i = find_char(atoi(name + 1));
		if (i && (i->IsNpc() || !GET_INVIS_LEV(i))) {
			return i;
		}
	} else {
		for (const auto &character : character_list) {
			const auto i = character.get();
			if (isname(name, i->GetCharAliases())
				&& (i->IsNpc()
					|| !GET_INVIS_LEV(i))) {
				return i;
			}
		}
	}

	return nullptr;
}

// returns the object in the world with name name, or NULL if not found
ObjData *get_obj(const char *name, int/* vnum*/) {
	long id;

	if ((*name == UID_CHAR) || (*name == UID_ROOM) || (*name == UID_CHAR_ALL))
		return nullptr;

	if (*name == UID_OBJ) {
		id = atoi(name + 1);
		const auto result = world_objects.find_by_uid(id);
		return result.get();
	} else {
		const auto result = world_objects.find_by_name(name);
		return result.get();
	}
	return nullptr;
}

// finds room by with name.  returns NULL if not found
RoomData *get_room(const char *name) {
	int nr;

	if ((*name == UID_CHAR) || (*name == UID_OBJ) || (*name == UID_CHAR_ALL))
		return nullptr;

	if (*name == UID_ROOM)
		return find_room(atoi(name + 1));
	else if ((nr = GetRoomRnum(atoi(name))) == kNowhere)
		return nullptr;
	else
		return world[nr];
}

/*
 * returns a pointer to the first character in world by name name,
 * or NULL if none found.  Starts searching with the person owing the object
 */
CharData *get_char_by_obj(ObjData *obj, const char *name) {
	CharData *ch;

	if ((*name == UID_ROOM) || (*name == UID_OBJ))
		return nullptr;

	if (*name == UID_CHAR || *name == UID_CHAR_ALL) {
		ch = find_char(atoi(name + 1));

		if (ch && (ch->IsNpc() || !GET_INVIS_LEV(ch)))
			return ch;
	} else {
		if (obj->get_carried_by()
			&& isname(name, obj->get_carried_by()->GetCharAliases())
			&& (obj->get_carried_by()->IsNpc()
				|| !GET_INVIS_LEV(obj->get_carried_by()))) {
			return obj->get_carried_by();
		}

		if (obj->get_worn_by()
			&& isname(name, obj->get_worn_by()->GetCharAliases())
			&& (obj->get_worn_by()->IsNpc()
				|| !GET_INVIS_LEV(obj->get_worn_by()))) {
			return obj->get_worn_by();
		}

		for (const auto &ch : character_list) {
			if (isname(name, ch->GetCharAliases())
				&& (ch->IsNpc()
					|| !GET_INVIS_LEV(ch))) {
				return ch.get();
			}
		}
	}

	return nullptr;
}

/*
 * returns a pointer to the first character in world by name name,
 * or NULL if none found.  Starts searching in room room first
 */
CharData *get_char_by_room(RoomData *room, const char *name) {
	CharData *ch;

	if (*name == UID_ROOM
		|| *name == UID_OBJ) {
		return nullptr;
	}

	if (*name == UID_CHAR || *name == UID_CHAR_ALL) {
		ch = find_char(atoi(name + 1));

		if (ch
			&& (ch->IsNpc()
				|| !GET_INVIS_LEV(ch))) {
			return ch;
		}
	} else {
		for (const auto &ch : room->people) {
			if (isname(name, ch->GetCharAliases())
				&& (ch->IsNpc()
					|| !GET_INVIS_LEV(ch))) {
				return ch;
			}
		}

		for (const auto &ch : character_list) {
			if (isname(name, ch->GetCharAliases())
				&& (ch->IsNpc()
					|| !GET_INVIS_LEV(ch))) {
				return ch.get();
			}
		}
	}

	return nullptr;
}

/*
 * returns the object in the world with name name, or NULL if not found
 * search based on obj
 */
ObjData *get_obj_by_obj(ObjData *obj, const char *name) {
	ObjData *i = nullptr;
	int rm;
	long id;

	if ((*name == UID_ROOM) || (*name == UID_CHAR) || *name == UID_CHAR_ALL)
		return nullptr;

	if (!str_cmp(name, "self") || !str_cmp(name, "me"))
		return obj;

	if (obj->get_contains() && (i = get_obj_in_list(name, obj->get_contains())))
		return i;

	if (obj->get_in_obj()) {
		if (*name == UID_OBJ) {
			id = atoi(name + 1);

			if (id == obj->get_in_obj()->get_uid()) {
				return obj->get_in_obj();
			}
		} else if (isname(name, obj->get_in_obj()->get_aliases())) {
			return obj->get_in_obj();
		}
	} else if (obj->get_worn_by() && (i = get_object_in_equip(obj->get_worn_by(), name))) {
		return i;
	} else if (obj->get_carried_by() && (i = get_obj_in_list(name, obj->get_carried_by()->carrying))) {
		return i;
	} else if (((rm = obj_room(obj)) != kNowhere) && (i = get_obj_in_list(name, world[rm]->contents))) {
		return i;
	}

	if (*name == UID_OBJ) {
		id = atoi(name + 1);

		i = world_objects.find_by_uid(id).get();
	} else {
		i = world_objects.find_by_name(name).get();
	}

	return i;
}

// returns obj with name
ObjData *get_obj_by_room(RoomData *room, const char *name) {
	long id;

	if ((*name == UID_ROOM) || (*name == UID_CHAR) || *name == UID_CHAR_ALL)
		return nullptr;

	if (*name == UID_OBJ) {
		id = atoi(name + 1);

		for (auto obj : room->contents) {
			if (id == obj->get_uid()) {
				return obj;
			}
		}

		return world_objects.find_by_uid(id).get();
	} else {
		for (auto obj : room->contents) {
			if (isname(name, obj->get_aliases())) {
				return obj;
			}
		}

		return world_objects.find_by_name(name).get();
	}

	return nullptr;
}

// returns obj with name
ObjData *get_obj_by_char(CharData *ch, char *name) {
	ObjData *obj;
	long id;

	if ((*name == UID_ROOM) || (*name == UID_CHAR) || *name == UID_CHAR_ALL)
		return nullptr;

	if (*name == UID_OBJ) {
		id = atoi(name + 1);
		if (ch) {
			for (obj = ch->carrying; obj; obj = obj->get_next_content()) {
				if (id == obj->get_uid()) {
					return obj;
				}
			}
		}

		return world_objects.find_by_uid(id).get();
	} else {
		if (ch) {
			for (obj = ch->carrying; obj; obj = obj->get_next_content()) {
				if (isname(name, obj->get_aliases())) {
					return obj;
				}
			}
		}

		return world_objects.find_by_name(name).get();
	}

	return nullptr;
}

static const char *trigger_type_name(int mode) {
	switch (mode) {
		case MOB_TRIGGER: return "MOB";
		case OBJ_TRIGGER: return "OBJ";
		case WLD_TRIGGER: return "WLD";
		default: return "UNKNOWN";
	}
}

// checks every PLUSE_SCRIPT for random triggers
void script_trigger_check(int mode) {
	auto trigger_span = tracing::TraceManager::Instance().StartSpan("Script Trigger Check");
	observability::ScopedMetric trigger_metric("script.trigger.duration");

	trigger_span->SetAttribute("trigger_type", trigger_type_name(mode));
	trigger_span->SetAttribute("mode", static_cast<int64_t>(mode));
	

	switch (mode) {
		case MOB_TRIGGER:
			character_list.foreach_random_trigger_mob(random_mtrigger);
		break;
		case OBJ_TRIGGER:
			world_objects.foreach_named_obj([](ObjData *obj) {
				if (!obj->get_in_obj() && obj->get_worn_by() && number(1, 100) <= 5) {
					NamedStuff::wear_msg(obj->get_worn_by(), obj);
				}
			});
			world_objects.foreach_random_trigger_obj([](ObjData *obj) {
				if (!obj->get_in_obj()) {
					random_otrigger(obj);
				}
			});
		break;
		case WLD_TRIGGER:
			for (std::size_t nr = kFirstRoom; nr <= static_cast<std::size_t>(top_of_world); nr++) {
				if (SCRIPT(world[nr])->has_triggers()) {
					auto room = world[nr];
					auto sc = SCRIPT(room).get();
					if (IS_SET(SCRIPT_TYPES(sc), WTRIG_RANDOM) || IS_SET(SCRIPT_TYPES(sc), WTRIG_RANDOM_GLOBAL)) {
						random_wtrigger(room, sc->script_trig_list);
					}
				}
			}
		break;
		default:
		break;
	}
}

// проверка каждый час на триги изменении времени
// итерация по спискам зарегистрированных сущностей вместо перебора всего мира
void script_timechange_trigger_check(const int time, const int time_day) {
	utils::CExecutionTimer timercheck;

	// A callback can detach, attach or extract any owner, invalidating set iterators.
	for (auto *ch : std::vector(timechange_mobs.begin(), timechange_mobs.end())) {
		if (!timechange_mobs.contains(ch)) continue;
		if (!ch->IsNpc() || (ch->IsNpc() && ch->in_room != kNowhere
			&& !IsZoneEmpty(world[ch->in_room]->zone_rn))) {
			timechange_mtrigger(ch, time, time_day);
		}
	}

	for (auto *obj : std::vector(timechange_objs.begin(), timechange_objs.end())) {
		if (!timechange_objs.contains(obj)) continue;
		timechange_otrigger(obj, time, time_day);
	}

	for (auto *room : std::vector(timechange_rooms.begin(), timechange_rooms.end())) {
		if (!timechange_rooms.contains(room)) continue;
		if (!IsZoneEmpty(room->zone_rn)) {
			timechange_wtrigger(room, time, time_day);
		}
	}

	log("script_timechange_check() mobs=%zu objs=%zu rooms=%zu time: %f ms.",
		timechange_mobs.size(), timechange_objs.size(), timechange_rooms.size(),
		timercheck.delta().count());
}

EVENT(trig_wait_event) {
	struct wait_event_data *wait_event_obj = (struct wait_event_data *) info;
	Trigger *trig;
	void *go;
	int type;

	trig = wait_event_obj->trigger;
	go = wait_event_obj->go;
	type = wait_event_obj->type;
	GET_TRIG_WAIT(trig).time_remaining = 0;
	// issue #3523: здесь стоял лог "триггер продолжил работу после лага моба" -- он показывал, что
	// снятый стан действительно возобновляет триггер. Разбор закончен, а в игре это шло богам в
	// поток и забивало его: возобновление -- рядовое событие, по нескольку раз в минуту. Вместе с
	// логом убраны и проверки, которые считались только ради него.
	script_driver(go, trig, type, wait_event_obj->from_current ? TRIG_FROM_LINE : TRIG_CONTINUE);
	free(wait_event_obj);
}

void do_stat_trigger(CharData *ch, Trigger *trig, bool need_num) {
	if (!trig) {
		log("SYSERR: NULL trigger passed to do_stat_trigger.");
		return;
	}

	// Имя, аргументы и тело печатаем через RawText: иначе proc_color покажет подчеркивания
	// пробелами, и скопированный из игры скрипт вернется в редактор уже сломанным.
	SendMsgToChar(fmt::format("Name: '&y{}&n',  VNum: [&g{:7}&n], RNum: [{:7}]\r\n",
							  RawText(trig->get_name()), trig_index[(trig)->get_rnum()]->vnum, trig->get_rnum()),
				  ch);

	std::string types;
	if (trig->get_attach_type() == MOB_TRIGGER) {
		SendMsgToChar("Trigger Intended Assignment: Mobiles\r\n", ch);
		types = sprintbit(GET_TRIG_TYPE(trig), trig_types);
	} else if (trig->get_attach_type() == OBJ_TRIGGER) {
		SendMsgToChar("Trigger Intended Assignment: Objects\r\n", ch);
		types = sprintbit(GET_TRIG_TYPE(trig), otrig_types);
	} else if (trig->get_attach_type() == WLD_TRIGGER) {
		SendMsgToChar("Trigger Intended Assignment: Rooms\r\n", ch);
		types = sprintbit(GET_TRIG_TYPE(trig), wtrig_types);
	} else {
		SendMsgToChar(ch, "Trigger Intended Assignment: undefined (attach_type=%d)\r\n",
					  static_cast<int>(trig->get_attach_type()));
	}

	const std::string arglist = !trig->arglist.empty() ? RawText(trig->arglist) : "None";
	std::string out;
	if (trig->get_attach_type() == MOB_TRIGGER) {
		out = fmt::format("Trigger Type: {}, Numeric Arg: {}, Execute mob command: {}, Arg list: {}\r\n",
						  types, GET_TRIG_NARG(trig), trig->add_flag ? "ДА" : "НЕТ", arglist);
	} else {
		out = fmt::format("Trigger Type: {}, Numeric Arg: {}, Arg list: {}\r\n",
						  types, GET_TRIG_NARG(trig), arglist);
	}

	if (trig->get_script_language() == TriggerScriptLanguage::Lua) {
		out += "Lua script:\r\n";
		const auto &lua_source = trig->get_lua_script_source();
		if (!lua_source.empty()) {
			out += RawText(need_num
						   ? lua_scripting::FormatNumberedSource(lua_source, 1, std::numeric_limits<int>::max())
						   : lua_source);
			out += "\r\n";
		}
		page_string(ch->desc, out);
		return;
	}

	out += "Commands:\r\n";
	auto cmd_list = trig->cmdlist ? *trig->cmdlist : nullptr;
	while (cmd_list) {
		if (!cmd_list->cmd.empty()) {
			if (need_num) {
				out += fmt::format("{:4}:  ", cmd_list->line_num);
			}
			out += RawText(cmd_list->cmd);
			out += "\r\n";
		}
		cmd_list = cmd_list->next;
	}

	page_string(ch->desc, out);
}

// find the name of what the uid points to
std::string find_uid_name(const char *uid) {
	if (CharData *ch = get_char(uid)) {
		return ch->GetCharAliases();
	}
	if (ObjData *obj = get_obj(uid)) {
		return obj->get_aliases();
	}
	return fmt::format("uid = {}, (not found)", uid + 1);
}

const auto FOREACH_LIST_GUID = "{18B3D8D1-240E-4D60-AEAB-6748580CA460}";
const auto FOREACH_LIST_POS_GUID = "{4CC4E031-7376-4EED-AD4F-2FD0DC8D4E2D}";

// некоторые dg-функции (например foreach) создают внутренние переменные для работы
// выводим их в удобочитаемой форме, чтоб никого не смущали непонятные переменные в выводе
static std::string print_variable_name(const std::string &name) {
	static std::map<std::string, std::string> text_mapping_list = {
		{FOREACH_LIST_GUID, "[list] "},
		{FOREACH_LIST_POS_GUID, "[position] "}
	};

	// включение/отключение вывода внутреннего состояния foreach
	const bool display_state_vars = true;

	std::string result = name;

	for (const auto &text_mapping : text_mapping_list) {
		const std::string &guid_name = text_mapping.first;
		const std::string &print_text = text_mapping.second;

		const auto guid_start_offcet = static_cast<int>(name.length()) - static_cast<int>(guid_name.length());
		if (guid_start_offcet > 0 && guid_name == name.substr(guid_start_offcet)) {
			if (display_state_vars) {
				result = print_text;
				result.append(name.substr(0, guid_start_offcet));
			} else {
				result = std::string();
			}
			break;
		}
	}

	return result;
}

// general function to display stats on script sc
void script_stat(CharData *ch, Script *sc) {
	SendMsgToChar(fmt::format("Global Variables: {}\r\n", sc->global_vars.empty() ? "" : "None"), ch);
	for (auto tv : sc->global_vars) {
		const std::string var_name = tv.context ? fmt::format("{}:{}", tv.name, tv.context) : tv.name;
		const bool is_uid = tv.value[0] == UID_CHAR || tv.value[0] == UID_ROOM
			|| tv.value[0] == UID_OBJ || tv.value[0] == UID_CHAR_ALL;
		// Ширину колонки имени считает fmt: printf меряет её в байтах, и русское имя
		// переменной ломало столбец (issue #3797).
		SendMsgToChar(fmt::format("    {:>15}:  {}\r\n",
								  var_name, is_uid ? find_uid_name(tv.value.c_str()) : tv.value), ch);
	}

	for (auto t : sc->script_trig_list) {
		SendMsgToChar(fmt::format("\r\n  Trigger: &y{}&n, VNum: [&g{:7}&n], RNum: [{:7}], Context: [{}]\r\n",
								  GET_TRIG_NAME(t), GET_TRIG_VNUM(t), GET_TRIG_RNUM(t), t->context), ch);

		std::string types;
		if (t->get_attach_type() == MOB_TRIGGER) {
			SendMsgToChar("  Trigger Intended Assignment: Mobiles\r\n", ch);
			types = sprintbit(GET_TRIG_TYPE(t), trig_types);
		} else if (t->get_attach_type() == OBJ_TRIGGER) {
			SendMsgToChar("  Trigger Intended Assignment: Objects\r\n", ch);
			types = sprintbit(GET_TRIG_TYPE(t), otrig_types);
		} else if (t->get_attach_type() == WLD_TRIGGER) {
			SendMsgToChar("  Trigger Intended Assignment: Rooms\r\n", ch);
			types = sprintbit(GET_TRIG_TYPE(t), wtrig_types);
		} else {
			SendMsgToChar(ch, "Trigger Intended Assignment: undefined (attach_type=%d)\r\n",
						  static_cast<int>(t->get_attach_type()));
		}

		const std::string arglist = !t->arglist.empty() ? t->arglist : "None";
		if (t->get_attach_type() == MOB_TRIGGER) {
			SendMsgToChar(fmt::format("  Trigger Type: {}, Numeric Arg:{} , Execute mob command: {} , Arg list:{}",
									  types, GET_TRIG_NARG(t), t->add_flag ? "ДА" : "НЕТ", arglist), ch);
		} else {
			SendMsgToChar(fmt::format("  Trigger Type: {}, Numeric Arg:{} , Arg list:{}",
									  types, GET_TRIG_NARG(t), arglist), ch);
		}

		if (GET_TRIG_WAIT(t).time_remaining > 0) {
			if (t->wait_line != nullptr) {
				SendMsgToChar(fmt::format("    Wait: {}, Current line: {} (num line: {})\r\n",
										  GET_TRIG_WAIT(t).time_remaining, t->wait_line->cmd,
										  t->wait_line->line_num), ch);
			} else {
				SendMsgToChar(fmt::format("    Wait: {}\r\n", GET_TRIG_WAIT(t).time_remaining), ch);
			}

			SendMsgToChar(fmt::format("  Variables: {}\r\n", t->var_list.empty() ? "" : "None"), ch);

			for (auto tv : t->var_list) {
				const std::string var_name = print_variable_name(tv.name.c_str());
				if (var_name.empty()) {
					continue;
				}
				const bool is_uid = tv.value[0] == UID_CHAR || tv.value[0] == UID_ROOM
					|| tv.value[0] == UID_OBJ || tv.value[0] == UID_CHAR_ALL;
				SendMsgToChar(fmt::format("    {:>15}:  {}\r\n",
										  var_name, is_uid ? find_uid_name(tv.value.c_str()) : tv.value), ch);
			}
		}
	}
}

void do_sstat_room(CharData *ch) {
	RoomData *rm = world[ch->in_room];

	do_sstat_room(rm, ch);

}

void do_sstat_room(RoomData *rm, CharData *ch) {
	SendMsgToChar("Script information:\r\n", ch);
	if (!SCRIPT(rm)->has_triggers()) {
		SendMsgToChar("  None.\r\n", ch);
		return;
	}

	script_stat(ch, SCRIPT(rm).get());
}

void do_sstat_object(CharData *ch, ObjData *j) {
	SendMsgToChar("Script information:\r\n", ch);
	if (!j->get_script()->has_triggers()) {
		SendMsgToChar("  None.\r\n", ch);
		return;
	}

	script_stat(ch, j->get_script().get());
}

void do_sstat_character(CharData *ch, CharData *k) {
	SendMsgToChar("Script information:\r\n", ch);
	if (!SCRIPT(k)->has_triggers()) {
		SendMsgToChar("  None.\r\n", ch);
		return;
	}

	script_stat(ch, SCRIPT(k).get());
}

void print_worlds_vars(CharData *ch, std::optional<long> context) {
	SendMsgToChar("Worlds vars list:\r\n", ch);
	worlds_vars.sort([](const TriggerVar &it1, const TriggerVar &it2) {
		return it1.context < it2.context;
	});
	for (auto &current : worlds_vars) {
		if (context && context.value() != current.context) {
			continue;
		}
		std::stringstream str_out;
		str_out << "Context: " << current.context;
		str_out << ", Name: " << (!current.name.empty() ? current.name : "[not set]");
		str_out << ", Value: " << (!current.value.empty() ? current.value : "[not set]");
		str_out << "\r\n";
		SendMsgToChar(str_out.str(), ch);
	}
}

/*
 * adds the trigger t to script sc in in location loc.  loc = -1 means
 * add to the end, loc = 0 means add before all other triggers.
 *
 * Return true if trigger successfully added
 * Return false if trigger with same rnum already exists and can not be added
 */
bool add_trigger(Script *sc, Trigger *t, int loc) {
	if (!t || !sc) {
		return false;
	}

	const bool added = sc->script_trig_list.add(t, 0 == loc);
	if (added) {
		SCRIPT_TYPES(sc) |= GET_TRIG_TYPE(t);
		trigger_list.add(t);
	}

	return added;
}

void do_attach(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	CharData *victim;
	ObjData *object;
	Trigger *trig;
	int loc, room, tn, rn;

	std::string rest(argument ? argument : "");
	const std::string type_name = utils::ExtractFirstArgumentLower(rest, rest);
	const std::string trig_name = utils::ExtractFirstArgumentLower(rest, rest);
	const std::string targ_name = utils::ExtractFirstArgumentLower(rest, rest);
	const std::string loc_name = utils::ExtractFirstArgumentLower(rest, rest);

	if (type_name.empty() || targ_name.empty() || trig_name.empty()) {
		SendMsgToChar("Usage: attach { mtr | otr | wtr } { trigger } { name } [ location ]\r\n", ch);
		return;
	}

	tn = atoi(trig_name.c_str());
	loc = !loc_name.empty() ? atoi(loc_name.c_str()) : -1;

	const bool is_mtr = utils::IsAbbr(type_name.c_str(), "mtr");
	const bool is_otr = utils::IsAbbr(type_name.c_str(), "otr");
	const bool is_wtr = utils::IsAbbr(type_name.c_str(), "wtr");

	rn = GetTriggerRnum(tn);
	if (rn >= 0
		&& ((is_mtr && trig_index[rn]->proto->get_attach_type() != MOB_TRIGGER)
			|| (is_otr && trig_index[rn]->proto->get_attach_type() != OBJ_TRIGGER)
			|| (is_wtr && trig_index[rn]->proto->get_attach_type() != WLD_TRIGGER))) {
		tn = (is_mtr ? 0 : is_otr ? 1 : is_wtr ? 2 : 3);
		SendMsgToChar(fmt::format("Trigger {} ({}) has wrong attach_type {} expected {}.\r\n",
								  tn,
								  GET_TRIG_NAME(trig_index[rn]->proto),
								  attach_name[(int) trig_index[rn]->proto->get_attach_type()],
								  attach_name[tn]),
					  ch);
		return;
	}
	if (is_mtr) {
		victim = target_resolver::FindCharInWorld(ch, targ_name);
		if (victim) {
			if (victim->IsNpc())    // have a valid mob, now get trigger
			{
				rn = GetTriggerRnum(tn);
				if ((rn >= 0) && (trig = read_trigger(rn))) {
					SendMsgToChar(fmt::format("Trigger {} ({}) attached to {}.\r\n",
											  tn, GET_TRIG_NAME(trig), GET_SHORT(victim)), ch);
					if (add_trigger(SCRIPT(victim).get(), trig, loc)) {
						add_trig_to_owner(-1, tn, GET_MOB_VNUM(victim));
						timechange_register_mob(victim);
						character_list.update_random_trigger_mob(victim);
					} else {
						ExtractTrigger(trig);
					}
				} else {
					SendMsgToChar("That trigger does not exist.\r\n", ch);
				}
			} else
				SendMsgToChar("Players can't have scripts.\r\n", ch);
		} else {
			SendMsgToChar("That mob does not exist.\r\n", ch);
		}
	} else if (is_otr) {
		if ((object = target_resolver::FindObjAround(ch, targ_name)))    // have a valid obj, now get trigger
		{
			rn = GetTriggerRnum(tn);
			if ((rn >= 0) && (trig = read_trigger(rn))) {
				SendMsgToChar(fmt::format("Trigger {} ({}) attached to {}.\r\n",
										  tn, GET_TRIG_NAME(trig),
										  !object->get_short_description().empty()
										  ? object->get_short_description() : object->get_aliases()), ch);
				if (add_trigger(object->get_script().get(), trig, loc)) {
					add_trig_to_owner(-1, tn, GET_OBJ_VNUM(object));
						timechange_register_obj(object);
					world_objects.update_obj_indices(object);
				} else {
					ExtractTrigger(trig);
				}
			} else
				SendMsgToChar("That trigger does not exist.\r\n", ch);
		} else
			SendMsgToChar("That object does not exist.\r\n", ch);
	} else if (is_wtr) {
		if (a_isdigit(targ_name[0]) && targ_name.find('.') == std::string::npos) {
			if ((room = FindRoomRnum(ch, targ_name.c_str(), 0)) != kNowhere)    // have a valid room, now get trigger
			{
				rn = GetTriggerRnum(tn);
				if ((rn >= 0) && (trig = read_trigger(rn))) {
					SendMsgToChar(fmt::format("Trigger {} ({}) attached to room {}.\r\n",
											  tn, GET_TRIG_NAME(trig), world[room]->vnum), ch);
					if (add_trigger(world[room]->script.get(), trig, loc)) {
						add_trig_to_owner(-1, tn, world[room]->vnum);
						timechange_register_room(world[room]);
					} else {
						ExtractTrigger(trig);
					}
				} else {
					SendMsgToChar("That trigger does not exist.\r\n", ch);
				}
			}
		} else {
			SendMsgToChar("You need to supply a room number.\r\n", ch);
		}
	} else {
		SendMsgToChar("Please specify 'mtr', otr', or 'wtr'.\r\n", ch);
	}
}

void do_detach(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	CharData *victim = nullptr;
	ObjData *object = nullptr;
	RoomData *room;
	char arg1[kMaxInputLength], arg2[kMaxInputLength], arg3[kMaxInputLength];
	char *trigger = 0;
	int tmp;

	argument = two_arguments(argument, arg1, arg2);
	one_argument(argument, arg3);

	if (!*arg1 || !*arg2) {
		SendMsgToChar("Usage: detach [ mob | object | room ] { target } { trigger |" " 'all' }\r\n", ch);
		return;
	}

	if (!str_cmp(arg1, "room")) {
		room = world[ch->in_room];
		if (!SCRIPT(room)->has_triggers()) {
			SendMsgToChar("This room does not have any triggers.\r\n", ch);
		} else if (!str_cmp(arg2, "all") || !str_cmp(arg2, "все")) {
			room->cleanup_script();

			SendMsgToChar("All triggers removed from room.\r\n", ch);
			timechange_unregister_room(room);
		} else if (SCRIPT(room)->remove_trigger(atoi(arg2))) {
				owner_trig[atoi(arg2)][-1].erase(world[ch->in_room]->vnum);
			SendMsgToChar("Trigger removed.\r\n", ch);
				timechange_unregister_room(room);
		} else {
			SendMsgToChar("That trigger was not found.\r\n", ch);
		}
	} else {
		if (utils::IsAbbr(arg1, "mob")) {
			victim = target_resolver::FindCharInWorld(ch, arg2);
			if (!victim)
				SendMsgToChar("No such mobile around.\r\n", ch);
			else if (!*arg3)
				SendMsgToChar("You must specify a trigger to remove.\r\n", ch);
			else
				trigger = arg3;
		} else if (utils::IsAbbr(arg1, "object")) {
			if (!(object = target_resolver::FindObjAround(ch, arg2)))
				SendMsgToChar("No such object around.\r\n", ch);
			else if (!*arg3)
				SendMsgToChar("You must specify a trigger to remove.\r\n", ch);
			else
				trigger = arg3;
		} else {
			if ((object = get_object_in_equip_vis(ch, arg1, ch->equipment, &tmp)));
			else if ((object = get_obj_in_list_vis(ch, arg1, ch->carrying)));
			else if ((victim = target_resolver::FindCharInRoomOrSelf(ch, arg1)));
			else if ((object = get_obj_in_list_vis(ch, arg1, world[ch->in_room]->contents)));
			else if ((victim = target_resolver::FindCharInWorld(ch, arg1)));
			else if ((object = target_resolver::FindObjAround(ch, arg1)));
			else
				SendMsgToChar("Nothing around by that name.\r\n", ch);
			trigger = arg2;
		}

		if (victim) {
			if (!victim->IsNpc()) {
				SendMsgToChar("Players don't have triggers.\r\n", ch);
			} else if (!SCRIPT(victim)->has_triggers()) {
				SendMsgToChar("That mob doesn't have any triggers.\r\n", ch);
			} else if (!str_cmp(arg2, "all") || !str_cmp(arg2, "все")) {
				victim->cleanup_script();
				timechange_unregister_mob(victim);
				SendMsgToChar(fmt::format("All triggers removed from {}.\r\n", GET_SHORT(victim)), ch);
			} else if (trigger
				&& SCRIPT(victim)->remove_trigger(atoi(trigger))) {
				owner_trig[atoi(trigger)][-1].erase(GET_MOB_VNUM(victim));
				SendMsgToChar("Trigger removed.\r\n", ch);
				timechange_unregister_mob(victim);
			} else {
				SendMsgToChar("That trigger was not found.\r\n", ch);
			}
		} else if (object) {
			if (!object->get_script()->has_triggers()) {
				SendMsgToChar("That object doesn't have any triggers.\r\n", ch);
			} else if (!str_cmp(arg2, "all") || !str_cmp(arg2, "все")) {
				object->cleanup_script();
				SendMsgToChar(fmt::format("All triggers removed from {}.\r\n",
										  !object->get_short_description().empty()
										  ? object->get_short_description() : object->get_aliases()), ch);
				timechange_unregister_obj(object);
			} else if (trigger &&  object->get_script()->remove_trigger(atoi(trigger))) {
				owner_trig[atoi(trigger)][-1].erase(GET_OBJ_VNUM(object));
				SendMsgToChar("Trigger removed.\r\n", ch);
			} else {
				timechange_unregister_obj(object);
				SendMsgToChar("That trigger was not found.\r\n", ch);
			}
		}
	}
}

void add_var_cntx(std::list<TriggerVar> &var_list, std::string name, std::string value, long id) {
/*++
	Добавление переменной в список с учетом контекста (СТРОГИЙ поиск).
	При добавлении в список локальных переменных контекст должен быть 0.

	var_list	- список переменных
	name		- имя переменной
	value		- значение переменной
	id			- контекст переменной
--*/
	TriggerVar vd;

	utils::ConvertToLow(name);
	utils::ConvertToLow(value);
	vd.name = name;
	vd.value = value;
	vd.context = id;
	auto it = std::find_if(var_list.begin(), var_list.end(), [&name, id](const TriggerVar &vd) { return (vd.name == name) && (vd.context == id); });
	if (it != var_list.end()) {
		*it = vd;
	} else {
		var_list.push_back(vd);
	}
}

TriggerVar find_var_cntx(const std::list<TriggerVar> &var_list, std::string name, long id) {
	utils::ConvertToLow(name);
	auto it = std::find_if(var_list.begin(), var_list.end(), [&name, id](const TriggerVar &vd) { return (vd.name == name) && (vd.context == id); });
	if (it != var_list.end()) {
		return *it;
	}
	return {};
}

int remove_var_cntx(std::list<TriggerVar> &var_list, std::string name, long id) {
/*++
	Удаление переменной из списка с учетом контекста (СТРОГИЙ поиск).

	Поиск строгий.

	var_list	- список переменных
	name		- имя переменной
	id			- контекст переменной

	Возвращает:
	   1 - переменная найдена и удалена
	   0 - переменная не найдена

--*/
	utils::ConvertToLow(name);
	auto erased = std::erase_if(var_list, [&name, id](const TriggerVar &vd) { return (vd.name == name) && (vd.context == id); });
	if (erased > 0) {
		return 1;
	}
	return 0;
}

bool CheckSript(const ObjData *go, const long type) {
	return !go->get_script()->is_purged() && go->get_script()->has_triggers()
		&& IS_SET(SCRIPT_TYPES(go->get_script()), type);
}

bool CheckScript(const CharData *go, const long type) {
	return !SCRIPT(go)->is_purged() && SCRIPT(go)->has_triggers() && IS_SET(SCRIPT_TYPES(go->script), type);
}

bool CheckSript(const RoomData *go, const long type) {
	return !SCRIPT(go)->is_purged() && SCRIPT(go)->has_triggers() && IS_SET(SCRIPT_TYPES(go->script), type);
}

// * Изменение указанной целочисленной константы
long gm_char_field(CharData *ch, char *field, char *subfield, long val) {
	int tmpval;
	if (*subfield) {
		log(fmt::format("DG_Script: Set {} with <{}> for {}.", field, subfield, GET_NAME(ch)));
		if (*subfield == '-')
			return (val - atoi(subfield + 1));
		else if (*subfield == '+')
			return (val + atoi(subfield + 1));
		else if ((tmpval = atoi(subfield)) > 0)
			return tmpval;
	}
	return val;
}

bool IsUID(const char *name) {
	if (*name == UID_CHAR
			|| *name == UID_ROOM
			|| *name == UID_OBJ
			|| *name == UID_CHAR_ALL) {
		return true;
	}
return false;
}

int text_processed(char *field, char *subfield, TriggerVar vd, char *str, size_t str_size) {
	*str = '\0';
	if (vd.name.empty() || vd.value.empty())
		return false;

	if (!str_cmp(field, "strlen")) {
		snprintf(str, str_size, "%zu", vd.value.size());
		return true;
	} else if (!str_cmp(field, "trim")) {
		snprintf(str, str_size, "%s", utils::TrimCopy(vd.value).c_str());
		return true;
	} else if (!str_cmp(field, "fullword")) {
		// Регистра в DG нет, и сравнивать с его учетом нельзя: add_var_cntx понижает
		// значение у каждого set/eval/global/worlds, а подполе приходит как написано в
		// скрипте -- %actor.iname% отдает имя падежом, то есть с большой буквы. Побайтовое
		// сравнение их не сводило никогда: проверка по списку имен была вечно ложной, молча,
		// без следа в логе. Из-за этого в зоне 780 не работала вся линейка квестов.
		// Границу слова ищем разбором по пробелам, а не регулярным выражением: \b в
		// std::regex на кириллице не работает.
		std::string sentence = vd.value;
		utils::ConvertToLow(sentence);
		std::string needle(subfield ? subfield : "");
		utils::ConvertToLow(needle);

		std::vector<std::string> words;
		std::istringstream is(sentence);
		std::string word;
		while (is >> word) {
			words.push_back(word);
		}

		const bool found = std::find(words.begin(), words.end(), needle) != words.end();
		snprintf(str, str_size, "%s", found ? "1" : "0");
		return true;
	} else if (!str_cmp(field, "contains")) {
		if (str_str(vd.value.c_str(), subfield))
			snprintf(str, str_size, "1");
		else
			snprintf(str, str_size, "0");
		return true;
	} else if (!str_cmp(field, "car")) {
		const char *car = vd.value.c_str();
		while (*car && !isspace(*car))
			*str++ = *car++;
		*str = '\0';
		return true;
		} else if (!str_cmp(field, "isuid")) {
		snprintf(str, str_size, "%s", IsUID(subfield)? "1" : "0");
	} else if (!str_cmp(field, "cdr")) {
		const char *cdr = vd.value.c_str();
		while (*cdr && !isspace(*cdr))
			cdr++;    // skip 1st field
		while (*cdr && isspace(*cdr))
			cdr++;    // skip to next
		while (*cdr)
			*str++ = *cdr++;
		*str = '\0';
		return true;
	} else if (!str_cmp(field, "words")) {
		int n = 0;
		// Подсчет количества слов или получение слова
		char buf1[kMaxTrglineLength];
		char buf2[kMaxTrglineLength];
		buf1[0] = 0;
		snprintf(buf2, sizeof(buf2), "%s", vd.value.c_str());
		if (*subfield) {
			for (n = atoi(subfield); n; --n) {
				half_chop(buf2, buf1, buf2);
			}
			snprintf(str, str_size, "%s", buf1);
		} else {
			while (buf2[0] != 0) {
				half_chop(buf2, buf1, buf2);
				++n;
			}
			snprintf(str, str_size, "%d", n);
		}
		return true;
	} else if (!str_cmp(field, "mudcommand"))    // find the mud command returned from this text
	{
		// NOTE: you may need to replace "cmd_info" with "complete_cmd_info",
		// depending on what patches you've got applied.
		extern const struct command_info cmd_info[];
		// on older source bases:    extern struct command_info *cmd_info;
		int cmd = 0;
		const size_t length = strlen(vd.value.c_str());
		while (*cmd_info[cmd].command != '\n') {
			if (!strncmp(cmd_info[cmd].command, vd.value.c_str(), length)) {
				break;
			}
			cmd++;
		}

		if (*cmd_info[cmd].command == '\n')
			*str = '\0';
		else
			snprintf(str, str_size, "%s", cmd_info[cmd].command);
		return true;
	}

	return false;
}

// Команды загрузки из dg_*cmd.cpp - для world.loadobj (загрузка по типу триггера)
void do_mload(CharData *ch, char *argument, int cmd, int subcmd, Trigger *trig);
void do_dgoload(ObjData *obj, char *argument, int cmd, int subcmd, Trigger *trig);
void do_wload(RoomData *room, char *argument, int cmd, int subcmd, Trigger *trig);

// Изъять предмет оттуда, где он сейчас лежит, кем бы он ни держался. Нужно и для
// object.put, и для object.placetoroom, поэтому вынесено из обоих.
// Возвращает false, если предмет уже нигде -- вызывающему в этом случае размещать нечего.
static bool RemoveObjFromAnywhere(ObjData *obj) {
	if (obj->get_worn_by()) {
		UnequipChar(obj->get_worn_by(), obj->get_worn_on(), CharEquipFlags());
	} else if (obj->get_carried_by()) {
		RemoveObjFromChar(obj);
	} else if (obj->get_in_obj()) {
		RemoveObjFromObj(obj);
	} else if (obj->get_in_room() > kNowhere) {
		RemoveObjFromRoom(obj);
	} else {
		return false;
	}
	return true;
}

void find_replacement(void *go,
					  Script *sc,
					  Trigger *trig,
					  int type,
					  char *var,
					  char *field,
					  char *subfield,
					  char *str, size_t str_size) {
	TriggerVar vd;
	CharData *mob = nullptr, *rndm;
	ObjData *tmp_obj = nullptr, *obj = nullptr;
	RoomData *tmp_room = nullptr, *room = nullptr;
	std::string name;
	int num = 0, count = 0;
	char uid_type = '\0';
	char tmp[kMaxTrglineLength] = {};
	const char *send_cmd[] = {"msend", "osend", "wsend"};
	const char *echo_cmd[] = {"mecho", "oecho", "wecho"};
	const char *echoaround_cmd[] = {"mechoaround", "oechoaround", "wechoaround"};
	const char *door[] = {"mdoor", "odoor", "wdoor"};
	const char *force[] = {"mforce", "oforce", "wforce"};
	const char *load[] = {"mload", "oload", "wload"};
	const char *purge[] = {"mpurge", "opurge", "wpurge"};
	const char *teleport[] = {"mteleport", "oteleport", "wteleport"};
	const char *damage[] = {"mdamage", "odamage", "wdamage"};
	const char *featturn[] = {"mfeatturn", "ofeatturn", "wfeatturn"};
	const char *skillturn[] = {"mskillturn", "oskillturn", "wskillturn"};
	const char *skilladd[] = {"mskilladd", "oskilladd", "wskilladd"};
	const char *spellturn[] = {"mspellturn", "ospellturn", "wspellturn"};
	const char *spelladd[] = {"mspelladd", "ospelladd", "wspelladd"};
	const char *spellitem[] = {"mspellitem", "ospellitem", "wspellitem"};
	const char *portal[] = {"mportal", "oportal", "wportal"};
	const char *at[] = {"mat", "oat", "wat"};
	const char *zoneecho[] = {"mzoneecho", "ozoneecho", "wzoneecho"};
	const char *spellturntemp[] = {"mspellturntemp", "ospellturntemp", "wspellturntemp"};

	if (!subfield) {
		subfield = nullptr;    // Чтобы проверок меньше было
	}

	// X.global() will have a NULL trig
	if (trig)
		vd = find_var_cntx(trig->var_list, var, 0);
	if (trig && vd.name.empty())
		vd = find_var_cntx(sc->global_vars, var, trig->context);
	if (trig && vd.name.empty())
		vd = find_var_cntx(worlds_vars, var, trig->context);

	*str = '\0';

	if (!field || !*field) {
		if (!vd.name.empty()) {
			snprintf(str, str_size, "%s", vd.value.c_str());
		} else {
			if (!str_cmp(var, "self")) {
				long uid;
				// заменить на UID
				switch (type) {
					case MOB_TRIGGER: uid = ((CharData *) go)->get_uid();
						uid_type = UID_CHAR;
						break;

					case OBJ_TRIGGER: uid = ((ObjData *) go)->get_uid();
						uid_type = UID_OBJ;
						break;

					case WLD_TRIGGER: uid = find_room_uid(((RoomData *) go)->vnum);
						uid_type = UID_ROOM;
						break;

					default: snprintf(str, str_size, "self");
						return;
				}
				snprintf(str, str_size, "%c%ld", uid_type, uid);
			} else if (!str_cmp(var, "door"))
				snprintf(str, str_size, "%s", door[type]);
			else if (!str_cmp(var, "contextval"))
				snprintf(str, str_size, "%ld", trig->context);
			else if (!str_cmp(var, "force"))
				snprintf(str, str_size, "%s", force[type]);
			else if (!str_cmp(var, "load"))
				snprintf(str, str_size, "%s", load[type]);
			else if (!str_cmp(var, "purge"))
				snprintf(str, str_size, "%s", purge[type]);
			else if (!str_cmp(var, "teleport"))
				snprintf(str, str_size, "%s", teleport[type]);
			else if (!str_cmp(var, "damage"))
				snprintf(str, str_size, "%s", damage[type]);
			else if (!str_cmp(var, "send"))
				snprintf(str, str_size, "%s", send_cmd[type]);
			else if (!str_cmp(var, "echo"))
				snprintf(str, str_size, "%s", echo_cmd[type]);
			else if (!str_cmp(var, "echoaround"))
				snprintf(str, str_size, "%s", echoaround_cmd[type]);
			else if (!str_cmp(var, "featturn"))
				snprintf(str, str_size, "%s", featturn[type]);
			else if (!str_cmp(var, "skillturn"))
				snprintf(str, str_size, "%s", skillturn[type]);
			else if (!str_cmp(var, "skilladd"))
				snprintf(str, str_size, "%s", skilladd[type]);
			else if (!str_cmp(var, "spellturn"))
				snprintf(str, str_size, "%s", spellturn[type]);
				else if (!str_cmp(var, "spellturntemp"))
				snprintf(str, str_size, "%s", spellturntemp[type]);
			else if (!str_cmp(var, "spelladd"))
				snprintf(str, str_size, "%s", spelladd[type]);
			else if (!str_cmp(var, "spellitem"))
				snprintf(str, str_size, "%s", spellitem[type]);
			else if (!str_cmp(var, "portal"))
				snprintf(str, str_size, "%s", portal[type]);
			else if (!str_cmp(var, "at"))
				snprintf(str, str_size, "%s", at[type]);
			else if (!str_cmp(var, "zoneecho"))
				snprintf(str, str_size, "%s", zoneecho[type]);
		}
		return;
	}

	if (IsUID(vd.value.c_str())) {
		CharData *ch;
		name = vd.value;
		switch (type) {
			case MOB_TRIGGER: ch = (CharData *) go;
				if (name.empty()) {
					log("SYSERROR: null name (%s:%d %s)", __FILE__, __LINE__, __func__);
					break;
				}
				if (!ch) {
					log("SYSERROR: null ch (%s:%d %s)", __FILE__, __LINE__, __func__);
					break;
				}
				{
				target_resolver::Query q_mob_in_room;
				q_mob_in_room.scopes = {target_resolver::Scope::kRoom};
				q_mob_in_room.name = name.c_str();
				q_mob_in_room.room_override = ch->in_room;
				q_mob_in_room.visible_only = false;
				if ((obj = get_object_in_equip(ch, name.c_str())));
				else if ((obj = get_obj_in_list(name.c_str(), ch->carrying)));
				else if ((mob = target_resolver::ResolveChar(ch, q_mob_in_room)));
				else if ((obj = get_obj_in_list(name.c_str(), world[ch->in_room]->contents)));
				else if ((mob = get_char(name.c_str())));
				else if ((obj = get_obj(name.c_str(), GET_TRIG_VNUM(trig))));
				else if ((room = get_room(name.c_str()))) {
				}
				}
				break;
			case OBJ_TRIGGER: tmp_obj = (ObjData *) go;
				if ((mob = get_char_by_obj(tmp_obj, name.c_str())));
				else if ((obj = get_obj_by_obj(tmp_obj, name.c_str())));
				else if ((room = get_room(name.c_str()))) {
				}
				break;
			case WLD_TRIGGER: tmp_room = (RoomData *) go;
				if ((mob = get_char_by_room(tmp_room, name.c_str())));
				else if ((obj = get_obj_by_room(tmp_room, name.c_str())));
				else if ((room = get_room(name.c_str()))) {
				}
				break;
		}
	} else {
		if (!str_cmp(var, "self")) {
			switch (type) {
				case MOB_TRIGGER: mob = (CharData *) go;
					break;
				case OBJ_TRIGGER: obj = (ObjData *) go;
					break;
				case WLD_TRIGGER: room = (RoomData *) go;
					break;
			}
		} else if (!str_cmp(var, "exist")) {
			if (!str_cmp(field, "mob") && (num = atoi(subfield)) > 0) {
				if (GetMobRnum(num) <= 0) {
					trig_log(trig, fmt::format("Указан неверный параметр vnum ({}) в exist.mob", num).c_str());
					snprintf(str, str_size, "0");
					return;
				}
				num = count_char_vnum(num);
				snprintf(str, str_size, "%c", num > 0 ? '1' : '0');
			} else if (!str_cmp(field, "obj") && (num = atoi(subfield)) > 0) {
				auto rnum = GetObjRnum(num);

				if (rnum <= 0) {
					trig_log(trig, fmt::format("Указан неверный параметр vnum ({}) в exist.obj", num).c_str());
					snprintf(str, str_size, "0");
					return;
				}
				num = CountGameObjs(rnum);
				snprintf(str, str_size, "%c", num > 0 ? '1' : '0');
			} else if (!str_cmp(field, "pc")) {
				for (auto d = descriptor_list; d; d = d->next) {
					if (d->state != EConState::kPlaying)
						continue;
					if (!str_cmp(subfield, GET_NAME(d->character))) {
						snprintf(str, str_size, "1");
						return;
					}
				}
				snprintf(str, str_size, "0");
			}
			return;
		} else if (!str_cmp(var, "world")) {
			num = atoi(subfield);
			if ((!str_cmp(field, "curobj") || !str_cmp(field, "curobjs")) && num > 0) {
				auto rnum = GetObjRnum(num);

				if (rnum <= 0) {
					trig_log(trig, fmt::format("Указан неверный параметр vnum ({}) в curobjs", num).c_str());
					snprintf(str, str_size, "0");
					return;
				}
				if (stable_objs::IsTimerUnlimited(obj_proto[rnum].get())) {
					snprintf(str, str_size, "0");
				} else {
					snprintf(str, str_size, "%d", obj_proto.actual_count(rnum));
				}
			} else if ((!str_cmp(field, "gameobj") || !str_cmp(field, "gameobjs")) && num > 0) {
				auto rnum = GetObjRnum(num);
				int count = 0;

				if (rnum <= 0) {
					trig_log(trig, fmt::format("Указан неверный параметр vnum ({}) в gameobjs", num).c_str());
					snprintf(str, str_size, "0");
					return;
				}
				ObjRnum orn = obj_proto[rnum]->get_parent_rnum();

				if (orn > -1 && CAN_WEAR(obj_proto[rnum].get(), EWearFlag::kTake) && !obj_proto[rnum].get()->has_flag(EObjFlag::kQuestItem)) {
					count = CountGameObjs(orn);
				} else {
					count = CountGameObjs(rnum);
				}
				snprintf(str, str_size, "%d", count);
			} else if (!str_cmp(field, "people") && num > 0) {
				snprintf(str, str_size, "%d", trgvar_in_room(num));
			} else if (!str_cmp(field, "zonenpc") && num > 0) {
				std::string uids;
				int from =0, to = 0;
				auto result = GetZoneRooms(GetZoneRnum(num), &from , &to);
				if (result == 0) {
					trig_log(trig, fmt::format("В зоне {} нет комнат", num));
				}
				for (RoomRnum rrn = from; rrn <= to; rrn++) {
					for (const auto ch : world[rrn]->people) {
						if (!ch->IsNpc() || IsCharmice(ch))
							continue;
						uids += fmt::format("{}{} ", UID_CHAR, ch->get_uid());
					}
				}
				if (!uids.empty()) {
					uids.pop_back();
				}
				if (uids.size() >= str_size) {
					trig_log(trig, fmt::format("{}({}): список не влез в строку и обрезан, {} байт из {}", field, num, str_size - 1, uids.size()));
				}
				snprintf(str, str_size, "%s", uids.c_str());
			} else if (!str_cmp(field, "zonechar") && num > 0) {
				std::string uids;
				int from =0, to = 0;
				auto result = GetZoneRooms(GetZoneRnum(num), &from , &to);
				if (result == 0) {
					trig_log(trig, fmt::format("В зоне {} нет комнат", num));
				}
				for (RoomRnum rrn = from; rrn <= to; rrn++) {
					for (const auto ch : world[rrn]->people) {
						if (ch->IsNpc() && !IsCharmice(ch))
							continue;
						if (GET_INVIS_LEV(ch) > 0)
							continue;
						uids += fmt::format("{}{} ", UID_CHAR, ch->get_uid());
					}
				}
				if (!uids.empty()) {
					uids.pop_back();
				}
				if (uids.size() >= str_size) {
					trig_log(trig, fmt::format("{}({}): список не влез в строку и обрезан, {} байт из {}", field, num, str_size - 1, uids.size()));
				}
				snprintf(str, str_size, "%s", uids.c_str());
			} else if (!str_cmp(field, "zonepc") && num > 0) {
				std::string uids;
				int from = 0, to = 0;
				GetZoneRooms(GetZoneRnum(num), &from , &to);
				for (auto d = descriptor_list; d; d = d->next) {
					if (d->state != EConState::kPlaying || GET_INVIS_LEV(d->character) > 0)
						continue;
					if (d->character->in_room >= from && d->character->in_room <= to) {
						uids += fmt::format("{}{} ", UID_CHAR, d->character->get_uid());
					}
				}
				if (!uids.empty()) {
					uids.pop_back();
				}
				if (uids.size() >= str_size) {
					trig_log(trig, fmt::format("{}({}): список не влез в строку и обрезан, {} байт из {}", field, num, str_size - 1, uids.size()));
				}
				snprintf(str, str_size, "%s", uids.c_str());
			} else if (!str_cmp(field, "zoneall") && num > 0) {
				std::string uids;
				int from =0, to = 0;
				auto result = GetZoneRooms(GetZoneRnum(num), &from , &to);
				if (result == 0) {
					trig_log(trig, fmt::format("В зоне {} нет комнат", num));
				}
				for (RoomRnum rrn = from; rrn <= to; rrn++) {
					for (const auto ch : world[rrn]->people) {
						uids += fmt::format("{}{} ", UID_CHAR, ch->get_uid());
					}
				}
				if (!uids.empty()) {
					uids.pop_back();
				}
				if (uids.size() >= str_size) {
					trig_log(trig, fmt::format("{}({}): список не влез в строку и обрезан, {} байт из {}", field, num, str_size - 1, uids.size()));
				}
				snprintf(str, str_size, "%s", uids.c_str());
			} else if (!str_cmp(field, "runestonevnums")) {
				const auto &runestone_vnums = MUD::Runestones().GetVnumRoster();
				auto result = fmt::format("{}", fmt::join(runestone_vnums, " "));
				snprintf(str, str_size, "%s", result.c_str());
			} else if (!str_cmp(field, "runestonenames")) {
				const auto &runestone_names = MUD::Runestones().GetNameRoster();
				auto result = fmt::format("{}", fmt::join(runestone_names, " "));
				snprintf(str, str_size, "%s", result.c_str());
			} else if ((!str_cmp(field, "curmob") || !str_cmp(field, "curmobs")) && num > 0) {
				num = count_char_vnum(num);
				if (num >= 0)
					snprintf(str, str_size,"%d", num);
		} else if (!str_cmp(field, "recalczone")) {
			std::string error;
			const auto args = ParseRecalcZoneArgs(utils::Split(subfield, ','), error);
			if (!args) {
				trig_log(trig, fmt::format("recalczone: {}", error));
				return;
			}
			// Отказ (не данж, нет зоны) -- зону не трогаем: раньше её чистили и сбрасывали и тогда.
			if (!RecalcAndResetZone(*args, error)) {
				trig_log(trig, fmt::format("recalczone: {}", error));
				return;
			}
			// Строка нужна для разбора по логу, а не богам онлайн, поэтому log() в syslog, а не
			// trig_log(), который дублирует запись в канал ERRLOG. Заодно пишем зону-оригинал
			// (copy_from_zone): по одному номеру инстанса данжа непонятно, что пересчитывается.
			// Имя и внум триггера подставляем сами -- их давал trig_log, а без них не найти,
			// кто затеял пересчет.
			log(fmt::format("Пересчитал зону {} (оригинал {}) {} {} {} [триггер {}, VNum: {}]",
					args->zone_vnum, zone_table[GetZoneRnum(args->zone_vnum)].copy_from_zone,
					args->remorts, args->player_level, args->difficulty,
					GET_TRIG_NAME(trig), GET_TRIG_VNUM(trig)));
			} else if (!str_cmp(field, "createdungeon")) {
				utils::Trim(subfield);
				std::string arg = subfield;
				std::vector<std::string> tokens = utils::Split(arg, ' ');
				if (tokens.size() == 1) {
					int zrn = dungeons::ZoneCopy(num);
					if (zrn > 0)
						snprintf(str, str_size, "%d", zone_table[zrn].vnum);
					else{
						snprintf(str, str_size, "%s", "0");
					}
				} else if (tokens.size() > 1) {
					snprintf(str, str_size, "%s", dungeons::CreateComplexDungeon(trig, tokens).c_str());
				} else {
					snprintf(str, str_size, "%s", "0");
				}
			} else if (!str_cmp(field, "isdungeon") && num > 0) {
				// Номер зоны берется из триггера: для несуществующей GetZoneRnum() вернет
				// kNoZone (-1), а zone_table[-1] роняет сервер.
				ZoneRnum zrn = GetZoneRnum(num);
				snprintf(str, str_size, "%d", zrn < 0 ? 0 : zone_table[zrn].copy_from_zone);
			} else if (!str_cmp(field, "zoneentrance") && num > 0) {
				ZoneRnum zrn = GetZoneRnum(num);
				snprintf(str, str_size, "%d", zrn < 0 ? 0 : zone_table[zrn].entrance);
			} else if (!str_cmp(field, "deletedungeon") && num > 0) {
				dungeons::DungeonReset(GetZoneRnum(num));
			} else if (!str_cmp(field, "zonename") && num > 0) {
				ZoneRnum zrn = GetZoneRnum(num);
				if (zrn <= 0) {
					snprintf(str, str_size, "0");
				} else {
					snprintf(str, str_size, "%s", zone_table[zrn].name.c_str());
				}
			} else if (!str_cmp(field, "zreset") && num > 0) {
				UniqueList<ZoneRnum> zone_repop_list;
				ZoneRnum zrn = GetZoneRnum(num);
				if (zrn < 0) {
					trig_log(trig, "Некорректный номер зоны в zreset");
					return;
				}
				zone_repop_list.push_back(zrn);
				DecayObjectsOnRepop(zone_repop_list);
				ResetZone(zrn);
			} else if (!str_cmp(field, "mob") && num > 0) {
				num = find_id_by_char_vnum(num);

				if (num >= 0)
					snprintf(str, str_size, "%c%d", UID_CHAR, num);
				else
					snprintf(str, str_size, "0");
			} else if (!str_cmp(field, "obj") && num > 0) {
				num = find_id_by_obj_vnum(num);

				if (num >= 0)
					snprintf(str, str_size, "%c%d", UID_OBJ, num);
				else
					snprintf(str, str_size, "0");
			} else if (!str_cmp(field, "room") && num > 0) {
				num = find_room_uid(num);
				if (num > 0)
					snprintf(str, str_size, "%c%d", UID_ROOM, num);
				else
					snprintf(str, str_size, "0");
			} else if (!str_cmp(field, "CanBeLoaded") && num > 0) {
				const auto rnum = GetObjRnum(num);

				if (rnum == 0) {
					// rnum 0 -- служебный прототип, из него движок делает трупы и деньги.
					trig_log(trig, fmt::format("#{} -- служебный прототип, грузить нельзя (canbeloaded)", num).c_str());
					snprintf(str, str_size, "0");
					return;
				}
				if (rnum < 0) {
					trig_log(trig, fmt::format("Указан неверный параметр vnum ({}) в canbeloaded", num).c_str());
					snprintf(str, str_size, "0");
					return;
				}
				if (stable_objs::IsTimerUnlimited(obj_proto[rnum].get()) || (GetObjMIW(rnum) < 0)) {
					snprintf(str, str_size, "1");
					return;
				}
				if (obj_proto.actual_count(rnum) < GetObjMIW(rnum)) {
					snprintf(str, str_size, "1");
				} else {
					snprintf(str, str_size, "0");
				}
			} else if (!str_cmp(field, "loadobj") && num > 0) {
				// world.loadobj(vnum, chance): загрузить предмет с шансом chance (1..1000 промилле),
				// учитывая MIW. Размещение делает штатная команда load по типу триггера.
				// Возвращает "1" при загрузке, иначе "0". Загруженный предмет доступен через
				// %LoadedUid% (выставляет load-команда).
				const auto rnum = GetObjRnum(num);

				if (rnum == 0) {
					// rnum 0 -- служебный прототип, из него движок делает трупы и деньги.
					trig_log(trig, fmt::format("#{} -- служебный прототип, грузить нельзя (loadobj)", num).c_str());
					snprintf(str, str_size, "0");
					return;
				}
				if (rnum < 0) {
					trig_log(trig, fmt::format("Указан неверный параметр vnum ({}) в loadobj", num).c_str());
					snprintf(str, str_size, "0");
					return;
				}
				// второй аргумент (шанс) после vnum в subfield
				const char *p = subfield;
				while (*p && *p != ',' && *p != ' ') {
					p++;
				}
				while (*p == ',' || *p == ' ') {
					p++;
				}
				const int chance = atoi(p);

				if (chance < 1 || chance > 1000) {
					trig_log(trig, fmt::format("Неверный шанс ({}) в loadobj, нужно 1..1000", chance).c_str());
					snprintf(str, str_size, "0");
					return;
				}
				// проверка максимума в мире (логика как в CanBeLoaded)
				const bool can_load = stable_objs::IsTimerUnlimited(obj_proto[rnum].get())
					|| (GetObjMIW(rnum) < 0)
					|| (obj_proto.actual_count(rnum) < GetObjMIW(rnum));

				if (!can_load) {
					snprintf(str, str_size, "0");
					return;
				}
				// бросок шанса
				if (number(1, 1000) > chance) {
					snprintf(str, str_size, "0");
					return;
				}
				// размещение штатной командой load в зависимости от типа триггера
				char loadarg[kMaxInputLength];
				snprintf(loadarg, sizeof(loadarg), "obj %d", num);
				switch (type) {
					case MOB_TRIGGER: do_mload((CharData *) go, loadarg, 0, 0, trig); break;
					case OBJ_TRIGGER: do_dgoload((ObjData *) go, loadarg, 0, 0, trig); break;
					case WLD_TRIGGER: do_wload((RoomData *) go, loadarg, 0, 0, trig); break;
					default: snprintf(str, str_size, "0"); return;
				}
				snprintf(str, str_size, "1");
			} else if ((!str_cmp(field, "maxobj") || !str_cmp(field, "maxobjs")) && num > 0) {
				num = GetObjRnum(num);
				if (num >= 0) {
					// если у прототипа беск.таймер,
					// то их оч много в мире
					if (stable_objs::IsTimerUnlimited(obj_proto[num].get()) || (GetObjMIW(num) < 0))
						snprintf(str, str_size, "9999999");
					else
						snprintf(str, str_size, "%d", GetObjMIW(num));
				}
			}
			return;
		} else if (!str_cmp(var, "weather")) {
			if (!str_cmp(field, "temp")) {
				snprintf(str, str_size, "%d", weather_info.temperature);
			} else if (!str_cmp(field, "moon")) {
				snprintf(str, str_size, "%d", weather_info.moon_day);
			} else if (!str_cmp(field, "sky")) {
				num = -1;
				if ((num = atoi(subfield)) > 0)
					num = GetRoomRnum(num);
				if (num != kNowhere)
					snprintf(str, str_size, "%d", (world[num]->weather.duration > 0 ? world[num]->weather.sky : weather_info.sky));
				else
					snprintf(str, str_size, "%d", weather_info.sky);
			} else if (!str_cmp(field, "type")) {
				char c;
				int wt = weather_info.weather_type;
				num = -1;
				if ((num = atoi(subfield)) > 0)
					num = GetRoomRnum(num);
				if (num != kNowhere && world[num]->weather.duration > 0)
					wt = world[num]->weather.weather_type;
				for (c = 'a'; wt; ++c, wt >>= 1)
				if (wt & 1) {
					size_t s_len = strlen(str);
					snprintf(str + s_len, str_size - s_len, "%c", c);
				}
			} else if (!str_cmp(field, "sunlight")) {
				switch (weather_info.sunlight) {
					case kSunDark: snprintf(str, str_size, "ночь");
						break;
					case kSunSet: snprintf(str, str_size, "закат");
						break;
					case kSunLight: snprintf(str, str_size, "день");
						break;
					case kSunRise: snprintf(str, str_size, "рассвет");
						break;
				}
			} else if (!str_cmp(field, "season")) {
				switch (weather_info.season) {
					case ESeason::kWinter: snprintf(str, str_size, "зима");
						break;
					case ESeason::kSpring: snprintf(str, str_size, "весна");
						break;
					case ESeason::kSummer: snprintf(str, str_size, "лето");
						break;
					case ESeason::kAutumn: snprintf(str, str_size, "осень");
						break;
				}
			}
			return;
		} else if (!str_cmp(var, "time")) {
			if (!str_cmp(field, "hour"))
				snprintf(str, str_size, "%d", time_info.hours);
			else if (!str_cmp(field, "day"))
				snprintf(str, str_size, "%d", time_info.day + 1);
			else if (!str_cmp(field, "month"))
				snprintf(str, str_size, "%d", time_info.month + 1);
			else if (!str_cmp(field, "year"))
				snprintf(str, str_size, "%d", time_info.year);
			return;
		} else if (!str_cmp(var, "date")) {
			time_t now_time = time(0);
			if (!str_cmp(field, "unix")) {
				snprintf(str, str_size, "%ld", static_cast<long>(now_time));
			} else if (!str_cmp(field, "exact")) {
				auto now = std::chrono::system_clock::now();
				auto now_ms = std::chrono::time_point_cast<std::chrono::milliseconds>(now);
				snprintf(str, str_size, "%lld", static_cast<long long>(now_ms.time_since_epoch().count()));
			} else if (!str_cmp(field, "yday")) {
				strftime(str, str_size, "%j", localtime(&now_time));
			} else if (!str_cmp(field, "wday")) {
				strftime(str, str_size, "%w", localtime(&now_time));
			} else if (!str_cmp(field, "second")) {
				strftime(str, str_size, "%S", localtime(&now_time));
			} else if (!str_cmp(field, "minute")) {
				strftime(str, str_size, "%M", localtime(&now_time));
			} else if (!str_cmp(field, "hour")) {
				strftime(str, str_size, "%H", localtime(&now_time));
			} else if (!str_cmp(field, "day")) {
				strftime(str, str_size, "%d", localtime(&now_time));
			} else if (!str_cmp(field, "month")) {
				strftime(str, str_size, "%m", localtime(&now_time));
			} else if (!str_cmp(field, "year")) {
				strftime(str, str_size, "%y", localtime(&now_time));
			}
			return;
		} else if (!str_cmp(var, "random")) {
			if (!str_cmp(field, "char")
				|| !str_cmp(field, "pc")
				|| !str_cmp(field, "npc")
				|| !str_cmp(field, "all")) {
				rndm = nullptr;
				count = 0;
				if (type == MOB_TRIGGER) {
					CharData *ch = (CharData *) go;
					for (const auto c : world[ch->in_room]->people) {
						if (GET_INVIS_LEV(c)
							|| (c == ch)) {
							continue;
						}

						if ((*field == 'a')
							|| (*field == 'p' && !c->IsNpc())
							|| (*field == 'n' && c->IsNpc() && !IS_CHARMED(c))
							|| (*field == 'c' && (!c->IsNpc() || IS_CHARMED(c)))) {
							if (!number(0, count)) {
								rndm = c;
							}

							count++;
						}
					}
				} else if (type == OBJ_TRIGGER) {
					for (const auto c : world[obj_room((ObjData *) go)]->people) {
						if (GET_INVIS_LEV(c)) {
							continue;
						}

						if ((*field == 'a')
							|| (*field == 'p' && !c->IsNpc())
							|| (*field == 'n' && c->IsNpc() && !IS_CHARMED(c))
							|| (*field == 'c' && (!c->IsNpc() || IS_CHARMED(c)))) {
							if (!number(0, count)) {
								rndm = c;
							}

							count++;
						}
					}
				} else if (type == WLD_TRIGGER) {
					for (const auto c : ((RoomData *) go)->people) {
						if (GET_INVIS_LEV(c)) {
							continue;
						}

						if ((*field == 'a')
							|| (*field == 'p' && !c->IsNpc())
							|| (*field == 'n' && c->IsNpc() && !IS_CHARMED(c))
							|| (*field == 'c' && (!c->IsNpc() || IS_CHARMED(c)))) {
							if (!number(0, count)) {
								rndm = c;
							}

							count++;
						}
					}
				}

				if (rndm) {
					snprintf(str, str_size, "%c%ld", UID_CHAR, rndm->get_uid());
				}
			} else {
				if (!str_cmp(field, "num")) {
					num = atoi(subfield);
				} else {
					num = atoi(field);
				}
				snprintf(str, str_size, "%d", (num > 0) ? number(1, num) : 0);
			}

			return;
		} else if (!str_cmp(var, "number")) {
			if (!str_cmp(field, "range")) {
				std::string tempstr = subfield;
				std::string s1 = tempstr.substr(0, tempstr.find(','));
				std::string s2 = tempstr.substr(tempstr.find(',') +1 );
				int x = atoi(s1.c_str());
				int y = atoi(s2.c_str());
				snprintf(str, str_size, "%d", number(x, y));
			}
			return;
		} else if (!str_cmp(var, "what")) {
			if (*subfield == UID_CHAR || *subfield == UID_CHAR_ALL)
				snprintf(str, str_size, "%s", "char");
			else if (*subfield == UID_OBJ)
				snprintf(str, str_size, "%s", "obj");
			else if (*subfield == UID_ROOM)
				snprintf(str, str_size, "%s", "room");
			else
				snprintf(str, str_size, "%s", "0");
			return;
		} else if (!str_cmp(var, "array")) {
			utils::Trim(subfield);
			if (!str_cmp(field, "item")) {
				char *p = strchr(subfield, ',');
				int n = 0;
				if (!p) {
					if (*subfield == '\0'){
						snprintf(str, str_size, "0");
						return;
					}
					int count = 0;
					for(const char *c = subfield; *c; ++c) {
						if (*c == ' ' && *(c + 1) != ' ') {
							++count;
						}
					}
					snprintf(str, str_size, "%d", count + 1); // +1 за первое слово
					return;
				}
				*(p++) = '\0';
				n = atoi(p);
				p = subfield;
				while (n) {
					char *retval = p;
					char tmp;
					for (; n; p++) {
						if (*p == ' ' || *p == '\0') {
							n--;
							if (n && *p == '\0') {
								str[0] = '\0';
								return;
							}
							if (!n) {
								tmp = *p;
								*p = '\0';
								snprintf(str, str_size, "%s", retval);
								*p = tmp;
								return;
							} else {
								retval = p + 1;
							}
						}
					}
				}
			} else if (!str_cmp(field, "find")) {
				std::string arg = subfield;
				int index = 0;
				std::vector<std::string> tokens = utils::Split(arg, ',');

				if (tokens.size() < 2 || tokens.size() > 3) {
					trig_log(trig, "array.find: путанница в количестве аргументов");
					return;
				}
				if (tokens.size() == 3) {
					try {
						index = std::stoi(tokens.at(2));
					}
					catch (const std::invalid_argument &) {
						trig_log(trig, fmt::format("array.find: index кривой, указано '{}'", tokens.at(2)));
						return;
					}
					if (index < 0) {
						trig_log(trig, fmt::format("array.find: index меньше нуля, указано '{}'", tokens.at(2)));
						return;
					}
				}
				std::vector<std::string> arr = utils::Split(tokens.at(0));
				std::string elem = tokens.at(1);
				if (index > static_cast<int>(arr.size())) {
					trig_log(trig, "array.find: index больше размера массива");
					return;
				}
				std::vector<std::string>::iterator result;

				if (index == 0)
					result = std::find(arr.begin(), arr.end(), elem);
				else
					result = std::find(arr.begin() + index, arr.end(), elem);
				if (result == arr.end()) {
					snprintf(str, str_size, "0");
				} else {
					size_t dst = std::distance(arr.begin(), result);
					snprintf(str, str_size, "%zu", dst + 1);
				}
				return;
			} else if (!str_cmp(field, "remove")) {
				std::string arg = subfield;
				std::vector<std::string> tokens = utils::SplitAny(arg, ",");
				int index = 0;

				if (tokens.size() != 2) {
					trig_log(trig, "array.remove: путанница в количестве аргументов");
					return;
				}
				try {
					index = std::stoi(tokens.at(1));
				}
				catch (const std::invalid_argument &) {
					trig_log(trig, fmt::format("array.remove: index кривой или отсуствует, указано '{}'", tokens.at(1)));
					return;
				}
				if (index < 1) {
					trig_log(trig, fmt::format("array.remove: index меньше единицы, указано '{}'", tokens.at(1)));
					return;
				}
				std::vector<std::string> arr = utils::Split(tokens.at(0));
				if (index > static_cast<int>(arr.size())) {
					trig_log(trig, "array.remove: index больше размера массива");
					return;
				}
				index--; // в DG массивы с 1
				auto it = arr.begin();
				std::advance(it, index);
				arr.erase(it);
				std::string ss;

				for (auto res : arr) {
					ss = ss + res + " ";
				}
				if (!ss.empty())
					ss.pop_back();
				snprintf(str, str_size, "%s", ss.c_str());
				return;
			}
			/*Вот тут можно наделать вот так еще:
			else if (!str_cmp(field, "pop")) {}
			else if (!str_cmp(field, "shift")) {}
			else if (!str_cmp(field, "push")) {}
			else if (!str_cmp(field, "unshift")) {}
			*/
			snprintf(str, str_size, "%s", "array some error");
		}
	}

	if (mob) {
		if (!mob->IsNpc() && !mob->desc && name[0] == UID_CHAR) {
			CharacterLinkDrop = true;
		}
		if (name[0] == UID_CHAR_ALL) {
			uid_type = UID_CHAR_ALL;
		} else {
			uid_type = UID_CHAR;
		}
		if (text_processed(field, subfield, vd, str, str_size)) {
			return;
		}
		bool char_handled = true;
		if (!str_cmp(field, "global")) {
			if (mob->IsNpc()) {
				char *p = strchr(subfield, ',');
				if (p) {
					*p++ = '\0';
					std::string mstr{p};
					utils::Trim(mstr);
					add_var_cntx(mob->script->global_vars, subfield, mstr.c_str(), trig->context);
				} else {
					vd = find_var_cntx(mob->script->global_vars, subfield, trig->context);
					if (!vd.name.empty()) {
						snprintf(str, str_size, "%s", vd.value.c_str());
					}
				}
			}
		} else if (*field == 'u' || *field == 'U') {
			if (!str_cmp(field, "uniq")) {
				if (!mob->IsNpc())
					snprintf(str, str_size, "%ld", mob->get_uid());
			} else if (!str_cmp(field, "u")) {
				snprintf(str, str_size, "%s", grammar::SexEnding((mob)->get_sex(), 2));
			} else if (!str_cmp(field, "UPiname")) {
				std::string tmpname = GET_PAD(mob, 0);
				snprintf(str, str_size, "%s", utils::colorCAP(tmpname).c_str());
			} else if (!str_cmp(field, "UPrname")) {
				std::string tmpname = GET_PAD(mob, 1);
				snprintf(str, str_size, "%s", utils::colorCAP(tmpname).c_str());
			} else if (!str_cmp(field, "UPdname")) {
				std::string tmpname = GET_PAD(mob, 2);
				snprintf(str, str_size, "%s", utils::colorCAP(tmpname).c_str());
			} else if (!str_cmp(field, "UPvname")) {
				std::string tmpname = GET_PAD(mob, 3);
				snprintf(str, str_size, "%s", utils::colorCAP(tmpname).c_str());
			} else if (!str_cmp(field, "UPtname")) {
				std::string tmpname = GET_PAD(mob, 4);
				snprintf(str, str_size, "%s", utils::colorCAP(tmpname).c_str());
			} else if (!str_cmp(field, "UPpname")) {
				std::string tmpname = GET_PAD(mob, 5);
				snprintf(str, str_size, "%s", utils::colorCAP(tmpname).c_str());
			} else if (!str_cmp(field, "UPname")) {
				std::string tmpname = GET_NAME(mob);
				snprintf(str, str_size, "%s", utils::colorCAP(tmpname).c_str());
				CharacterLinkDrop = false;
			} else if (!str_cmp(field, "unsetquest")) {
				if (*subfield && (num = atoi(subfield)) > 0) {
					mob->quested_remove(num);
					return;
				} else {
					trig_log(trig, "Ошибка в параметрах unsetquest");
					return;
				}
			}
		} else if (!str_cmp(field, "iname")) {
			if (*subfield) {
				if (native_text::char_count(subfield) > MAX_MOB_NAME)
					subfield[native_text::char_offset(subfield, MAX_MOB_NAME - 1)] = '\0';
				mob->player_data.PNames[grammar::ECase::kNom] = subfield;
			}
			else
				snprintf(str, str_size, "%s", GET_PAD(mob, 0));
		}
		else if (!str_cmp(field, "rname")) {
			if (*subfield) {
				if (native_text::char_count(subfield) > MAX_MOB_NAME)
					subfield[native_text::char_offset(subfield, MAX_MOB_NAME - 1)] = '\0';
				mob->player_data.PNames[grammar::ECase::kGen] = subfield;
			}
			else
				snprintf(str, str_size, "%s", GET_PAD(mob, 1));
		}
		else if (!str_cmp(field, "dname")) {
			if (*subfield) {
				if (native_text::char_count(subfield) > MAX_MOB_NAME)
					subfield[native_text::char_offset(subfield, MAX_MOB_NAME - 1)] = '\0';
				mob->player_data.PNames[grammar::ECase::kDat] = subfield;
			}
			else
				snprintf(str, str_size, "%s", GET_PAD(mob, 2));
		}
		else if (!str_cmp(field, "vname")) {
			if (*subfield) {
				if (native_text::char_count(subfield) > MAX_MOB_NAME)
					subfield[native_text::char_offset(subfield, MAX_MOB_NAME - 1)] = '\0';
				mob->player_data.PNames[grammar::ECase::kAcc] = subfield;
			}
			else
				snprintf(str, str_size, "%s", GET_PAD(mob, 3));
		}
		else if (!str_cmp(field, "tname")) {
			if (*subfield) {
				if (native_text::char_count(subfield) > MAX_MOB_NAME)
					subfield[native_text::char_offset(subfield, MAX_MOB_NAME - 1)] = '\0';
				mob->player_data.PNames[grammar::ECase::kIns] = subfield;
			}
			else
				snprintf(str, str_size, "%s", GET_PAD(mob, 4));
		}
		else if (!str_cmp(field, "pname")) {
			if (*subfield) {
				if (native_text::char_count(subfield) > MAX_MOB_NAME)
					subfield[native_text::char_offset(subfield, MAX_MOB_NAME - 1)] = '\0';
				mob->player_data.PNames[grammar::ECase::kPre] = subfield;
			}
			else
				snprintf(str, str_size, "%s", GET_PAD(mob, 5));
		}
		else if (!str_cmp(field, "name")) {
			if (*subfield) {
				if (native_text::char_count(subfield) > MAX_MOB_NAME)
					subfield[native_text::char_offset(subfield, MAX_MOB_NAME - 1)] = '\0';
				mob->set_name(subfield);
			}
			else {
				snprintf(str, str_size, "%s", GET_NAME(mob));
				CharacterLinkDrop = false;
			}
		} else if (!str_cmp(field, "description")) {
			if (*subfield) {
				mob->player_data.long_descr = fmt::format("{}\r\n", subfield);
			}
			else {
				snprintf(str, str_size, "%s", mob->player_data.long_descr.c_str());
			}
		}
		else if (!str_cmp(field, "alias")) {
			if (*subfield) {
				mob->SetCharAliases(subfield);
			}
			else {
				snprintf(str, str_size, "%s", mob->GetCharAliases().c_str());
			}
		}
		else if (!str_cmp(field, "id"))
			snprintf(str, str_size, "%c%ld", UID_CHAR, mob->get_uid());
		else if (!str_cmp(field, "uid"))
			snprintf(str, str_size, "%c%ld", UID_CHAR, mob->get_uid());
		else if (!str_cmp(field, "level"))
			snprintf(str, str_size, "%d", GetRealLevel(mob));
		else if (!str_cmp(field, "remort")) {
			snprintf(str, str_size, "%d", remort::GetRealRemort(mob));
		} else if (!str_cmp(field, "hitp")) {
			if (*subfield)
				mob->set_hit((int) std::max(long(1), gm_char_field(mob, field, subfield, (long) mob->get_hit())));
			else
				snprintf(str, str_size, "%d", mob->get_hit());
		} else if (!str_cmp(field, "hitpadd")) {
			if (*subfield)
				mob->set_hit_add((int) gm_char_field(mob, field, subfield, (long) mob->get_hit_add()));
			else
				snprintf(str, str_size, "%d", mob->get_hit_add());
		} else if (!str_cmp(field, "maxhitp")) {
			if (*subfield && mob->IsNpc()) // доступно тока мобам
				mob->set_max_hit((int) gm_char_field(mob, field, subfield, (long) mob->get_max_hit()));
			else
				snprintf(str, str_size, "%d", mob->get_max_hit());
		} else if (!str_cmp(field, "mana")) {
			if (*subfield) {
				if (!mob->IsNpc()) {
					mob->mem_queue.stored = std::max(0L, gm_char_field(mob, field, subfield, (long) mob->mem_queue.stored));
				}
			} else {
				snprintf(str, str_size, "%d", mob->mem_queue.stored);
			}
		} else if (!str_cmp(field, "maxmana")) {
			snprintf(str, str_size, "%d", Mana(GetRealWis(mob)));
		} else if (!str_cmp(field, "getstat")) {
			if (*subfield)  {
				snprintf(str, str_size, "%lld", mob->GetStatistic(static_cast<CharStat::ECategory>(atoi(subfield))));
			}
		} else if (!str_cmp(field, "addstat")) {
			if (*subfield)  {
				char *p = strchr(subfield, ',');
				if (!p) {
					mob->IncreaseStatistic(static_cast<CharStat::ECategory>(atoi(subfield)), 1);
					return;
				}
				*(p++) = '\0';
				int n = atoi(p);
				p = subfield;
				mob->IncreaseStatistic(static_cast<CharStat::ECategory>(atoi(p)), n);
				return;
			}
		} else if (!str_cmp(field, "clearstat")) {
			if (*subfield)  {
				mob->ClearStatisticElement(static_cast<CharStat::ECategory>(atoi(subfield)));
				return;
			}
		} else if (!str_cmp(field, "move")) {
			if (*subfield)
				mob->set_move(std::max(long(0), gm_char_field(mob, field, subfield, mob->get_move())));
			else
				snprintf(str, str_size, "%d", mob->get_move());
		} else if (!str_cmp(field, "maxmove")) {
			snprintf(str, str_size, "%d", mob->get_max_move());
		} else if (!str_cmp(field, "moveadd")) {
			if (*subfield)
				mob->set_move_add((int) gm_char_field(mob, field, subfield, (long) mob->get_move_add()));
			else
				snprintf(str, str_size, "%d", mob->get_move_add());
		} else if (!str_cmp(field, "castsucc")) {
			if (*subfield)
				GET_CAST_SUCCESS(mob) = (int) gm_char_field(mob, field, subfield, (long) GET_CAST_SUCCESS(mob));
			else
				snprintf(str, str_size, "%d", GET_CAST_SUCCESS(mob));
		} else if (!str_cmp(field, "age")) {
			if (!mob->IsNpc())
				snprintf(str, str_size, "%d", CalcCharAge(mob)->year + GET_AGE_ADD(mob));
		} else if (!str_cmp(field, "hrbase")) {
			snprintf(str, str_size, "%d", GET_HR(mob));
		} else if (!str_cmp(field, "hradd")) {
			if (*subfield)
				GET_HR_ADD(mob) = (int) gm_char_field(mob, field, subfield, (long) GET_HR(mob));
			else
				snprintf(str, str_size, "%d", GET_HR_ADD(mob));
		} else if (!str_cmp(field, "hr")) {
			snprintf(str, str_size, "%d", GET_REAL_HR(mob));
		} else if (!str_cmp(field, "drbase")) {
			snprintf(str, str_size, "%d", GET_DR(mob));
		} else if (!str_cmp(field, "dradd")) {
			if (*subfield)
				GET_DR_ADD(mob) = (int) gm_char_field(mob, field, subfield, (long) GET_DR(mob));
			else
				snprintf(str, str_size, "%d", GET_DR_ADD(mob));
		} else if (!str_cmp(field, "dr")) {
			snprintf(str, str_size, "%d", GetRealDamroll(mob));
		} else if (!str_cmp(field, "acbase")) {
			snprintf(str, str_size, "%d", GET_AC(mob));
		} else if (!str_cmp(field, "acadd")) {
			if (*subfield)
				GET_AC_ADD(mob) = (int) gm_char_field(mob, field, subfield, (long) GET_AC(mob));
			else
				snprintf(str, str_size, "%d", GET_AC_ADD(mob));
		} else if (!str_cmp(field, "ac")) {
			snprintf(str, str_size, "%d", GetRealAc(mob));
		} else if (!str_cmp(field, "luck") || !str_cmp(field, "morale")) { // удача: обаяние/2 + прибавки
			// DEPRECATED(luck-rename): "morale"/"moraleadd" -- старые имена полей удачи. Удалить, когда триггеры
			// мира перепишут на "luck"/"luckadd".
			snprintf(str, str_size, "%d", luck::Value(mob));
		} else if (!str_cmp(field, "luckadd") || !str_cmp(field, "moraleadd")) { // прибавка удачи
			if (*subfield)
				GET_LUCK(mob) = (int) gm_char_field(mob, field, subfield, (long) GET_LUCK(mob));
			else
				snprintf(str, str_size, "%d", GET_LUCK(mob));
		} else if (!str_cmp(field, "poison")) {
			if (*subfield)
				GET_POISON(mob) = (int) gm_char_field(mob, field, subfield, (long) GET_POISON(mob));
			else
				snprintf(str, str_size, "%d", GET_POISON(mob));
		} else if (!str_cmp(field, "initiative")) {
			if (*subfield)
				GET_INITIATIVE(mob) = (int) gm_char_field(mob, field, subfield, (long) GET_INITIATIVE(mob));
			else
				snprintf(str, str_size, "%d", GET_INITIATIVE(mob));
		} else if (!str_cmp(field, "linkdrop")) {
			if (!mob->IsNpc() && !mob->desc) {
				snprintf(str, str_size, "1");
				CharacterLinkDrop = false; // чтоб триггер тут не прерывался для упавших в ЛД
			}
			else
				snprintf(str, str_size, "0");
		} else if (!str_cmp(field, "align")) {
			if (*subfield) {
				if (*subfield == '-')
					alignment::SetAlignment(mob, alignment::GetAlignment(mob) - std::max(1, atoi(subfield + 1)));
				else if (*subfield == '+')
					alignment::SetAlignment(mob, alignment::GetAlignment(mob) + std::max(1, atoi(subfield + 1)));
			} else
				snprintf(str, str_size, "%d", alignment::GetAlignment(mob));
		} else if (!str_cmp(field, "religion")) {
			if (*subfield && ((atoi(subfield) == kReligionPoly) || (atoi(subfield) == kReligionMono)))
				GET_RELIGION(mob) = atoi(subfield);
			else
				snprintf(str, str_size, "%d", GET_RELIGION(mob));
		} else if ((!str_cmp(field, "restore")) || (!str_cmp(field, "fullrestore"))) {
			if (!str_cmp(field, "fullrestore")) {
				DoArenaRestore(mob, (char *) mob->get_name().c_str(), 0, kScmdRestoreTrigger);
				trig_log(trig, "был произведен вызов DoArenaRestore!");
			} else {
				DoRestore(mob, (char *) mob->get_name().c_str(), 0, kScmdRestoreTrigger);
				trig_log(trig, "был произведен вызов DoRestore!");
			}
		} else if (!str_cmp(field, "dispel")) {
			// issue #3988: снимаем то же, что снимает магия, а не весь список подряд: иначе
			// вместе с бафами уходило волшебство надетого (аффекты с kAfFromEquipment заводит
			// надевание вещи, и affect_total их не воссоздаёт -- браслет оставался без своего
			// определения невидимости до перенадевания) и привязка призванного существа.
			if (RemoveDispellableAffects(mob)) {
				SendMsgToChar("Вы словно заново родились!\r\n", mob);
				affect_total(mob);
			}
		} else if (!str_cmp(field, "Currency")) {
			// %actor.Currency(<text_id>)% - кол-во любой валюты на руках (валюта задаётся id-аргументом).
			const auto *money_cur = &currencies::FindByTextIdNoCase(subfield);
			if (money_cur->GetId() < 0) {
				char errbuf[kMaxInputLength];
				snprintf(errbuf, sizeof(errbuf), "actor.Currency: unknown currency '%s'!", subfield);
				trig_log(trig, errbuf);
			}
			snprintf(str, str_size, "%ld", money_cur->GetId() >= 0 ? currencies::GetHand(*mob, money_cur->GetTextId()) : 0L);
		} else if (!str_cmp(field, "AddCurrency")) {
			// %actor.AddCurrency(<text_id>, <amount>)% - начислить (минус снимает). Слава и immortal-валюты не начисляются (страж откажет).
			auto args = utils::Split(subfield, ',');
			if (args.size() >= 2) {
				utils::TrimLeft(args[0]);
				utils::TrimRight(args[0]);
				const auto &money_cur = currencies::FindByTextIdNoCase(args[0]);
				if (money_cur.GetId() >= 0) {
					const long amount = atol(args[1].c_str());
					const long before = currencies::GetHand(*mob, money_cur.GetTextId());
					if (amount >= 0) {
						currencies::AddHand(*mob, money_cur.GetTextId(), amount);
					} else {
						currencies::RemoveHand(*mob, money_cur.GetTextId(), -amount);
					}
					LogTriggerCurrency(mob, money_cur,
									   currencies::GetHand(*mob, money_cur.GetTextId()) - before, trig);
				} else {
					char errbuf[kMaxInputLength];
					snprintf(errbuf, sizeof(errbuf), "actor.AddCurrency: unknown currency '%s'!", args[0].c_str());
					trig_log(trig, errbuf);
				}
			} else {
				trig_log(trig, "actor.AddCurrency: usage is %actor.AddCurrency(<currency_id>, <amount>)%");
			}
		} else if (!str_cmp(field, "gold")) {
			if (*subfield) {
				const long before = currencies::GetHand(*mob, currencies::kGold);
				int value;
				currencies::SetHand(*mob, currencies::kGold, std::max(long(0), gm_char_field(mob, field, subfield, currencies::GetHand(*mob, currencies::kGold))));
				value = currencies::GetHand(*mob, currencies::kGold) - before;
				mudlog(fmt::format("<{}> {{{}}} получил триггером {} {}. [Trigger: {}, Vnum: {}]",
								   GET_PAD(mob, 0),
								   GET_ROOM_VNUM(mob->in_room),
								   value,
								   MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom),
								   GET_TRIG_NAME(trig),
								   GET_TRIG_VNUM(trig)),
					   NRM, kLvlGreatGod, MONEY_LOG, true);
				// клан-налог
				const long diff = currencies::GetHand(*mob, currencies::kGold) - before;
				split_or_clan_tax(mob, diff);
				// стата для show money
				if (!mob->IsNpc() && mob->in_room > 0) {
					MoneyDropStat::add(zone_table[world[mob->in_room]->zone_rn].vnum, diff);
				}
			} else {
				snprintf(str, str_size, "%ld", currencies::GetHand(*mob, currencies::kGold));
			}
		} else if (!str_cmp(field, "bank")) {
			if (*subfield) {
				const long before = currencies::GetBank(*mob, currencies::kGold);
				currencies::SetBank(*mob, currencies::kGold, std::max(long(0), gm_char_field(mob, field, subfield, currencies::GetBank(*mob, currencies::kGold))));
				// клан-налог
				const long diff = currencies::GetBank(*mob, currencies::kGold) - before;
				split_or_clan_tax(mob, diff);
				// стата для show money
				if (!mob->IsNpc() && mob->in_room > 0) {
					MoneyDropStat::add(zone_table[world[mob->in_room]->zone_rn].vnum, diff);
				} 
			} else
				snprintf(str, str_size, "%ld", currencies::GetBank(*mob, currencies::kGold));
		} else if (!str_cmp(field, "exp") || !str_cmp(field, "questbodrich")) {
			if (!str_cmp(field, "questbodrich")) {
				if (*subfield) {
					if (IsCharmice(mob)) {
//						SendMsgToChar(mob->get_master(), "Квест чармисом, берем мастера\r\n");
						mob->get_master()->dquest(atoi(subfield));
					}
					else {
						mob->dquest(atoi(subfield));
					}
				}
			} else {
				if (*subfield) {
					if (*subfield == '-') {
						experience::EndowExpToChar(mob, -std::max(1, atoi(subfield + 1)));
						mudlog(fmt::format("SCRIPT_LOG (exp) у {} уменьшен опыт на {} в триггере {}",
										   GET_NAME(mob), std::max(1, atoi(subfield + 1)), GET_TRIG_VNUM(trig)),
							   BRF, kLvlGreatGod, ERRLOG, 1);
					} else if (*subfield == '+') {
						experience::EndowExpToChar(mob, +std::max(1, atoi(subfield + 1)));
						mudlog(fmt::format("SCRIPT_LOG (exp) у {} увеличен опыт на {} в триггере {}",
										   GET_NAME(mob), std::max(1, atoi(subfield + 1)), GET_TRIG_VNUM(trig)),
							   BRF, kLvlGreatGod, ERRLOG, 1);
					} else {
						mudlog(fmt::format("SCRIPT_LOG (exp) ОШИБКА! у {} напрямую указан опыт {} в триггере {}",
										   GET_NAME(mob), atoi(subfield + 1), GET_TRIG_VNUM(trig)),
							   BRF, kLvlGreatGod, ERRLOG, 1);
					}
				} else
					snprintf(str, str_size, "%ld", mob->get_exp());
			}
		} else if (!str_cmp(field, "MaxGainExp")) {
			snprintf(str, str_size, "%ld", (long) experience::max_exp_gain_pc(mob));
		} else if (!str_cmp(field, "TnlExp")) {
			snprintf(str, str_size, "%ld", experience::GetExpUntilNextLvl(mob, mob->GetLevel() + 1) - mob->get_exp());
		} else if (!str_cmp(field, "sex")) {
			snprintf(str, str_size, "%d", (int) mob->get_sex());
		} else if (!str_cmp(field, "clan")) {
			if (CLAN(mob)) {
				snprintf(str, str_size, "%s", CLAN(mob)->GetAbbrev());
				native_text::to_lower(str);
			} else
				snprintf(str, str_size, "0");
		} else if (!str_cmp(field, "ClanRank")) {
			if (CLAN(mob) && CLAN_MEMBER(mob))
				snprintf(str, str_size, "%d", CLAN_MEMBER(mob)->rank_num);
			else
				snprintf(str, str_size, "0");
		} else if (!str_cmp(field, "ClanLevel")) {
			if (CLAN(mob) && CLAN_MEMBER(mob))
				snprintf(str, str_size, "%d", CLAN(mob)->GetClanLevel());
			else
				snprintf(str, str_size, "0");
		} else if (!str_cmp(field, "m"))
			snprintf(str, str_size, "%s", grammar::DativePronoun((mob)->get_sex()));
		else if (!str_cmp(field, "s"))
			snprintf(str, str_size, "%s", grammar::PossessivePronoun((mob)->get_sex()));
		else if (!str_cmp(field, "e"))
			snprintf(str, str_size, "%s", grammar::PersonalPronoun((mob)->get_sex()));
		else if (!str_cmp(field, "g"))
			snprintf(str, str_size, "%s", grammar::SexEnding((mob)->get_sex(), 1));
		else if (!str_cmp(field, "w"))
			snprintf(str, str_size, "%s", grammar::SexEnding((mob)->get_sex(), 3));
		else if (!str_cmp(field, "q"))
			snprintf(str, str_size, "%s", grammar::SexEnding((mob)->get_sex(), 4));
		else if (!str_cmp(field, "y"))
			snprintf(str, str_size, "%s", grammar::SexEnding((mob)->get_sex(), 5));
		else if (!str_cmp(field, "a"))
			snprintf(str, str_size, "%s", grammar::SexEnding((mob)->get_sex(), 6));
		else if (!str_cmp(field, "r"))
			snprintf(str, str_size, "%s", grammar::SexEnding((mob)->get_sex(), 7));
		else if (!str_cmp(field, "x"))
			snprintf(str, str_size, "%s", grammar::SexEnding((mob)->get_sex(), 8));
		else if (!str_cmp(field, "h"))                                   // issue.mag-points
			snprintf(str, str_size, "%s", grammar::InstrEnding((mob)->get_sex()));
		else if (!str_cmp(field, "weight"))
			snprintf(str, str_size, "%d", GET_WEIGHT(mob));
		else if (!str_cmp(field, "CarryWeight"))
			snprintf(str, str_size, "%d", mob->char_specials.carry_weight);
		else if (!str_cmp(field, "cancarryweight"))
			snprintf(str, str_size, "%d", CAN_CARRY_W(mob));
		else if (!str_cmp(field, "CanBeSeen")) {
			// С аргументом %char.canbeseen(<смотрящий>)% - видит ли указанный
			// персонаж этого (sight::CanSee учитывает слепоту/невидимость/темноту).
			// Без аргумента сохраняем прежнее поведение: в MOB_TRIGGER проверяем
			// видимость мобом-хозяином триггера, иначе считаем видимым.
			CharData *viewer = *subfield ? get_char(subfield) : nullptr;
			if (viewer) {
				snprintf(str, str_size, sight::CanSee(viewer, mob) ? "1" : "0");
			} else if ((type == MOB_TRIGGER) && !sight::CanSee(((CharData *) go), mob)) {
				snprintf(str, str_size, "0");
			} else {
				snprintf(str, str_size, "1");
			}
		} else if (!str_cmp(field, "class")) {
			snprintf(str, str_size, "%d",  to_underlying(mob->GetClass()));
		} else if (!str_cmp(field, "race")) {
			snprintf(str, str_size, "%d", (int) GET_RACE(mob));
		} else if (!str_cmp(field, "fighting")) {
			if (mob->GetEnemy()) {
				snprintf(str, str_size, "%c%ld", UID_CHAR, (mob->GetEnemy())->get_uid());
			}
		} else if (!str_cmp(field, "iskiller")) {
			if (mob->IsFlagged(EPlrFlag::kKiller)) {
				snprintf(str, str_size, "1");
			} else {
				snprintf(str, str_size, "0");
			}
		} else if (!str_cmp(field, "ischarmice")) {
			if (IsCharmice(mob)) {
				snprintf(str, str_size, "1");
			} else {
				snprintf(str, str_size, "0");
			}
		} else if (!str_cmp(field, "isthief")) {
			if (mob->IsFlagged(EPlrFlag::kBurglar)) {
				snprintf(str, str_size, "1");
			} else {
				snprintf(str, str_size, "0");
			}
		} else if (!str_cmp(field, "rentable")) {
			if (!mob->IsNpc() && NORENTABLE(mob)) {
				snprintf(str, str_size, "0");
			} else {
				snprintf(str, str_size, "1");
			}
		} else if (!str_cmp(field, "cangetskill")) {
			auto skill_id = FixNameAndFindSkillId(subfield);
			if (skill_id > ESkill::kUndefined) {
				if (CanGetSkill(mob, skill_id)) {
					snprintf(str, str_size, "1");
				} else {
					snprintf(str, str_size, "0");
				}
			} else {
				trig_log(trig, fmt::format("wrong skill name '{}'!", subfield));
				snprintf(str, str_size, "0");
			}
		} else if (!str_cmp(field, "cangetspell")) {
			auto spell_id = FixNameAndFindSpellId(subfield);
			if (spell_id > ESpell::kUndefined) {
				if (CanGetSpell(mob, spell_id)) {
					snprintf(str, str_size, "1");
				} else {
					snprintf(str, str_size, "0");
				}
			} else {
				trig_log(trig, fmt::format("wrong spell name '{}'!", subfield));
				snprintf(str, str_size, "0");
			}
		} else if (!str_cmp(field, "cangetfeat")) {
			if (auto id = FindFeatId(subfield); id != EFeat::kUndefined) {
				if (CanGetFeat(mob, id))
					snprintf(str, str_size, "1");
				else
					snprintf(str, str_size, "0");
			} else {
				trig_log(trig, fmt::format("wrong feature name '{}'!", subfield));
				snprintf(str, str_size, "0");
			}
		} else if (!str_cmp(field, "agressor")) {
			if (AGRESSOR(mob))
				snprintf(str, str_size, "%d", AGRESSOR(mob));
			else
				snprintf(str, str_size, "0");
		} else if (!str_cmp(field, "vnum")) {
			snprintf(str, str_size, "%d", GET_MOB_VNUM(mob));
		} else if (!str_cmp(field, "str")) {
			snprintf(str, str_size, "%d", mob->get_str());
		} else if (!str_cmp(field, "stradd")) {
			snprintf(str, str_size, "%d", GET_STR_ADD(mob));
		} else if (!str_cmp(field, "realstr")) {
			snprintf(str, str_size, "%d", GetRealStr(mob));
		} else if (!str_cmp(field, "int")) {
			snprintf(str, str_size, "%d", mob->get_int());
		} else if (!str_cmp(field, "intadd")) {
			snprintf(str, str_size, "%d", GET_INT_ADD(mob));
		} else if (!str_cmp(field, "realint")) {
			snprintf(str, str_size, "%d", GetRealInt(mob));
		} else if (!str_cmp(field, "wis")) {
			snprintf(str, str_size, "%d", mob->get_wis());
		} else if (!str_cmp(field, "wisadd")) {
			snprintf(str, str_size, "%d", GET_WIS_ADD(mob));
		} else if (!str_cmp(field, "realwis")) {
			snprintf(str, str_size, "%d", GetRealWis(mob));
		} else if (!str_cmp(field, "dex")) {
			snprintf(str, str_size, "%d", mob->get_dex());
		} else if (!str_cmp(field, "dexadd")) {
			snprintf(str, str_size, "%d", mob->get_dex_add());
		} else if (!str_cmp(field, "realdex")) {
			snprintf(str, str_size, "%d", GetRealDex(mob));
		} else if (!str_cmp(field, "con")) {
			snprintf(str, str_size, "%d", mob->get_con());
		} else if (!str_cmp(field, "conadd")) {
			snprintf(str, str_size, "%d", GET_CON_ADD(mob));
		} else if (!str_cmp(field, "realcon")) {
			snprintf(str, str_size, "%d", GetRealCon(mob));
		} else if (!str_cmp(field, "cha")) {
			snprintf(str, str_size, "%d", mob->get_cha());
		} else if (!str_cmp(field, "chaadd")) {
			snprintf(str, str_size, "%d", GET_CHA_ADD(mob));
		} else if (!str_cmp(field, "realcha")) {
			snprintf(str, str_size, "%d", GetRealCha(mob));
		} else if (!str_cmp(field, "size")) {
			snprintf(str, str_size, "%d", GET_SIZE(mob));
		} else if (!str_cmp(field, "will")) {
			snprintf(str, str_size, "%d", CalcSaving(mob, mob, ESaving::kWill, 0));
		} else if (!str_cmp(field, "reflex")) {
			snprintf(str, str_size, "%d", CalcSaving(mob, mob, ESaving::kReflex, 0));
		} else if (!str_cmp(field, "stability")) {
			snprintf(str, str_size, "%d", CalcSaving(mob, mob, ESaving::kStability, 0));
		} else if (!str_cmp(field, "critical")) {
			snprintf(str, str_size, "%d", CalcSaving(mob, mob, ESaving::kCritical, 0));
		} else if (!str_cmp(field, "sizeadd")) {
			if (*subfield)
				GET_SIZE_ADD(mob) =
					(sbyte) std::max(long(1), gm_char_field(mob, field, subfield, (long) GET_SIZE_ADD(mob)));
				else
				snprintf(str, str_size, "%d", GET_SIZE_ADD(mob));
		} else if (!str_cmp(field, "realsize")) {
			snprintf(str, str_size, "%d", GET_REAL_SIZE(mob));
		} else if (!str_cmp(field, "room")) {
			if (!*subfield) {
				int n = find_room_uid(world[mob->in_room]->vnum);
				if (n >= 0)
				snprintf(str, str_size, "%c%d", UID_ROOM, n);
			}
			else {
				int p = atoi(subfield);
				if (p > 0){
					RemoveCharFromRoom(mob);
					PlaceCharToRoom(mob, GetRoomRnum(p));
				}
			}
		} else if (!str_cmp(field, "riding")) {
			if (mount::HasHorse(mob, false)) {
				snprintf(str, str_size, "%c%ld", uid_type, (mount::GetHorse(mob))->get_uid());
			}
		} else if (!str_cmp(field, "riddenby")) {
			if (mount::IsHorse(mob) && mount::IsOnHorse(mob->get_master())
				&& ((mount::GetHorse(mob->get_master()))->get_uid() == mob->get_uid())) {
				snprintf(str, str_size, "%c%ld", UID_CHAR, (mob->get_master())->get_uid());
			}
		} else if (!str_cmp(field, "realroom")) {
			snprintf(str, str_size, "%d", world[mob->in_room]->vnum);
		} else if (!str_cmp(field, "loadroom")) {
			if (!mob->IsNpc()) {
				if (!*subfield)
					snprintf(str, str_size, "%d", GET_LOADROOM(mob));
				else {
					int pos = atoi(subfield);
					if (GetRoomRnum(pos) != kNowhere) {
						GET_LOADROOM(mob) = pos;
						mob->save_char();
						return;
					} else {
						trig_log(trig, "ошибка в параметрах loadroom");
						return;
					}
				}
			}
		} else if (!str_cmp(field, "maxskill")) {
			const auto skill_id = FixNameAndFindSkillId(subfield);
			if (MUD::Skill(skill_id).IsAvailable()) {
				snprintf(str, str_size, "%d", CalcSkillHardCap(mob, skill_id));
			} else {
				snprintf(str, str_size, "0");
			}
		} else if (!str_cmp(field, "maxremortskill")) {
				snprintf(str, str_size, "%d", CalcSkillRemortCap(mob));
		} else if (!str_cmp(field, "skill")) {
			snprintf(str, str_size, "%s", skill_percent(trig, mob, subfield));
		} else if (!str_cmp(field, "feat")) {
			if (feat_owner(trig, mob, subfield)) {
				snprintf(str, str_size, "1");
			} else {
				snprintf(str, str_size, "0");
			}
		} else if (!str_cmp(field, "spellcount"))
			snprintf(str, str_size, "%s", spell_count(trig, mob, subfield));
		else if (!str_cmp(field, "spelltype"))
			snprintf(str, str_size, "%s", spell_knowledge(trig, mob, subfield));
		else
			char_handled = false;
		// Continue char field dispatch (split for MSVC C1061)
		if (!char_handled) {
			const bool service = !str_cmp(field, "service");
			if (service)
			{
				const bool accepted = type == MOB_TRIGGER && subfield
					&& msdp::AnnounceService(mob, static_cast<CharData*>(go), subfield);
				snprintf(str, str_size, "%d", accepted);
				return;
			}
			const bool journal_field = !str_cmp(field, "journal");
			if (journal_field)
			{
				const bool accepted = subfield && journal::Apply(mob, subfield);
				snprintf(str, str_size, "%d", accepted);
				return;
			}
			if (!str_cmp(field, "quested")) {
				if (*subfield && (num = atoi(subfield)) > 0) {
					if (mob->quested_get(num))
						snprintf(str, str_size, "1");
					else
						snprintf(str, str_size, "0");
				}
			} else if (!str_cmp(field, "getquest")) {
				if (*subfield && (num = atoi(subfield)) > 0) {
					snprintf(str, str_size, "%s", (mob->quested_get_text(num)).c_str());
				}
			} else if (!str_cmp(field, "setquest")) {
				if (*subfield) {
					subfield = one_argument(subfield, tmp);
					skip_spaces(&subfield);
					if ((num = atoi(tmp)) > 0) {
						mob->quested_add(mob, num, subfield);
					}
				}
			} else if (!str_cmp(field, "alliance")) {
				if (*subfield) {
					subfield = one_argument(subfield, tmp);
					if (ClanSystem::is_alliance(mob, tmp))
						snprintf(str, str_size, "1");
					else
						snprintf(str, str_size, "0");
				}
			} else if (!str_cmp(field, "eq")) {
				int pos = -1;
				if (a_isdigit(*subfield))
					pos = atoi(subfield);
				else if (*subfield)
					pos = find_eq_pos(mob, nullptr, subfield);
				if (!*subfield || pos < 0 || pos >= EEquipPos::kNumEquipPos)
					*str = '\0';
				else {
					if (!GET_EQ(mob, pos))
						*str = '\0';
					else
						snprintf(str, str_size, "%c%ld", UID_OBJ, GET_EQ(mob, pos)->get_uid());
				}
			} else if (!str_cmp(field, "haveobj") || !str_cmp(field, "haveobjs")) {
				int pos;
				if (a_isdigit(*subfield)) {
					pos = atoi(subfield);
					for (tmp_obj = mob->carrying; tmp_obj; tmp_obj = tmp_obj->get_next_content()) {
						if (GET_OBJ_VNUM(tmp_obj) == pos) {
							break;
						}
					}
				} else {
					tmp_obj = get_obj_in_list_vis(mob, subfield, mob->carrying);
				}

				if (tmp_obj) {
					snprintf(str, str_size, "%c%ld", UID_OBJ, tmp_obj->get_uid());
				} else {
					snprintf(str, str_size, "0");
				}
			} else if (!str_cmp(field, "varexist") || !str_cmp(field, "varexists")) {
				vd = find_var_cntx(SCRIPT(mob)->global_vars, subfield, trig->context);
				if (!vd.name.empty()) {
					snprintf(str, str_size, "1");
				} else {
					snprintf(str, str_size, "0");
				}
			} else if (!str_cmp(field, "nextinroom")) {
				CharData *next = nullptr;
				const auto room = world[mob->in_room];

				auto people_i = std::find(room->people.begin(), room->people.end(), mob);

				if (people_i != room->people.end()) {
					++people_i;
					people_i = std::find_if(people_i, room->people.end(), [](const CharData *ch) { return !GET_INVIS_LEV(ch); });

					if (people_i != room->people.end()) {
						next = *people_i;
					}
				}

				if (next) {
					snprintf(str, str_size, "%c%ld", UID_CHAR, next->get_uid());
				} else {
					*str = '\0';
				}
			} else if (!str_cmp(field, "position")) {
				if (!*subfield) {
					snprintf(str, str_size, "%d", static_cast<int>(mob->GetPosition()));
				} else {
					auto pos = std::clamp(static_cast<EPosition>(atoi(subfield)), EPosition::kPerish, --EPosition::kLast);
					if (!privilege::IsImmortal(mob)) {
						if (mount::IsOnHorse(mob)) {
							mount::Dismount(mob);
						}
						mob->SetPosition(pos);
					}
				}
			} else if (!str_cmp(field, "wait") || !str_cmp(field, "lag")) {
				int pos;

				if (!*subfield || (pos = atoi(subfield)) <= 0) {
					snprintf(str, str_size, "%d", mob->get_wait());
				} else if (!privilege::IsImmortal(mob)) {
					char tmp;
					if (sscanf(subfield, "%d %c", &pos, &tmp) == 2) {
						if (tmp == 'p') {
							SetWaitState(mob, pos);
						}
					}
					else {
						SetBattleLag(mob, pos);
					}
				}
			} else if (!str_cmp(field, "applyvalue")) {
				int sum  = 0;
				// Сверяем по словам, как dgaffect после issue #4113. Имена в apply_types
				// многословные ("*множитель опыта"), а триггеры пишут их через точку:
				// посимвольный IsAbbr спотыкался на первом же разделителе, подстановка уходила
				// пустой, и условие вроде "> 2" молча оказывалось ложным.
				const int num = search_block_by_words(subfield, apply_types);
				if (num < 0) {
					trig_log(trig, fmt::format("Не найден апплай '{}' в списке ApplyTypes", subfield));
					return;
				}
				if (!mob->affected.empty()) {
					for (const auto &aff : mob->affected) {
						if (aff->location == num){
							sum += aff->modifier;
						}
					}
				}
				snprintf(str, str_size, "%d", sum);
			} else if (!str_cmp(field, "affect")) {
				EAffect aff_id = EAffect::kUndefined;
				const char *aff_name = subfield;
				const bool aff_rem = (*aff_name == '-');
				const bool aff_add = (*aff_name == '+');
				if (aff_rem || aff_add) { ++aff_name; }
				if (*aff_name && affects::FindByShortDesc(aff_name, aff_id)) {
					auto &aff_flags = mob->char_specials.saved.affected_by;
					if (aff_rem) { aff_flags.unset(aff_id); *str = '\0'; }
					else if (aff_add) { aff_flags.set(aff_id); *str = '\0'; }
					else { strcpy(str, aff_flags.get(aff_id) ? "1" : "0"); }
				}
				//подозреваю что никто из билдеров даже не вкурсе насчет всего функционала этого affect
				//к тому же аффекты в том списке не все кличи например никак там не отображаются
			} else if (!str_cmp(field, "affectedby")) {
				char *p = strchr(subfield, ',');
				// issue.affect-migration: an applied affect is disconnected from the cause that triggered
				// it, so "affectedby" tests for a specific AFFECT TYPE, not the casting spell. Builders
				// pass the affect's Russian short name (e.g. "мантия теней", "волшебный.щит") -- dots and
				// underscores read as spaces, mirroring the old FixName -- or its enum text-id (kPoisoned).
				auto resolve_affect = [](const char *name, EAffect &out) -> bool {
					std::string fixed(name ? name : "");
					for (auto &c : fixed) { if (c == '.' || c == '_') { c = ' '; } }
					if (affects::FindByShortDesc(fixed, out)) { return true; }
					try { out = ITEM_BY_NAME<EAffect>(fixed); return true; }
					catch (const std::out_of_range &) { return false; }
				};
				if (!p) {
					EAffect aff_id;
					if (!resolve_affect(subfield, aff_id)) {
						trig_log(trig, fmt::format("Не найден аффект {} в списке AffectedBy", subfield));
						return;
					}
					for (const auto &affect : mob->affected) {
						if (affect->affect_type == aff_id) {
							snprintf(str, str_size, "1");
							return;
						}
					}
					snprintf(str, str_size, "0");
				} else {
					int num;
					*(p++) = '\0';
					EAffect aff_id;
					if (!resolve_affect(subfield, aff_id)) {
						trig_log(trig, fmt::format("Не найден аффект {} в списке AffectedBy", subfield));
						return;
					}
					// по словам, а не точным str_cmp: см. applyvalue выше
					num = search_block_by_words(p, apply_types);
					if (num < 0) {
						trig_log(trig, fmt::format("Не найден апплай '{}' в списке AffectedBy", p));
						return;
					}
					for (const auto &affect : mob->affected) {
						if (affect->affect_type == aff_id && affect->location == num) {
							snprintf(str, str_size, "%d", affect->modifier);
							return;
						}
					}
					snprintf(str, str_size, "0");
				}
			} else if (!str_cmp(field, "mobflag")) {
				if (mob->IsNpc()) {
	//				mudlog(fmt::format("mob flag {}", subfield));
					bool val = mob->char_specials.saved.mob_flags.gm_flag(subfield, action_bits, str);
					if (!val) {
						trig_log(trig, fmt::format("mobflag: неправильный параметр в скобках - ({})", subfield));
						return;
					}
				}
			} else if (!str_cmp(field, "npcflag")) {
				if (mob->IsNpc()) {
	//				mudlog(fmt::format("npc flag {}", subfield));
					bool val = mob->mob_specials.npc_flags.gm_flag(subfield, function_bits, str);
					if (!val) {
						trig_log(trig, fmt::format("npcflag: неправильный параметр в скобках - ({})", subfield));
						return;
					}
				}
			} else if (!str_cmp(field, "role")) {
				std::string out;
				if (mob->get_role_bits().any()) {
					print_bitset(mob->get_role_bits(), npc_role_types, " ", out);
					snprintf(str, str_size, "%s", out.c_str());
				}
			} else if (!str_cmp(field, "leader")) {
				if (subfield && *subfield) {
					// %actor.leader(UID)% -- установить следование за указанным
					// персонажем (по UID или имени), как делает команда follow (#3398).
					CharData *new_leader = get_char(subfield);
					if (new_leader && new_leader != mob && !follow::CircleFollow(mob, new_leader)) {
						if (mob->has_master()) {
							follow::StopFollower(mob, follow::kSfEmpty);
						}
						group::RemoveGroupFlags(mob);
						for (auto *f : mob->followers) {
							group::RemoveGroupFlags(f);
						}
						follow::AddFollower(new_leader, mob);
						// возвращаем UID нового лидера (если следование удалось установить)
						if (mob->get_master() == new_leader) {
							snprintf(str, str_size, "%c%ld", uid_type, new_leader->get_uid());
						}
					}
				} else if (mob->has_master()) {
					snprintf(str, str_size, "%c%ld", uid_type, (mob->get_master())->get_uid());
				}
			} else if (!str_cmp(field, "group")) {
				CharData *l;
				if (!AFF_FLAGGED(mob, EAffect::kGroup)) {
					return;
				}
				l = mob->get_master();
				if (!l) {
					l = mob;
				}
				// l - лидер группы
				size_t s_len = strlen(str);
				snprintf(str + s_len, str_size - s_len, "%c%ld ", uid_type, l->get_uid());
				for (auto *f : l->followers) {
					if (!AFF_FLAGGED(f, EAffect::kGroup)) {
						continue;
					}
					s_len = strlen(str);
					snprintf(str + s_len, str_size - s_len, "%c%ld ", uid_type, f->get_uid());
				}
			} else if (!str_cmp(field, "attackers")) {
				size_t str_length = strlen(str);
				for (auto it : combat_list) {
					if (it.deleted)
						continue;
					if (it.ch->GetEnemy() != mob) {
						continue;
					}
					int n = snprintf(tmp, kMaxTrglineLength, "%c%ld ", UID_CHAR, it.ch->get_uid());
					if (str_length + n < kMaxTrglineLength) // not counting the terminating null character
					{
						strncpy(str + str_length, tmp, str_size - str_length - 1);
						str_length += n;
					} else {
						break; // too many attackers
					}
				}
			} else if (!str_cmp(field, "people")) {
				//const auto first_char = world[mob->in_room]->first_character();
				const auto room = world[mob->in_room]->people;
				const auto first_char = std::find_if(room.begin(), room.end(), [](CharData *ch) {
					return !GET_INVIS_LEV(ch);
				});

				if (first_char != room.end()) {
					snprintf(str, str_size, "%c%ld", UID_CHAR, (*first_char)->get_uid());
				} else {
					*str = '\0';
				}
			}
			else if (!str_cmp(field, "objs")) {
				size_t str_length = strlen(str);
				for (tmp_obj = mob->carrying; tmp_obj; tmp_obj = tmp_obj->get_next_content()) {
					int n = snprintf(tmp, kMaxTrglineLength, "%c%ld ", UID_OBJ, tmp_obj->get_uid());
					if (str_length + n < kMaxTrglineLength) // not counting the terminating null character
					{
						strncpy(str + str_length, tmp, str_size - str_length - 1);
						str_length += n;
					} else {
						break; // too many carying objects
					}
				}
			}
			else if (!str_cmp(field, "char")
				|| !str_cmp(field, "pc")
				|| !str_cmp(field, "npc")
				|| !str_cmp(field, "all")) {
				int inroom;

				// Составление списка (для mob)
				inroom = mob->in_room;
				if (inroom == kNowhere) {
					trig_log(trig, "mob-построитель списка в kNowhere");
					return;
				}

				size_t str_length = strlen(str);
				for (const auto rndm : world[inroom]->people) {
					if ((mob == rndm)
						|| GET_INVIS_LEV(rndm)) {
						continue;
					}

					if ((*field == 'a')
						|| (!rndm->IsNpc()
							&& *field != 'n'
							&& rndm->desc)
						|| (rndm->IsNpc()
							&& IS_CHARMED(rndm)
							&& *field == 'c')
						|| (rndm->IsNpc()
							&& !IS_CHARMED(rndm)
							&& *field == 'n')) {
						int n = snprintf(tmp, kMaxTrglineLength, "%c%ld ", UID_CHAR, rndm->get_uid());
						if (str_length + n < kMaxTrglineLength) // not counting the terminating null character
						{
							strncpy(str + str_length, tmp, str_size - str_length - 1);
							str_length += n;
						} else {
							break; // too many characters
						}
					}
				}

				return;
			} else if (!str_cmp(field, "isnoob")) {
				snprintf(str, str_size, Noob::is_noob(mob) ? "1" : "0");
			} else if (!str_cmp(field, "nooboutfit")) {
				std::string vnum_str = Noob::print_start_outfit(mob);
				snprintf(str, kMaxTrglineLength, "%s", vnum_str.c_str());
			} else {
				vd = find_var_cntx(SCRIPT(mob)->global_vars, field, trig->context);
				if (!vd.name.empty()) {
					snprintf(str, str_size, "%s", vd.value.c_str());
				}
				else {
					trig_log(trig, fmt::format("unknown char field: '{}'", field));
				}
			}
		} // if (!char_handled)
	} else if (obj) {
		if (text_processed(field, subfield, vd, str, str_size)) {
			return;
		} 
		if (!str_cmp(field, "global")) {
			char *p = strchr(subfield, ',');
			if (p) {
				*p++ = '\0';
				utils::Trim(p);
				add_var_cntx(obj->get_script()->global_vars, subfield, p, trig->context);
			} else {
				vd = find_var_cntx(obj->get_script()->global_vars, subfield, trig->context);
				if (!vd.name.empty()) {
					snprintf(str, str_size, "%s", vd.value.c_str());
				}
			}
		} else if (!str_cmp(field, "iname")) {
			if (!obj->get_PName(grammar::ECase::kNom).empty()) {
				snprintf(str, str_size, "%s", obj->get_PName(grammar::ECase::kNom).c_str());
			} else {
				snprintf(str, str_size, "%s", obj->get_aliases().c_str());
			}
		} else if (!str_cmp(field, "rname")) {
			if (!obj->get_PName(grammar::ECase::kGen).empty()) {
				snprintf(str, str_size, "%s", obj->get_PName(grammar::ECase::kGen).c_str());
			} else {
				snprintf(str, str_size, "%s", obj->get_aliases().c_str());
			}
		} else if (!str_cmp(field, "dname")) {
			if (!obj->get_PName(grammar::ECase::kDat).empty()) {
				snprintf(str, str_size, "%s", obj->get_PName(grammar::ECase::kDat).c_str());
			} else {
				snprintf(str, str_size, "%s", obj->get_aliases().c_str());
			}
		} else if (!str_cmp(field, "vname")) {
			if (!obj->get_PName(grammar::ECase::kAcc).empty()) {
				snprintf(str, str_size, "%s", obj->get_PName(grammar::ECase::kAcc).c_str());
			} else {
				snprintf(str, str_size, "%s", obj->get_aliases().c_str());
			}
		} else if (!str_cmp(field, "tname")) {
			if (!obj->get_PName(grammar::ECase::kIns).empty()) {
				snprintf(str, str_size, "%s", obj->get_PName(grammar::ECase::kIns).c_str());
			} else {
				snprintf(str, str_size, "%s", obj->get_aliases().c_str());
			}
		} else if (!str_cmp(field, "pname")) {
			if (!obj->get_PName(grammar::ECase::kPre).empty()) {
				snprintf(str, str_size, "%s", obj->get_PName(grammar::ECase::kPre).c_str());
			} else {
				snprintf(str, str_size, "%s", obj->get_aliases().c_str());
			}
		} else if (!str_cmp(field, "name")) {
			snprintf(str, str_size, "%s", obj->get_aliases().c_str());
		} else if (!str_cmp(field, "alias")) {
			// Вещь, названная так, чтобы ее можно было подставить аргументом в команду.
			// %object.name% для этого не годится: там весь список алиасов, а команды
			// разбирают аргументы по словам -- "дать %object.name% %actor%" на вещи
			// "шкура волка" уходит как "дать шкура волка <uid>", и получателем
			// оказывается слово "волка".
			// Отдаем первое слово, а если их несколько -- первые два через точку:
			// isname понимает такой запрос ("шкура.волка" находит "шкура волка"), а
			// get_number нечисловую часть до точки не трогает. Двух слов хватает,
			// чтобы отличить "шкура волка" от "шкура медведя", и они остаются одним
			// аргументом команды.
			std::istringstream is(obj->get_aliases());
			std::string first;
			std::string second;
			is >> first;
			is >> second;
			if (second.empty()) {
				snprintf(str, str_size, "%s", first.c_str());
			} else {
				snprintf(str, str_size, "%s.%s", first.c_str(), second.c_str());
			}
		} else if (!str_cmp(field, "id")) {
			snprintf(str, str_size, "%c%ld", UID_OBJ, obj->get_uid());
		} else if (!str_cmp(field, "unique")) {
			if (!obj->get_unique_id()) {
				InitUid(obj);
			}
			snprintf(str, str_size, "%ld", obj->get_unique_id());
		} else if (!str_cmp(field, "shortdesc")) {
			snprintf(str, str_size, "%s", obj->get_short_description().c_str());
		} else if (!str_cmp(field, "vnum")) {
			snprintf(str, str_size, "%d", GET_OBJ_VNUM(obj));
		} else if (!str_cmp(field, "type")) {
			snprintf(str, str_size, "%d", (int) obj->get_type());
		} else if (!str_cmp(field, "CanBeSeen")) {
			// В отличие от CAN_SEE_OBJ, не считаем предмет автоматически видимым
			// только потому, что персонаж его держит/носит: иначе слепой всегда
			// "видит" предмет в инвентаре. Проверяем слепоту/невидимость/темноту
			// напрямую (как MORT_CAN_SEE_OBJ). Освещение берём по комнате
			// смотрящего: предмет, который он может видеть, либо у него в руках,
			// либо в его же комнате. Если смотрящий в kNowhere - он вне игрового
			// мира и видеть не может.
			CharData *viewer = *subfield ? get_char(subfield) : nullptr;
			bool seen = true;
			if (viewer && !(!viewer->IsNpc() && viewer->IsFlagged(EPrf::kHolylight))) {
				seen = viewer->in_room != kNowhere
					&& INVIS_OK_OBJ(viewer, obj)
					&& !AFF_FLAGGED(viewer, EAffect::kBlind)
					&& (!is_dark(viewer->in_room)
						|| obj->has_flag(EObjFlag::kGlow)
						|| sight::CanSeeInDark(viewer)
						|| CanUseFeat(viewer, EFeat::kDarkReading));
			}
			snprintf(str, str_size, seen ? "1" : "0");
		} else if (!str_cmp(field, "timer")) {
			snprintf(str, str_size, "%d", obj->get_timer());
		} else if (!str_cmp(field, "objmax")) {
			snprintf(str, str_size, "%d", obj->get_maximum_durability());
		} else if (!str_cmp(field, "objcur")) {
			if (*subfield) {
				skip_spaces(&subfield);
				obj->set_current_durability(atoi(subfield));
			} else {
				snprintf(str, str_size, "%d", obj->get_current_durability());
			}
		} else if (!str_cmp(field, "cost")) {
			if (*subfield) {
				skip_spaces(&subfield);
				obj->set_cost(atoi(subfield));
			} else {
				snprintf(str, str_size, "%d", obj->get_cost());
			}
		} else if (!str_cmp(field, "value")) {
			// issue #4489: %obj.value(KEY)% -- a named value of the object. A key its type carries reads as
			// its value, 0 when the object has none (as the engine reads it); a key the type does not carry
			// reads as empty.
			skip_spaces(&subfield);
			const auto key = obj_values::KeyFromName(subfield);
			if (!key) {
				trig_log(trig, fmt::format("value: неизвестный ключ '{}'", subfield));
			} else if (obj_values::IsAllowedKey(obj->get_type(), *key)) {
				snprintf(str, str_size, "%d", obj->GetValue(*key));
			}
		} else if (!str_cmp(field, "setvalue")) {
			// issue #4489: %obj.setvalue(KEY n)% -- sets a named value. 0 removes it (a missing key reads 0).
			char key_name[kMaxInputLength];
			char number[kMaxInputLength];
			two_arguments(subfield, key_name, number);
			const auto key = obj_values::KeyFromName(key_name);
			const char *digits = number + (*number == '-' ? 1 : 0);    // values may be negative (-1: none)
			if (!key || !*digits || !is_number(digits)) {
				trig_log(trig, fmt::format("setvalue: нужно 'КЛЮЧ число', сейчас '{}'", subfield));
			} else if (!obj_values::IsAllowedKey(obj->get_type(), *key)) {
				trig_log(trig, fmt::format("setvalue: у предмета типа {} нет ключа {}",
					NAME_BY_ITEM<EObjType>(obj->get_type()), obj_values::KeyName(*key)));
			} else if (const int value = atoi(number); value != 0) {
				obj->SetValue(*key, value);
			} else {
				obj->RemoveValue(*key);
			}
		} else if (!str_cmp(field, "SavedInfo")) {
			if (*subfield) {
				skip_spaces(&subfield);
				obj->set_dgscript_field(subfield);
			} else {
				snprintf(str, str_size, "%s", obj->get_dgscript_field().c_str());
			}
		} else if (!str_cmp(field, "loadvar")) {
			if (*subfield) {
				std::vector<std::string> saved_info;
				std::string value;
				std::string name;

				if (!obj->get_dgscript_field().empty()) {
					saved_info = utils::Split(obj->get_dgscript_field(), '#');
				} else {
					trig_log(trig, "Нет сохраненных переменных");
				}
				for (auto &it : saved_info) {
					name = utils::ExtractFirstArgument(it, value);
					if (name.empty() || value.empty()) {
						trig_log(trig, fmt::format("Кривая переменная (нужно 'value text') сейчас '{}'", it));
						continue;
					}
					if (!str_cmp(subfield, name)) {
						add_var_cntx(trig->var_list, name.c_str(), value.c_str(), 0);
						break;
					}
				}
			} else {
				trig_log(trig, "Нет аргумента в команде LoadVar");
			}
		} else if (!str_cmp(field, "savevar")) {
			if (*subfield) {
				TriggerVar vd_tmp;
				std::vector<std::string> saved_info;
				std::stringstream out;
				std::string name;
				std::string value;

				if (trig) {
					vd_tmp = find_var_cntx(trig->var_list, subfield, 0);
					if (vd_tmp.name.empty())
						vd_tmp = find_var_cntx(sc->global_vars, subfield, trig->context);
					if (vd_tmp.name.empty())
						vd = find_var_cntx(worlds_vars, subfield, trig->context);
				}
				if (vd_tmp.name.empty()) {
					trig_log(trig, fmt::format("Не найдена переменная {}", subfield));
					return;
				}
				if (!obj->get_dgscript_field().empty()) {
					saved_info = utils::Split(obj->get_dgscript_field(), '#');
				}
				bool found = false;
				for (auto &it : saved_info) {
					name = utils::ExtractFirstArgument(it, value);
					if (name.empty() || value.empty()) {
						trig_log(trig, fmt::format("Кривая переменная (нужно 'value text') сейчас '{}'", it));
						continue;
					}
					if (vd_tmp.name == name) {
						it = vd_tmp.name + " " + vd_tmp.value;
						found = true;
					}
				}
				if (!found) {
					out << vd_tmp.name  << " " << vd_tmp.value << "#";
				}
				for (auto it : saved_info) {
					out << it << "#";
				}
				if (out.str().size() > kMaxInputLength) {
					trig_log(trig, fmt::format("Список переменных переполнен, сократите на {} символов", out.str().size() - kMaxInputLength));
				} else
					obj->set_dgscript_field(out.str());
			} else {
				trig_log(trig, "Нет аргумента в команде SaveVar");
			}
		} else if (!str_cmp(field, "maker")) {
			snprintf(str, str_size, "%d", obj->get_crafter_uid());
		} else if (!str_cmp(field, "effect")) {
			obj->gm_extra_flag(subfield, extra_bits, str);
		} else if (!str_cmp(field, "affect")) {
			obj->gm_affect_flag(subfield, equipment_affects, str);
		} else if (!str_cmp(field, "apply")) {
			char *p = strchr(subfield, ',');
			if (p) {
				*p++ = '\0';
			}
			int i;
			// по словам, а не точным str_cmp: см. applyvalue выше
			const int num = search_block_by_words(subfield, apply_types);
			if (num < 0) {
				trig_log(trig, fmt::format("Не найден апплай '{}' в списке apply_types", subfield));
				return;
			}
			if (!p) {
				for (i = 0; i < kMaxObjAffect; i++) {
					if (obj->get_affected(i).modifier) {
						if (obj->get_affected(i).location == num) {
							snprintf(str, str_size, "%d", obj->get_affected(i).modifier);
							return;
						}
					}
				}
			} else {
				for (i = 0; i < kMaxObjAffect; i++) {
					if (obj->get_affected(i).modifier) {
						obj->set_affected_location(i, static_cast<EApply>(num));
						obj->set_affected_modifier(i, atoi(p));
					}
				}
			}
		} else if (!str_cmp(field, "skill")) {
			char *p = strchr(subfield, ',');
			if (p) {
				*p = '\0';
			}
			if (!*subfield) {
				// %obj.skill% без параметра -- умение оружия (в oedit это «Выберите умение»).
				// Для прочих типов предметов spec_param значит другое, поэтому возвращаем пусто.
				if (obj->get_type() == EObjType::kWeapon) {
					snprintf(str, str_size, "%d", obj->get_spec_param());
				} else {
					*str = '\0';
				}
				return;
			}
			ESkill skill_id;

			for (skill_id = ESkill::kFirst; skill_id < ESkill::kLast; ++skill_id) {
				if (MUD::Skills().IsInvalid(skill_id))
					continue;
				if (!str_cmp(MUD::Skill(skill_id).GetName(), subfield))
					break;
			}
			if (skill_id == ESkill::kLast) {
				trig_log(trig, fmt::format("Не найдено умение '{}'", subfield));
				return;
			}
			if (!p) {
				if (obj->has_skills()) {
					snprintf(str, str_size, "%d", obj->get_skill(skill_id));
				}
			} else {
				p++;
				obj->set_skill(skill_id, atoi(p));
			}
		} else if (!str_cmp(field, "carriedby")) {
			if (obj->get_carried_by()) {
				snprintf(str, str_size, "%c%ld", UID_CHAR, (obj->get_carried_by())->get_uid());
			} else {
				*str = '\0';
			}
		} else if (!str_cmp(field, "wornby")) {
			if (obj->get_worn_by()) {
				snprintf(str, str_size, "%c%ld", UID_CHAR, (obj->get_worn_by())->get_uid());
			} else {
				*str = '\0';
			}
		} else if (!str_cmp(field, "g"))
			snprintf(str, str_size, "%s", grammar::ObjSexEnding((obj)->get_sex(), 1));
		else if (!str_cmp(field, "q"))
			snprintf(str, str_size, "%s", grammar::ObjSexEnding((obj)->get_sex(), 4));
		else if (!str_cmp(field, "u"))
			snprintf(str, str_size, "%s", grammar::ObjSexEnding((obj)->get_sex(), 2));
		else if (!str_cmp(field, "w"))
			snprintf(str, str_size, "%s", grammar::ObjSexEnding((obj)->get_sex(), 3));
		else if (!str_cmp(field, "y"))
			snprintf(str, str_size, "%s", grammar::ObjSexEnding((obj)->get_sex(), 5));
		else if (!str_cmp(field, "a"))
			snprintf(str, str_size, "%s", grammar::ObjSexEnding((obj)->get_sex(), 6));
		else if (!str_cmp(field, "h"))                                   // issue.mag-points
			snprintf(str, str_size, "%s", grammar::InstrEnding((obj)->get_sex()));
		else if (!str_cmp(field, "sex"))
			snprintf(str, str_size, "%d", (int) GET_OBJ_SEX(obj));
		else if (!str_cmp(field, "room")) {
			if (obj->get_carried_by()) {
				snprintf(str, str_size, "%d", world[obj->get_carried_by()->in_room]->vnum);
			} else if (obj->get_worn_by()) {
				snprintf(str, str_size, "%d", world[obj->get_worn_by()->in_room]->vnum);
			} else if (obj->get_in_room() != kNowhere) {
				snprintf(str, str_size, "%d", world[obj->get_in_room()]->vnum);
			} else {
				*str = '\0';
			}
		}
		// issue #3732: положить предмет в комнату одним движением, откуда бы он ни лежал --
		// из комнаты, из рук, из контейнера, из экипировки. То же самое умеет object.put, но он
		// требует UID приемника, а это лишнее знание для билдера: здесь достаточно номера комнаты,
		// хотя UID тоже принимается. Предмет переносится сам, со своим таймером, меткой владельца
		// и зачарованиями -- в отличие от связки oload + opurge, которая создает новый экземпляр
		// с прототипа. Возвращает 1 при успехе и 0 при неудаче.
		else if (!str_cmp(field, "placetoroom")) {
			snprintf(str, str_size, "0");
			RoomRnum room_to_place = kNowhere;
			if (*subfield == UID_ROOM) {
				RoomData *room_by_uid = find_room(atoi(subfield + 1));
				if (room_by_uid && room_by_uid->vnum != kNowhere) {
					room_to_place = GetRoomRnum(room_by_uid->vnum);
				}
			} else {
				const auto vnum = atoi(subfield);
				if (vnum > 0) {
					room_to_place = GetRoomRnum(vnum);
				}
			}
			if (room_to_place == kNowhere) {
				trig_log(trig, "object.placetoroom: недопустимая комната");
				return;
			}
			if (!RemoveObjFromAnywhere(obj)) {
				trig_log(trig, "object.placetoroom: не удалось извлечь предмет");
				return;
			}
			PlaceObjToRoom(obj, room_to_place);
			snprintf(str, str_size, "1");
		}
		else if (!str_cmp(field, "put")) {
			ObjData *obj_to = nullptr;
			CharData *char_to = nullptr;
			RoomData *room_to = nullptr;
			if (!((*subfield == UID_CHAR) || (*subfield == UID_CHAR_ALL) || (*subfield == UID_OBJ) || (*subfield == UID_ROOM))) {
				trig_log(trig, "object.put: недопустимый аргумент, необходимо указать UID");
				return;
			}
			if (*subfield == UID_OBJ) {
				obj_to = world_objects.find_by_uid(atoi(subfield + 1)).get();
				if (!(obj_to
					&& obj_to->get_type() == EObjType::kContainer)) {
					trig_log(trig, "object.put: объект-приемник не найден или не является контейнером");
					return;
				}
			}
			if ((*subfield == UID_CHAR) || (*subfield == UID_CHAR_ALL)) {
				char_to = find_char(atoi(subfield + 1));
				if (!char_to) {
					trig_log(trig, "object.put: субъект-приемник не найден");
					return;
				}
			}
			if (*subfield == UID_ROOM) {
				room_to = find_room(atoi(subfield + 1));
				if (!(room_to && (room_to->vnum != kNowhere))) {
					trig_log(trig, "object.put: недопустимая комната для размещения объекта");
					return;
				}
			}
			//found something to put our object
			//let's make it nobody's!
			if (!RemoveObjFromAnywhere(obj)) {
				trig_log(trig, "object.put: не удалось извлечь объект");
				return;
			}
			//finally, put it to destination
			if (char_to) {
				if (CanTakeObj(char_to, obj)) {
					PlaceObjToInventory(obj, char_to);
				} else {
					act("Вы не смогли удержать и выбросили $o3 на землю.", false, char_to, obj, nullptr, kToChar);
					act("$n не удержал$g $o3 и уронил$g на землю.", false, char_to, obj, nullptr, kToRoom);
					PlaceObjToRoom(obj, char_to->in_room);
				}
			} else if (obj_to)
				PlaceObjIntoObj(obj, obj_to);
			else if (room_to)
				PlaceObjToRoom(obj, GetRoomRnum(room_to->vnum));
			else {
				trig_log(trig, fmt::format("object.put: ATTENTION! за время подготовки объекта >{}< к передаче "
										   "перестал существовать адресат. Объект сейчас в kNowhere",
										   obj->get_short_description()));
				return;
			}
		}
		else if (!str_cmp(field, "char") ||
			!str_cmp(field, "pc") || !str_cmp(field, "npc") || !str_cmp(field, "all")) {
			int inroom;

			// Составление списка (для obj)
			inroom = obj_room(obj);
			if (inroom == kNowhere) {
				trig_log(trig, "obj-построитель списка в kNowhere");
				return;
			}

			size_t str_length = strlen(str);
			for (const auto rndm : world[inroom]->people) {
				if (GET_INVIS_LEV(rndm))
					continue;

				if ((*field == 'a')
					|| (!rndm->IsNpc()
						&& *field != 'n')
					|| (rndm->IsNpc()
						&& IS_CHARMED(rndm)
						&& *field == 'c')
					|| (rndm->IsNpc()
						&& !IS_CHARMED(rndm)
						&& *field == 'n')) {
					int n = snprintf(tmp, kMaxTrglineLength, "%c%ld ", UID_CHAR, rndm->get_uid());
					if (str_length + n < kMaxTrglineLength) // not counting the terminating null character
					{
						strncpy(str + str_length, tmp, str_size - str_length - 1);
						str_length += n;
					} else {
						break; // too many characters
					}
				}
			}

			return;
		} else if (!str_cmp(field, "owner")) {
			if (*subfield) {
				skip_spaces(&subfield);
				int num = atoi(subfield);
				// Убрал пока проверку. По идее 0 -- отсутствие владельца.
				// Понадобилась возможность обнулить владельца из трига.
				obj->set_owner(num);
			} else {
				snprintf(str, str_size, "%d", obj->get_owner());
			}
		} else if (!str_cmp(field, "varexists")) {
			auto vd = find_var_cntx(obj->get_script()->global_vars, subfield, trig->context);
			if (!vd.name.empty())
				snprintf(str, str_size, "1");
			else
				snprintf(str, str_size, "0");
		} else if (!str_cmp(field, "cost")) {
			if (*subfield && a_isdigit(*subfield)) {
				skip_spaces(&subfield);
				obj->set_cost(atoi(subfield));
			} else {
				snprintf(str, str_size, "%d", obj->get_cost());
			}
		} else if (!str_cmp(field, "rent")) {
			if (*subfield && a_isdigit(*subfield)) {
				skip_spaces(&subfield);
				obj->set_rent_off(atoi(subfield));
			} else {
				snprintf(str, str_size, "%d", obj->get_rent_off());
			}
		} else if (!str_cmp(field, "renteq")) {
			if (*subfield && a_isdigit(*subfield)) {
				skip_spaces(&subfield);
				obj->set_rent_on(atoi(subfield));
			} else {
				snprintf(str, str_size, "%d", obj->get_rent_on());
			}
		} else if (!str_cmp(field, "objs")) {
			if (obj->get_type() == EObjType::kContainer) {
				size_t str_length = strlen(str);
				for (auto temp = obj->get_contains(); temp; temp = temp->get_next_content()) {
					int n = snprintf(tmp, kMaxTrglineLength, "%c%ld ", UID_OBJ, temp->get_uid());
					if (str_length + n < kMaxTrglineLength) { // not counting the terminating null character
					strncpy(str + str_length, tmp, str_size - str_length - 1);
					str_length += n;
					} else {
						trig_log(trig, fmt::format("Предмет VNUM {} данные переполнены, далее содержимое не учитывается", GET_OBJ_VNUM(obj)));
						break; // too many carying objects
					}
				}
			} else {
				trig_log(trig, fmt::format("Предмет VNUM {} не контейнер, поля 'objs' нет.", GET_OBJ_VNUM(obj)));
			}
		} else //get global var. obj.varname
		{
			auto vd = find_var_cntx(obj->get_script()->global_vars, field, trig->context);
			if (!vd.name.empty()) {
				snprintf(str, str_size, "%s", vd.value.c_str());
			} else {
				trig_log(trig, fmt::format("Type: {}. unknown object field: '{}'", type, field));
			}
		}
	} else if (room) {
		if (text_processed(field, subfield, vd, str, str_size)) {
			return;
		}
		if (!str_cmp(field, "global")) {
			char *p = strchr(subfield, ',');
			if (p) {
				*p++ = '\0';
				std::string mstr{p};
				utils::Trim(mstr);
				add_var_cntx(room->script->global_vars, subfield, mstr.c_str(), trig->context);
			} else {
				vd = find_var_cntx(room->script->global_vars, subfield, trig->context);
				if (!vd.name.empty()) {
					snprintf(str, str_size, "%s", vd.value.c_str());
				}
			}
		} else if (!str_cmp(field, "name")) {
			if (*subfield) {
				if (room->name)
					free(room->name);
				if (native_text::char_count(subfield) > MAX_ROOM_NAME)
					subfield[native_text::char_offset(subfield, MAX_ROOM_NAME - 1)] = '\0';
				room->name = str_dup(subfield);
			} else
				snprintf(str, str_size, "%s", room->name);
		} else if (!str_cmp(field, "direction")) {
			if (*subfield) {
				for (int i = 0; i < EDirection::kMaxDirNum; i++) {
					if (!str_cmp(subfield, dirs[i])) {
						if (room->dir_option[i]) {
							snprintf(str, str_size, "%d", find_vnumum(GET_ROOM_VNUM(room->dir_option[i]->to_room())));
							break;
						}
					}
				}
			}
		} else if (!str_cmp(field, "north")) {
			if (room->dir_option[EDirection::kNorth]) {
				snprintf(str, str_size, "%d", find_vnumum(GET_ROOM_VNUM(room->dir_option[EDirection::kNorth]->to_room())));
			}
		} else if (!str_cmp(field, "east")) {
			if (room->dir_option[EDirection::kEast]) {
				snprintf(str, str_size, "%d", find_vnumum(GET_ROOM_VNUM(room->dir_option[EDirection::kEast]->to_room())));
			}
		} else if (!str_cmp(field, "south")) {
			if (room->dir_option[EDirection::kSouth]) {
				snprintf(str, str_size, "%d", find_vnumum(GET_ROOM_VNUM(room->dir_option[EDirection::kSouth]->to_room())));
			}
		} else if (!str_cmp(field, "west")) {
			if (room->dir_option[EDirection::kWest]) {
				snprintf(str, str_size, "%d", find_vnumum(GET_ROOM_VNUM(room->dir_option[EDirection::kWest]->to_room())));
			}
		} else if (!str_cmp(field, "up")) {
			if (room->dir_option[EDirection::kUp]) {
				snprintf(str, str_size, "%d", find_vnumum(GET_ROOM_VNUM(room->dir_option[EDirection::kUp]->to_room())));
			}
		} else if (!str_cmp(field, "down")) {
			if (room->dir_option[EDirection::kDown]) {
				snprintf(str, str_size, "%d", find_vnumum(GET_ROOM_VNUM(room->dir_option[EDirection::kDown]->to_room())));
			}
		} else if (!str_cmp(field, "vnum")) {
			snprintf(str, str_size, "%d", room->vnum);
		} else if (!str_cmp(field, "sectortype"))
		{
			sprinttype(room->sector_type, sector_types, str);
		} else if (!str_cmp(field, "capacity")) {
			snprintf(str, str_size, "%d", room_capacity::Limit(room));
		} else if (!str_cmp(field, "id")) {
			snprintf(str, str_size, "%c%d", UID_ROOM, find_room_uid(room->vnum));
		} else if (!str_cmp(field, "flag")) {
			room->gm_flag(subfield, room_bits, str);
		} else if (!str_cmp(field, "people")) {
			const auto first_char = room->first_character();
			if (first_char) {
				snprintf(str, str_size, "%c%ld", UID_CHAR, first_char->get_uid());
			}
		} else if (!str_cmp(field, "firstvnum")) {
			int x,y;
			GetZoneRooms(room->zone_rn, &x , &y);
			snprintf(str, str_size, "%d", world[x]->vnum);
		} else if (!str_cmp(field, "lastvnum")) {
			int x,y;
			GetZoneRooms(room->zone_rn, &x , &y);
			snprintf(str, str_size, "%d", world[y]->vnum);
		} else if (!str_cmp(field, "runestone")) {
			if (*subfield) {
				auto &stone = MUD::Runestones().FindRunestone(room->vnum);
				auto mod = atoi(subfield);
				stone.SetEnabled(mod);
				MUD::Runestones().RefreshStoneObject(stone);   // sync the physical stone's room desc
				MUD::Runestones().SaveState();                 // persist the damaged flag across reboots

				auto msg = fmt::format("Runestone in room {} toggled to {}.",
								   room->vnum, mod ? "Enabled" : "Disabled");
				trig_log(trig, msg.c_str());
			} else {
				// getter: 1 = healthy, 0 = damaged, -1 = no runestone in this room
				const auto &stone = MUD::Runestones().FindRunestone(room->vnum);
				const int state = !stone.IsAllowed() ? -1 : (stone.IsEnabled() ? 1 : 0);
				snprintf(str, str_size, "%d", state);
			}
		} else if (!str_cmp(field, "char")
			|| !str_cmp(field, "pc")
			|| !str_cmp(field, "npc")
			|| !str_cmp(field, "all")) {
			int inroom;

			// Составление списка (для room)
			inroom = GetRoomRnum(room->vnum);
			if (inroom == kNowhere) {
				trig_log(trig, "room-построитель списка в kNowhere");
				return;
			}

			size_t str_length = strlen(str);
			for (const auto rndm : world[inroom]->people) {
				if (GET_INVIS_LEV(rndm))
					continue;

				if ((*field == 'a')
					|| (!rndm->IsNpc()
						&& *field != 'n')
					|| (rndm->IsNpc()
						&& IS_CHARMED(rndm)
						&& *field == 'c')
					|| (rndm->IsNpc()
						&& !IS_CHARMED(rndm)
						&& *field == 'n')) {
					int n = snprintf(tmp, kMaxTrglineLength, "%c%ld ", UID_CHAR, rndm->get_uid());
					if (str_length + n < kMaxTrglineLength) // not counting the terminating null character
					{
						strncpy(str + str_length, tmp, str_size - str_length - 1);
						str_length += n;
					} else {
						break; // too many characters
					}
				}
			}

			return;
		} else if (!str_cmp(field, "objects")) {
			//mixaz  Выдаем список объектов в комнате
			int inroom;
			// Составление списка (для room)
			inroom = GetRoomRnum(room->vnum);
			if (inroom == kNowhere) {
				trig_log(trig, "room-построитель списка в kNowhere");
				return;
			}

			size_t str_length = strlen(str);
			for (auto obj : world[inroom]->contents) {
				int n = snprintf(tmp, kMaxTrglineLength, "%c%ld ", UID_OBJ, obj->get_uid());
				if (str_length + n < kMaxTrglineLength) // not counting the terminating null character
				{
					strncpy(str + str_length, tmp, str_size - str_length - 1);
					str_length += n;
				} else {
					break; // too many objects
				}
			}
			return;
			//mixaz - end
		} else if (!str_cmp(field, "varexists")) {
			//room.varexists<0;1>
			auto vd = find_var_cntx(SCRIPT(room)->global_vars, subfield, trig->context);
			if (!vd.name.empty())
				snprintf(str, str_size, "1");
			else
				snprintf(str, str_size, "0");
		} else //get global var. room.varname
		{
			auto vd = find_var_cntx(SCRIPT(room)->global_vars, field, trig->context);
			if (vd.name.empty()) {
				snprintf(str, str_size, "%s", vd.value.c_str());
			} else {
				trig_log(trig, fmt::format("Type: {}. unknown room field: '{}'", type, field));
			}
		}
	} else if (text_processed(field, subfield, vd, str, str_size)) {
			return;
	}
}

// Строка-одиночка вида "%цель.поле(...)%" -- это вызов поля ради его действия, а не команда.
// Такие поля ставят ожидание, переносят по комнатам, начисляют куны, грузят предметы, и
// некоторые при этом еще возвращают значение: world.loadobj отдает "1" или "0". После
// подстановки в строке остается только это значение, и интерпретатор команд триггера
// принимает его за команду -- в комнатном триггере получается "Unknown world cmd: '0'".
// Действие к этому моменту уже сделано внутри var_subst, исполнять нечего.
//
// Границу выражения ищем так же, как var_subst: закрывающий процент -- первый, что встретился
// вне круглых скобок, потому что внутри них живут вложенные подстановки, вида
// "%world.loadobj(%vnum%, 200)%".
//
// Обязательны и точка, и скобки: именно "поле(аргумент)" -- форма действия. Строки без скобок
// ("%char.dispel%", "%cmd.mudcommand%") и простые переменные ("%dir%", "%purge%", "%echo%")
// под правило не подпадают -- там подставленное значение как раз и есть команда или слово
// для нее, и исполнять его надо по-прежнему.
bool IsFieldCallStatement(const char *line) {
	const char *p = line;
	while (*p && a_isspace(*p)) {
		++p;
	}
	if (*p != '%' || p[1] == '%') {
		return false;
	}
	++p;
	const char *dot = nullptr;
	int paren = 0;
	for (; *p; ++p) {
		if (*p == '.' && !paren && !dot) {
			dot = p;
		} else if (*p == '(') {
			++paren;
		} else if (*p == ')') {
			if (paren > 0) {
				--paren;
			}
		} else if (*p == '%' && !paren) {
			break;
		}
	}
	// Закрывающий процент на месте, перед ним закрытая скобка, а точка была до скобок.
	if (*p != '%' || !dot || p == line || p[-1] != ')' || dot > p) {
		return false;
	}
	++p;
	while (*p && a_isspace(*p)) {
		++p;
	}
	return !*p;
}

// Подстановка может не оставить от строки ничего. Поле без скобок делает свое дело прямо в
// var_subst и возвращает пустоту: "%pc.dispel%" снимает чары и ничего не печатает (таких строк
// в мире 11, в зонах 150, 152, 972 и 973). Так же подставляется переменная, которой не
// оказалось. Исполнять тут нечего, а до сих пор такая строка доезжала до интерпретатора
// команд, и в сислог на каждое исполнение шло "Unknown mob cmd: ''" -- на одном бое Клеопатры
// (97235, foreach по комнате) девятнадцать строк за секунду.
//
// Правило IsFieldCallStatement выше сюда не дотягивается: оно требует скобок, а форма без них
// ("%char.dispel%", "%cmd.mudcommand%") под него не подпадает намеренно -- там подставленное
// значение обычно и есть команда. Проверка #4187 тоже мимо: она смотрит строку триггера до
// подстановки, а эта строка непустая.
bool IsBlankAfterSubst(const char *cmd) {
	for (const char *p = cmd; *p; ++p) {
		if (!a_isspace(*p)) {
			return false;
		}
	}
	return true;
}

// substitutes any variables into line and returns it as buf
void var_subst(void *go, Script *sc, Trigger *trig, int type, const char *line, char *buf, size_t buf_size) {
	char tmp[kMaxTrglineLength], repl_str[kMaxTrglineLength], *var, *field, *p;
	char *subfield_p, subfield[kMaxTrglineLength];
	char *local_p, local[kMaxTrglineLength];
	int paren_count = 0;

	if (!strchr(line, '%')) {
		snprintf(buf, buf_size, "%s", line);
		return;
	}

	p = strncpy(tmp, line, sizeof(tmp) - 1);
	subfield_p = subfield;
	size_t left = kMaxTrglineLength - 1;

	while (*p && (left > 0)) {
		while (*p && (*p != '%') && (left > 0)) {
			*(buf++) = *(p++);
			left--;
		}

		*buf = '\0';

		if (*p && (*(++p) == '%') && (left > 0)) {
			*(buf++) = *(p++);
			*buf = '\0';
			left--;
			continue;
		} else if (*p && (left > 0)) {
			for (var = p; *p && (*p != '%') && (*p != '.'); p++);

			field = p;
			subfield_p = subfield;    //new
			// Буфер обязательно гасим: ниже его длина участвует в расчете места под
			// вложенную подстановку, а до первой записи здесь лежит мусор со стека.
			// Из-за этого у %world.curobjs(66809)% отрезало последний символ -- движок
			// ругался на несуществующий внум 6680.
			*subfield = '\0';
			if (*p == '.') {
				*(p++) = '\0';
				local_p = local;
				for (field = p; *p && local_p && ((*p != '%') || (paren_count)); p++) {
					if (*p == '(') {
						if (!paren_count)
							*p = '\0';
						else
							*local_p++ = *p;
						paren_count++;
					} else if (*p == ')') {
						if (paren_count == 1)
							*p = '\0';
						else
							*local_p++ = *p;
						paren_count--;
						if (!paren_count) {
							*local_p = '\0';
							// Остаток буфера считаем по указателю, а не по strlen: подполя пишутся
							// друг за другом, и длина содержимого тут ни при чем. Со strlen на
							// неинициализированной памяти разность могла уйти в минус и как size_t
							// стать огромной -- snprintf писал бы за пределы буфера.
							var_subst(go, sc, trig, type, local, subfield_p,
									  sizeof(subfield) - static_cast<size_t>(subfield_p - subfield));
							local_p = nullptr;
							subfield_p = subfield + strlen(subfield);
						}
					} else if (paren_count) {
						*local_p++ = *p;
					}
				}
			}
			*(p++) = '\0';
			*subfield_p = '\0';
			*repl_str = '\0';
			find_replacement(go, sc, trig, type, var, field, subfield, repl_str, sizeof(repl_str));
			strncat(buf, repl_str, left);
			size_t len = std::min(strlen(repl_str), left);
			buf += len;
			left -= len;
		}
	}
}

// Служебный прототип -- это rnum 0: из него движок делает трупы, кучки кун и прочие
// безымянные заготовки (WorldObjects::create_blank зовет create_from_prototype_by_rnum(0)).
// В данных мира это объект #100 с именем "служебный объект". Триггеру его грузить нечего:
// копия такой заготовки -- мусор, который вдобавок наследует чужой внум, и в логе ее потом
// не отличить от настоящего трупа или кучки монет.
bool IsServiceObjVnum(ObjVnum vnum) {
	return GetObjRnum(vnum) == 0;
}

// returns 1 if string is all digits, else 0
int is_num(const char *num) {
	while (*num
		&& (a_isdigit(*num)
			|| *num == '-')) {
		num++;
	}

	return (!*num || isspace(*num)) ? 1 : 0;
}

// evaluates 'lhs op rhs', and copies to result
void eval_op(const char *op,
			 char *lhs,
			 const char *const_rhs,
			 char *result, size_t result_size,
			 void * /*go*/,
			 Script * /*sc*/,
			 Trigger * /*trig*/) {
	char *p = nullptr;
	int n;

	// strip off extra spaces at begin and end
	while (*lhs && isspace(*lhs)) {
		lhs++;
	}

	char *rhs = nullptr;
	std::shared_ptr<char> rhs_guard(rhs = str_dup(const_rhs), free);

	while (*rhs && isspace(*rhs)) {
		rhs++;
	}

	for (p = lhs + strlen(lhs) - 1; (p >= lhs) && isspace(*p); *p-- = '\0');
	for (p = rhs + strlen(rhs) - 1; (p >= rhs) && isspace(*p); *p-- = '\0');

	// find the op, and figure out the value
	if (!strcmp("||", op)) {
		if ((!*lhs || (*lhs == '0')) && (!*rhs || (*rhs == '0')))
			snprintf(result, result_size, "0");
		else
			snprintf(result, result_size, "1");
	} else if (!strcmp("&&", op)) {
		if (!*lhs || (*lhs == '0') || !*rhs || (*rhs == '0'))
			snprintf(result, result_size, "0");
		else
			snprintf(result, result_size, "1");
	} else if (!strcmp("==", op)) {
		if (is_num(lhs) && is_num(rhs))
			snprintf(result, result_size, "%d", atoi(lhs) == atoi(rhs));
		else
			snprintf(result, result_size, "%d", !str_cmp(lhs, rhs));
	} else if (!strcmp("!=", op)) {
		if (is_num(lhs) && is_num(rhs))
			snprintf(result, result_size, "%d", atoi(lhs) != atoi(rhs));
		else
			snprintf(result, result_size, "%d", str_cmp(lhs, rhs));
	} else if (!strcmp("<=", op)) {
		if (is_num(lhs) && is_num(rhs))
			snprintf(result, result_size, "%d", atoi(lhs) <= atoi(rhs));
		else
			snprintf(result, result_size, "%d", str_cmp(lhs, rhs) <= 0);
	} else if (!strcmp(">=", op)) {
		if (is_num(lhs) && is_num(rhs))
			snprintf(result, result_size, "%d", atoi(lhs) >= atoi(rhs));
		else
			snprintf(result, result_size, "%d", str_cmp(lhs, rhs) <= 0);
	} else if (!strcmp("<", op)) {
		if (is_num(lhs) && is_num(rhs))
			snprintf(result, result_size, "%d", atoi(lhs) < atoi(rhs));
		else
			snprintf(result, result_size, "%d", str_cmp(lhs, rhs) < 0);
	} else if (!strcmp(">", op)) {
		if (is_num(lhs) && is_num(rhs))
			snprintf(result, result_size, "%d", atoi(lhs) > atoi(rhs));
		else
			snprintf(result, result_size, "%d", str_cmp(lhs, rhs) > 0);
	} else if (!strcmp("/=", op))
		snprintf(result, result_size, "%c", str_str(lhs, rhs) ? '1' : '0');
	else if (!strcmp("*", op))
		snprintf(result, result_size, "%d", atoi(lhs) * atoi(rhs));
	else if (!strcmp("/", op))
		snprintf(result, result_size, "%d", (n = atoi(rhs)) ? (atoi(lhs) / n) : 0);
	else if (!strcmp("+", op))
		snprintf(result, result_size, "%d", atoi(lhs) + atoi(rhs));
	else if (!strcmp("-", op))
		snprintf(result, result_size, "%d", atoi(lhs) - atoi(rhs));
	else if (!strcmp("!", op)) {
		if (is_num(rhs))
			snprintf(result, result_size, "%d", !atoi(rhs));
		else
			snprintf(result, result_size, "%d", !*rhs);
	} else if (!strcmp("#", op)) {
		// Остаток от деления. Деление на ноль дает 0 -- так же, как у "/" выше: у DG нет
		// способа сообщить билдеру об ошибке в середине выражения, а падать из-за опечатки
		// в триггере сервер не должен.
		snprintf(result, result_size, "%d", (n = atoi(rhs)) ? (atoi(lhs) % n) : 0);
	}
}

/*
 * p points to the first quote, returns the matching
 * end quote, or the last non-null char in p.
*/
char *matching_quote(char *p) {
	for (p++; *p && (*p != '"'); p++) {
		if (*p == '\\')
			p++;
	}

	if (!*p)
		p--;

	return p;
}

/*
 * p points to the first paren.  returns a pointer to the
 * matching closing paren, or the last non-null char in p.
 */
char *matching_paren(char *p) {
	int i;

	for (p++, i = 1; *p && i; p++) {
		if (*p == '(')
			i++;
		else if (*p == ')')
			i--;
		else if (*p == '"')
			p = matching_quote(p);
	}

	return --p;
}

// evaluates line, and returns answer in result
void eval_expr(const char *line, char *result, size_t result_size, void *go, Script *sc, Trigger *trig, int type) {
	char expr[kMaxInputLength], *p;

	while (*line && isspace(*line)) {
		line++;
	}

	if (eval_lhs_op_rhs(line, result, result_size, go, sc, trig, type)) { ;
	} else if (*line == '(') {
		strncpy(expr, line, sizeof(expr) - 1);
		p = matching_paren(expr);
		*p = '\0';
		eval_expr(expr + 1, result, result_size, go, sc, trig, type);
	} else {
		var_subst(go, sc, trig, type, line, result, result_size);
	}
}

/*
 * evaluates expr if it is in the form lhs op rhs, and copies
 * answer in result.  returns 1 if expr is evaluated, else 0
 */
int eval_lhs_op_rhs(const char *expr, char *result, size_t result_size, void *go, Script *sc, Trigger *trig, int type) {
	char *p, *tokens[kMaxTrglineLength];
	char line[kMaxTrglineLength], lhr[kMaxTrglineLength], rhr[kMaxTrglineLength];
	int i, j;

	/*
	 * valid operands, in order of priority
	 * each must also be defined in eval_op()
	 */
	static const char *ops[] =
		{
			"||",
			"&&",
			"==",
			"!=",
			"<=",
			">=",
			"<",
			">",
			"/=",
			"-",
			"+",
			"/",
			"*",
			"!",
			// Остаток от деления. Стоит последним, то есть связывает слабее всех остальных:
			// "%a% + %b% # 2" читается как "(a + b) # 2". Так оператор и был задуман изначально
			// (см. 607bdaa84 в ветке not_sale), и так он описан в руководстве билдеров.
			"#",
			"\n"
		};
	if (strlen(expr) > kMaxTrglineLength - 1) {
		trig_log(trig, fmt::format("Ошибка! Слишком длинное выражение: {}", expr).c_str());
		return 0;
	}
	snprintf(line, sizeof(line), "%s", expr);
	p = line;

	/*
	 * initialize tokens, an array of pointers to locations
	 * in line where the ops could possibly occur.
	 */
	for (j = 0; *p; j++) {
		tokens[j] = p;
		if (*p == '(')
			p = matching_paren(p) + 1;
		else if (*p == '"')
			p = matching_quote(p) + 1;
		// Step over whole characters (issue #3681): a byte-wise scan ends a token in the middle
		// of a multibyte letter. isspace() takes an unsigned value -- a raw char is negative for
		// any non-ASCII byte, which is undefined behaviour.
		else if (native_text::is_alnum_char(p))
			for (p += native_text::char_bytes(p);
				 *p && (native_text::is_alnum_char(p) || isspace(static_cast<unsigned char>(*p)));
				 p += native_text::char_bytes(p));
		else
			p++;
	}
	tokens[j] = nullptr;

	for (i = 0; *ops[i] != '\n'; i++)
		for (j = 0; tokens[j]; j++)
			if (utils::IsAbbr(ops[i], tokens[j])) {
				*tokens[j] = '\0';
				p = tokens[j] + strlen(ops[i]);

				eval_expr(line, lhr, sizeof(lhr), go, sc, trig, type);
				eval_expr(p, rhr, sizeof(rhr), go, sc, trig, type);
				eval_op(ops[i], lhr, rhr, result, result_size, go, sc, trig);

				return 1;
			}

	return 0;
}

/*++
cond - строка параметров цикла. Для комнады "foreach i .." cond = "i .."
go - уразатель на MOB/OBJ/ROOM (см. type)
sc - SCRIPT(go)
trig - исполняемый триггер
type - тип (MOB_TRIGGER,OBJ_TRIGGER,WLD_TRIGGER)

Запись
foreach i <список>
работает так:

1. Если список пустой - выйти
2. Переменная i равна к-ому элементу списка. Если это последний элемент - выйти
Иначе i = след. элемент и выполнить тело
--*/
// returns 1 if next iteration, else 0
int process_foreach_begin(const char *cond, void *go, Script *sc, Trigger *trig, int type) {
	char name[kMaxTrglineLength];
	char list_str[kMaxTrglineLength];
	char value[kMaxTrglineLength];

	skip_spaces(&cond);
	auto p = one_argument(cond, name);
	skip_spaces(&p);

	if (!*name) {
		trig_log(trig, "foreach begin w/o an variable");
		return 0;
	}

	eval_expr(p, list_str, sizeof(list_str), go, sc, trig, type);
	p = list_str;
	skip_spaces(&p);
	if (!p || !*p) {
		return 0;
	}

	// Позицию отсчитываем от начала list_str: именно его process_foreach_done читает со сдвигом.
	// Пустая переменная в начале списка («foreach i %a% %b%» при пустом %a%) дает ведущий пробел,
	// и отсчет от p сбивал следующий шаг на символ-другой назад, в середину первого слова.
	int v_strpos;
	auto pos = strchr(p, ' ');
	if (!pos) {
		snprintf(value, sizeof(value), "%s", p);
		v_strpos = static_cast<int>(strlen(list_str));
	} else {
		strncpy(value, p, pos - p);
		value[pos - p] = '\0';
		skip_spaces(&pos);
		v_strpos = static_cast<int>(pos - list_str);
	}

	add_var_cntx(trig->var_list, name, value, 0);
	snprintf(value, kMaxTrglineLength, "%s%s", name, FOREACH_LIST_GUID);
	add_var_cntx(trig->var_list, value, list_str, 0);

	strncat(name, FOREACH_LIST_POS_GUID, sizeof(name) - strlen(name) - 1);
	snprintf(value, sizeof(value), "%d", v_strpos);
	add_var_cntx(trig->var_list, name, value, 0);

	return 1;
}

int process_foreach_done(const char *cond, void *, Script *, Trigger *trig, int) {
	char name[kMaxTrglineLength];
	char value[kMaxTrglineLength];

	skip_spaces(&cond);
	one_argument(cond, name);

	if (!*name) {
		trig_log(trig, "foreach done w/o an variable");
		return 0;
	}

	snprintf(value, kMaxTrglineLength, "%s%s", name, FOREACH_LIST_GUID);
	const auto var_list = find_var_cntx(trig->var_list, value, 0);
	char *var_list_value = str_dup(var_list.value.c_str());

	snprintf(value, kMaxTrglineLength, "%s%s", name, FOREACH_LIST_POS_GUID);
	const auto var_list_pos = find_var_cntx(trig->var_list, value, 0);
	char *var_list_pos_value = str_dup(var_list_pos.value.c_str());

	if (!var_list_value || !var_list_pos_value) {
		trig_log(trig, "foreach utility vars not found");
		free(var_list_value);       // issue #3574: str_dup выше -- освобождаем на всех выходах
		free(var_list_pos_value);
		return 0;
	}

	const auto p = var_list_value + static_cast<unsigned int>(atoi(var_list_pos_value));
	if (!p || !*p) {
		remove_var_cntx(trig->var_list, name, 0);

		snprintf(value, kMaxTrglineLength, "%s%s", name, FOREACH_LIST_GUID);
		remove_var_cntx(trig->var_list, value, 0);

		snprintf(value, kMaxTrglineLength, "%s%s", name, FOREACH_LIST_POS_GUID);
		remove_var_cntx(trig->var_list, value, 0);

		free(var_list_value);       // issue #3574: str_dup выше течёт на завершении foreach
		free(var_list_pos_value);
		return 0;
	}

	int v_strpos;
	auto pos = strchr(p, ' ');
	if (!pos) {
		snprintf(value, sizeof(value), "%s", p);
		v_strpos = static_cast<int>(strlen(var_list_value));
	} else {
		strncpy(value, p, pos - p);
		value[pos - p] = '\0';
		skip_spaces(&pos);
		v_strpos = pos - var_list_value;
	}

	add_var_cntx(trig->var_list, name, value, 0);

	strncat(name, FOREACH_LIST_POS_GUID, sizeof(name) - strlen(name) - 1);
	snprintf(value, sizeof(value), "%d", v_strpos);
	add_var_cntx(trig->var_list, name, value, 0);
	free(var_list_pos_value);
	free(var_list_value);
	return 1;
}

// returns 1 if cond is true, else 0
int process_if(const char *cond, void *go, Script *sc, Trigger *trig, int type) {
	char result[kMaxInputLength], *p;

	eval_expr(cond, result, sizeof(result), go, sc, trig, type);
	p = result;
//	skip_spaces(&p);
	if (!*p || *p == '0') {// || (IsUID(p) && *++p == '0')) {
		return 0;
	} else {
		return 1;
	}
}

/*
 * scans for end of if-block.
 * returns the line containg 'end', or NULL
 */
cmdlist_element::shared_ptr find_end(Trigger *trig, cmdlist_element::shared_ptr cl) {
	char tmpbuf[kMaxInputLength];
	const char *p = nullptr;
#ifdef DG_CODE_ANALYZE
	const char *cmd = cl ? cl->cmd.c_str() : "<NULL>";
#endif

	while ((cl = cl ? cl->next : cl) != nullptr) {
		for (p = cl->cmd.c_str(); *p && isspace(*p); p++);

		if (!strncmp(p, "if ", 3)) {
			cl = find_end(trig, cl);
		} else if (!strncmp(p, "end", 3)) {
			break;
		}
	}

#ifdef DG_CODE_ANALYZE
	if (!cl) {
		snprintf(tmpbuf, sizeof(tmpbuf), "end not found for '%s'.", cmd);
		trig_log(trig, tmpbuf);
	}
#endif

	return cl;
}

/*
 * searches for valid elseif, else, or end to continue execution at.
 * returns line of elseif, else, or end if found, or NULL.
 */
cmdlist_element::shared_ptr find_else_end(Trigger *trig,
										  cmdlist_element::shared_ptr cl,
										  void *go,
										  Script *sc,
										  int type) {
	const char *p = nullptr;
#ifdef DG_CODE_ANALYZE
	const char *cmd = cl ? cl->cmd.c_str() : "<NULL>";
#endif

	while ((cl = cl ? cl->next : cl) != nullptr) {
		for (p = cl->cmd.c_str(); *p && isspace(*p); p++);

		if (!strncmp(p, "if ", 3)) {
			cl = find_end(trig, cl);
		} else if (!strncmp(p, "elseif ", 7)) {
			if (process_if(p + 7, go, sc, trig, type)) {
				GET_TRIG_DEPTH(trig)++;
			} else {
				cl = find_else_end(trig, cl, go, sc, type);
			}

			break;
		} else if (!strncmp(p, "else", 4)) {
			GET_TRIG_DEPTH(trig)++;
			break;
		} else if (!strncmp(p, "end", 3)) {
			break;
		}
	}

#ifdef DG_CODE_ANALYZE
	if (!cl) {
		trig_log(trig, fmt::format("closing 'else/end' is not found for '{}'", cmd));
	}
#endif

	return cl;
}

cmdlist_element::shared_ptr find_continue_done(Trigger *trig, cmdlist_element::shared_ptr cl) {
	const char *p = nullptr;
	cmdlist_element::shared_ptr cl_prev;

	while ((cl = cl ? cl->next : cl) != nullptr) {
		for (p = cl->cmd.c_str(); *p && isspace(*reinterpret_cast<const unsigned char *>(p)); p++);
		if (!strncmp(p, "while ", 6) || !strncmp(p, "switch ", 7) || !strncmp(p, "foreach ", 8)) {
			cl = find_done(trig, cl);
		} else if (!strncmp(p, "done", 4)) {
			break;
		}
		cl_prev = cl;
	}

	return cl_prev;
}


/*
* scans for end of while/foreach/switch-blocks.
* returns the line containg 'end', or NULL
*/
cmdlist_element::shared_ptr find_done(Trigger *trig, cmdlist_element::shared_ptr cl) {
	const char *p = nullptr;
#ifdef DG_CODE_ANALYZE
	const char *cmd = cl ? cl->cmd.c_str() : "<NULL>";
#endif

	while ((cl = cl ? cl->next : cl) != nullptr) {
		for (p = cl->cmd.c_str(); *p && isspace(*reinterpret_cast<const unsigned char *>(p)); p++);

		if (!strncmp(p, "while ", 6) || !strncmp(p, "switch ", 7) || !strncmp(p, "foreach ", 8)) {
			cl = find_done(trig, cl);
		} else if (!strncmp(p, "done", 4)) {
			break;
		}
	}

#ifdef DG_CODE_ANALYZE
	if (!cl) {
		trig_log(trig, fmt::format("closing 'done' is not found for '{}'", cmd));
	}
#endif

	return cl;
}

/*
* scans for a case/default instance
* returns the line containg the correct case instance, or NULL
*/
cmdlist_element::shared_ptr find_case(Trigger *trig,
									  cmdlist_element::shared_ptr cl,
									  void *go,
									  Script *sc,
									  int type,
									  const char *cond) {
	char result[kMaxInputLength];
	const char *p = nullptr;
#ifdef DG_CODE_ANALYZE
	const char *cmd = cl ? cl->cmd.c_str() : "<NULL>";
#endif

	eval_expr(cond, result, sizeof(result), go, sc, trig, type);

	while ((cl = cl ? cl->next : cl) != nullptr) {
		for (p = cl->cmd.c_str(); *p && isspace(*reinterpret_cast<const unsigned char *>(p)); p++);

		if (!strncmp(p, "while ", 6) || !strncmp(p, "switch ", 7) || !strncmp(p, "foreach ", 8)) {
			cl = find_done(trig, cl);
		} else if (!strncmp(p, "case ", 5)) {
			char *tmpbuf = (char *) malloc(kMaxStringLength);
			eval_op("==", result, p + 5, tmpbuf, kMaxStringLength, go, sc, trig);
			if (*tmpbuf && *tmpbuf != '0') {
				free(tmpbuf);
				break;
			}
			free(tmpbuf);
		} else if (!strncmp(p, "default", 7)) {
			break;
		} else if (!strncmp(p, "done", 4)) {
			break;
		}
	}

#ifdef DG_CODE_ANALYZE
	if (!cl) {
		trig_log(trig, fmt::format("closing 'done' not found for '{}'", cmd));
	}
#endif

	return cl;
}

// processes any 'wait' commands in a trigger
// issue #3523: единая точка постановки wait на триггер через штатный
// trig_wait_event. from_current=true -> возобновление с текущей строки.
void hang_trig_wait(void *go, Trigger *trig, int type, long time, bool from_current) {
	if (time <= 0) {
		return;
	}
	struct wait_event_data *wait_event_obj;
	CREATE(wait_event_obj, 1);
	wait_event_obj->trigger = trig;
	wait_event_obj->go = go;
	wait_event_obj->type = type;
	wait_event_obj->from_current = from_current;
	// issue #3655: from_current-пауза (стан/лаг) вешается на ТЕКУЩУЮ строку (curr_line).
	// Синхронизируем wait_line с ней, иначе show trig показывает протухшую
	// строку прошлого wait'а, а не место реальной паузы.
	if (from_current && trig->curr_line) {
		trig->wait_line = trig->curr_line;
	}
	if (GET_TRIG_WAIT(trig).time_remaining > 0) {
		trig_log(trig, "Wait structure already allocated for trigger");
	}
	GET_TRIG_WAIT(trig) = add_event(time, trig_wait_event, wait_event_obj);
}

void process_wait(void *go, Trigger *trig, int type, char *cmd, const cmdlist_element::shared_ptr &cl, bool from_current = false) {
	long time = 0, hr, min, ntime;
	char c;

	if ((trig->get_attach_type() == MOB_TRIGGER && IS_SET(GET_TRIG_TYPE(trig), MTRIG_DEATH))
		||(trig->get_attach_type() == OBJ_TRIGGER && IS_SET(GET_TRIG_TYPE(trig), OTRIG_PURGE))) {
		mudlog(fmt::format("&YВНИМАНИЕ&G Используется wait в триггере '{}' (VNUM={}).",
						   GET_TRIG_NAME(trig), GET_TRIG_VNUM(trig)),
			   BRF, kLvlBuilder, ERRLOG, true);
		mudlog("&GКод триггера после wait выполнен НЕ БУДЕТ!", BRF, kLvlBuilder, ERRLOG, true);
	}

	std::string rest(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(rest, rest);    // имя команды нам не нужно
	const char *arg = rest.c_str();

	if (rest.empty()) {
		trig_log(trig, fmt::format("wait w/o an arg: '{}'", cl->cmd));
	} else if (utils::IsAbbr("until ", arg))    // valid forms of time are 14:30 and 1430
	{
		if (sscanf(arg, "until %ld:%ld", &hr, &min) == 2)
			min += (hr * 60);
		else
			min = (hr % 100) + ((hr / 100) * 60);

		// calculate the pulse of the day of "until" time
		ntime = (min * kSecsPerMudHour * kPassesPerSec) / 60;

		// calculate pulse of day of current time
		time = (GlobalObjects::heartbeat().global_pulse_number() % (kSecsPerMudHour * kPassesPerSec))
			+ (time_info.hours * kSecsPerMudHour * kPassesPerSec);

		if (time >= ntime)    // adjust for next day
			time = (kSecsPerMudDay * kPassesPerSec) - time + ntime;
		else
			time = ntime - time;
	} else {
		if (sscanf(arg, "%ld %c", &time, &c) == 2) {
			if (c == 't')
				time *= kPulsesPerMudHour;
			else if (c == 's')
				time *= kPassesPerSec;
		}
	}
	if (time == 0) {
		trig_log(trig, "попытка запустить Wait 0");
		return;
	}
	hang_trig_wait(go, trig, type, time, from_current);
	trig->wait_line = cl;
}

// processes a script set command
void process_set(Script * /*sc*/, Trigger *trig, char *cmd) {
	char arg[kMaxTrglineLength], name[kMaxTrglineLength], *value;

	value = two_arguments(cmd, arg, name);
	if (!*name) {
		trig_log(trig, fmt::format("set w/o an argument, команда: '{}'", cmd));
		return;
	}
	if (strlen(name) > kMaxTrglineLength) {
		trig_log(trig, fmt::format("eval result превышает максимальную длину триггерной строки ({}), команда: '{}'", strlen(name), cmd));
	}
	add_var_cntx(trig->var_list, name, value, 0);
}

// processes a script eval command
void process_eval(void *go, Script *sc, Trigger *trig, int type, char *cmd) {
	char arg[kMaxTrglineLength], name[kMaxTrglineLength];
	char result[kMaxTrglineLength], *expr;

	expr = two_arguments(cmd, arg, name);
	if (!*name) {
		trig_log(trig, fmt::format("eval w/o an arg, команда: '{}'", cmd));
		return;
	}
	size_t len_expr = strlen(expr);

	if (len_expr > kMaxTrglineLength) {
		trig_log(trig, fmt::format("eval: expr превышает максимальную длину триггерной строки ({}), команда: '{}'", len_expr, cmd));
	}
	eval_expr(expr, result, sizeof(result), go, sc, trig, type);
	add_var_cntx(trig->var_list, name, result, 0);
}

// issue #4207: диагностика attach/exec. В бою attach молча не прикреплял триггер, а следом exec
// сообщал «Не найден триггер», и по логу было не отличить «цель не та» от «прикрепление не
// состоялось». Эти две функции описывают цель и перечисляют уже висящие на ней триггеры, чтобы
// обе команды писали в сислог, что именно они видели. Временная диагностика -- см. issue.
// Сейчас вызовы закомментированы, поэтому функции помечены [[maybe_unused]].
namespace {

[[maybe_unused]] std::string DescribeTriggerTarget(CharData *c, ObjData *o, RoomData *r) {
	if (c) {
		return fmt::format("{} '{}' #{} uid {}",
						   c->IsNpc() ? "моб" : "игрок",
						   GET_NAME(c) ? GET_NAME(c) : "?",
						   c->IsNpc() ? GET_MOB_VNUM(c) : -1,
						   c->get_uid());
	}
	if (o) {
		return fmt::format("предмет '{}' #{} uid {}", o->get_short_description(), GET_OBJ_VNUM(o), o->get_uid());
	}
	if (r) {
		return fmt::format("комната #{}", r->vnum);
	}
	return "цель не определена";
}

[[maybe_unused]] std::string ListAttachedTriggers(Script *sc) {
	if (!sc) {
		return "у цели нет script";
	}
	std::string out;
	for (auto t : sc->script_trig_list) {
		if (!out.empty()) {
			out += ", ";
		}
		out += std::to_string(GET_TRIG_VNUM(t));
	}
	return out.empty() ? "список пуст" : out;
}

[[maybe_unused]] Script *ScriptOfTarget(CharData *c, ObjData *o, RoomData *r) {
	if (c) {
		return SCRIPT(c).get();
	}
	if (o) {
		return o->get_script().get();
	}
	if (r) {
		return SCRIPT(r).get();
	}
	return nullptr;
}

}  // namespace

// script attaching a trigger to something
void process_attach(void * /*go*/, Script * /*sc*/, Trigger *trig, int /*type*/, char *cmd) {
	char arg[kMaxInputLength], trignum_s[kMaxInputLength];
	char *id_p;
	Trigger *newtrig;
	CharData *c = nullptr;
	ObjData *o = nullptr;
	RoomData *r = nullptr;
	long trignum;

	id_p = two_arguments(cmd, arg, trignum_s);
	skip_spaces(&id_p);

	if (!*trignum_s || atoi(trignum_s) == 0) {
		trig_log(trig, fmt::format("attach: нет или ошибка в аргументе 1: аргумент '{}', команда: '{}'", trignum_s, cmd));
		return;
	}

	if (!id_p || !*id_p || atoi(id_p + 1) == 0) {
		trig_log(trig, fmt::format("attach: нет или ошибка в аргументе 2, команда: '{}'", cmd));
		return;
	}

	if (is_plain_vnum_string(id_p)) {
		trig_log(trig, fmt::format("attach: 2-й аргумент '{}' -- голый vnum, используйте UID, строка отменена. Команда: '{}'", id_p, cmd));
		return;
	}

	c = get_char(id_p);
	if (!c) {
		o = get_obj(id_p);
		if (!o) {
			r = get_room(id_p);
			if (!r) {
				trig_log(trig, fmt::format("attach: не найден аргумент 2 (кому), команда: '{}'", cmd));
				return;
			}
		}
	} else {
		if (!c->IsNpc()) {
				trig_log(trig, "attach: триггер нельзя прикрепить к игроку");
				return;
		}
	}

	// locate and load the trigger specified
	trignum = GetTriggerRnum(atoi(trignum_s));
	if (trignum >= 0
		&& (((c) && trig_index[trignum]->proto->get_attach_type() != MOB_TRIGGER)
			|| ((o) && trig_index[trignum]->proto->get_attach_type() != OBJ_TRIGGER)
			|| ((r) && trig_index[trignum]->proto->get_attach_type() != WLD_TRIGGER))) {
				trig_log(trig, fmt::format("attach trigger : '{}' invalid attach_type: {} expected {}",
										   trignum_s,
										   attach_name[(int) trig_index[trignum]->proto->get_attach_type()],
										   attach_name[(c ? 0 : (o ? 1 : (r ? 2 : 3)))]));
		return;
	}

	if (trignum < 0 || !(newtrig = read_trigger(trignum))) {
		trig_log(trig, fmt::format("attach: invalid trigger: '{}'", trignum_s));
		return;
	}

	if (c) {
		if (add_trigger(SCRIPT(c).get(), newtrig, -1)) {
			add_trig_to_owner(trig_index[trig->get_rnum()]->vnum, trig_index[trignum]->vnum, GET_MOB_VNUM(c));
			character_list.update_random_trigger_mob(c);
			// issue #4207: временная диагностика, отключена -- состав триггеров смотрим статом; вернуть -- раскомментировать
			// trig_log_quiet(trig, fmt::format("attach {} прикреплён: {}, теперь на цели: {}",
			//       trignum_s, DescribeTriggerTarget(c, nullptr, nullptr),
			//       ListAttachedTriggers(SCRIPT(c).get())));
		} else {
			// issue #4207: единственная ветка, которая раньше уходила молча
			// issue #4207: отказ = триггер уже висит на цели, шумит на каждом ресете; вернуть -- раскомментировать
			// trig_log_quiet(trig, fmt::format("attach {} НЕ прикреплён (add_trigger отказал): {}, на цели уже: {}",
			//    trignum_s, DescribeTriggerTarget(c, nullptr, nullptr),
			//    ListAttachedTriggers(SCRIPT(c).get())));
			ExtractTrigger(newtrig);
		}

		return;
	}

	if (o) {
		if (add_trigger(o->get_script().get(), newtrig, -1)) {
			add_trig_to_owner(trig_index[trig->get_rnum()]->vnum, trig_index[trignum]->vnum, GET_OBJ_VNUM(o));
			world_objects.update_obj_indices(o);
			// issue #4207: временная диагностика, отключена -- состав триггеров смотрим статом; вернуть -- раскомментировать
			// trig_log_quiet(trig, fmt::format("attach {} прикреплён: {}, теперь на цели: {}",
			//       trignum_s, DescribeTriggerTarget(nullptr, o, nullptr),
			//       ListAttachedTriggers(o->get_script().get())));
		} else {
			// issue #4207: отказ = триггер уже висит на цели, шумит на каждом ресете; вернуть -- раскомментировать
			// trig_log_quiet(trig, fmt::format("attach {} НЕ прикреплён (add_trigger отказал): {}, на цели уже: {}",
			//    trignum_s, DescribeTriggerTarget(nullptr, o, nullptr),
			//    ListAttachedTriggers(o->get_script().get())));
			ExtractTrigger(newtrig);
		}
		return;
	}

	if (r) {
		if (add_trigger(SCRIPT(r).get(), newtrig, -1)) {
			add_trig_to_owner(trig_index[trig->get_rnum()]->vnum, trig_index[trignum]->vnum, r->vnum);
			// issue #4207: временная диагностика, отключена -- состав триггеров смотрим статом; вернуть -- раскомментировать
			// trig_log_quiet(trig, fmt::format("attach {} прикреплён: {}, теперь на цели: {}",
			//       trignum_s, DescribeTriggerTarget(nullptr, nullptr, r),
			//       ListAttachedTriggers(SCRIPT(r).get())));
		} else {
			// issue #4207: отказ = триггер уже висит на цели, шумит на каждом ресете; вернуть -- раскомментировать
			// trig_log_quiet(trig, fmt::format("attach {} НЕ прикреплён (add_trigger отказал): {}, на цели уже: {}",
			//    trignum_s, DescribeTriggerTarget(nullptr, nullptr, r),
			//    ListAttachedTriggers(SCRIPT(r).get())));
			ExtractTrigger(newtrig);
		}
		return;
	}
}

// script detaching a trigger from something
Trigger *process_detach(void * /*go*/, Script * /*sc*/, Trigger *trig, int /*type*/, char *cmd) {
	char arg[kMaxInputLength], trignum_s[kMaxInputLength];
	char *id_p;
	CharData *c = nullptr;
	ObjData *o = nullptr;
	RoomData *r = nullptr;
	Trigger *retval = trig;

	id_p = two_arguments(cmd, arg, trignum_s);
	skip_spaces(&id_p);

	if (!*trignum_s) {
		trig_log(trig, fmt::format("detach w/o an arg, команда: '{}'", cmd));
		return retval;
	}

	if (!id_p || !*id_p || atoi(id_p + 1) == 0) {
		trig_log(trig, fmt::format("detach invalid id arg(1), команда: '{}'", cmd));
		return retval;
	}

	if (is_plain_vnum_string(id_p)) {
		trig_log(trig, fmt::format("detach: 2-й аргумент '{}' -- голый vnum, используйте UID, строка отменена. Команда: '{}'", id_p, cmd));
		return retval;
	}

	c = get_char(id_p);
	if (!c) {
		o = get_obj(id_p);
		if (!o) {
			r = get_room(id_p);
			if (!r) {
				trig_log(trig, fmt::format("detach invalid id arg(2), команда: '{}'", cmd));
				return retval;
			}
		}
	}
	int tvnum = atoi(trignum_s);
	int trn = GetTriggerRnum(tvnum);
	if (trn == -1) {
		trig_log(trig, fmt::format("detach попытка удалить несуществующий триггер, команда: '{}'", cmd));
		return retval;
	}
	if (c && SCRIPT(c)->has_triggers()) {
		SCRIPT(c)->remove_trigger(tvnum, retval);
		timechange_unregister_mob(c);
		for (auto it = owner_trig[tvnum].begin(); it != owner_trig[tvnum].end(); ++it) {
			if (it->second.contains(GET_MOB_VNUM(c))) {
				owner_trig[tvnum][it->first].erase(GET_MOB_VNUM(c));
				if (owner_trig[tvnum][it->first].empty()) {
					owner_trig[tvnum].erase(it->first);
					break;
				}
			}
		}
		return retval;
	}
	if (o && o->get_script()->has_triggers()) {
		o->get_script()->remove_trigger(tvnum, retval);
		for (auto it = owner_trig[tvnum].begin(); it != owner_trig[tvnum].end(); ++it) {
		timechange_unregister_obj(o);
			if (it->second.contains(GET_OBJ_VNUM(o))) {
				owner_trig[tvnum][it->first].erase(GET_OBJ_VNUM(o));
				if (owner_trig[tvnum][it->first].empty()) {
					owner_trig[tvnum].erase(it->first);
					break;
				}
			}
		}
		return retval;
	}
	if (r && SCRIPT(r)->has_triggers()) {
		SCRIPT(r)->remove_trigger(tvnum, retval);
		timechange_unregister_room(r);
		for (auto it = owner_trig[tvnum].begin(); it != owner_trig[tvnum].end(); ++it) {
			if (it->second.contains(r->vnum)) {
				owner_trig[tvnum][it->first].erase(r->vnum);
				if (owner_trig[tvnum][it->first].empty()) {
					owner_trig[tvnum].erase(it->first);
					break;
				}
			}
		}
		return retval;
	}

	return retval;
}

bool process_halt(Trigger *trig, char *cmd) {
	std::string rest(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(rest, rest);    // имя команды нам не нужно
	if (rest.empty()) {
		return true;
	}
	TrgVnum tvn = atoi(rest.c_str());
	TrgRnum trn = GetTriggerRnum(tvn);

	if (tvn == 0) {
		trig_log(trig, fmt::format("halt: кривой аргумент, команда: '{}'", cmd));
		return false;
	}
	if (trn == -1) {
		trig_log(trig, fmt::format("halt: такой триггер не существует, команда: '{}'", cmd));
		return false;
	}
	if (trigger_list.has_triggers_with_rnum(trn)) { 
		auto stop_list = trigger_list.get_triggers_with_rnum(trn);
		for (auto stop : stop_list) {
			if (stop->is_runned)
				stop->halt();
		}
	}
	return false;
}

/* script run a trigger for something
   return true   - trigger find and runned
		  false  - trigger not runned
*/
int process_run(void * /*go*/, Script ** /*sc*/, Trigger **trig, int /*type*/, char *cmd, int *retval) {
	Trigger *runtrig = nullptr;
	//	Script *runsc = NULL;
	CharData *c = nullptr;
	ObjData *o = nullptr;
	RoomData *r = nullptr;
	void *trggo = nullptr;
	int trgtype = 0, num = 0;

	std::string rest(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(rest, rest);    // имя команды нам не нужно
	const std::string trignum_s = utils::ExtractFirstArgumentLower(rest, rest);
	// цель -- весь остаток строки, регистр у неё не понижается
	const std::string id_str = rest;

	if (trignum_s.empty()) {
		trig_log(*trig, fmt::format("run w/o an arg, команда: '{}'", cmd));
		return (false);
	}

	if (id_str.empty()) {
		trig_log(*trig, fmt::format("run invalid id arg(2), команда: '{}'", cmd));
		return (false);
	}

	if (is_plain_vnum_string(id_str.c_str())) {
		trig_log(*trig, fmt::format("run: 2-й аргумент '{}' -- голый vnum, используйте UID, строка отменена. Команда: '{}'",
								   id_str, cmd));
		return false;
	}

	c = get_char(id_str.c_str());
	if (!c) {
		o = get_obj(id_str.c_str());
		if (!o) {
			r = get_room(id_str.c_str());
			if (!r) {
				trig_log(*trig, fmt::format("id not found - arg(2), команда: '{}'", cmd));
				return (false);
			}
		}
	}
	num = atoi(trignum_s.c_str());
	if (num == 0) {
		trig_log(*trig, fmt::format("run invalid trignum, команда: '{}'", cmd));
		return (false);
	}
	// issue #4207: временная диагностика -- по строке на каждый exec: что за цель и что на ней
	// висит. Отключена: состав триггеров смотрим статом; вернуть -- раскомментировать.
	// trig_log_quiet(*trig, fmt::format("exec {}: цель {}, на цели: {}",
	//    num, DescribeTriggerTarget(c, o, r), ListAttachedTriggers(ScriptOfTarget(c, o, r))));
	if (c && SCRIPT(c)->has_triggers()) {
		auto tmp = SCRIPT(c)->script_trig_list.find_by_vnum(num);
		if (tmp) {
			runtrig = new Trigger(*trig_index[tmp->get_rnum()]->proto); 
			trgtype = MOB_TRIGGER;
			trggo = (void *) c;
			runtrig->is_runned = true;
			SCRIPT(c)->script_trig_list.add(runtrig, true);
		}
	} else if (o && o->get_script()->has_triggers()) {
		auto tmp = o->get_script()->script_trig_list.find_by_vnum(num);
		if (tmp) {
		runtrig = new Trigger(*trig_index[tmp->get_rnum()]->proto); 
		trgtype = OBJ_TRIGGER;
		trggo = (void *) o;
		runtrig->is_runned = true;
		o->get_script()->script_trig_list.add(runtrig, true);
		}
	} else if (r && SCRIPT(r)->has_triggers()) {
		auto tmp = SCRIPT(r)->script_trig_list.find_by_vnum(num);
		if (tmp) {
			runtrig = new Trigger(*trig_index[tmp->get_rnum()]->proto); 
			trgtype = WLD_TRIGGER;
			trggo = (void *) r;
			runtrig->is_runned = true;
			SCRIPT(r)->script_trig_list.add(runtrig, true);
		}
	}
	if (!runtrig) {
		// issue #4207: к сообщению добавлены цель и её список триггеров -- иначе не отличить
		// «цель не та» от «attach не прикрепил»
		trig_log(*trig, fmt::format("Не найден триггер, команда: '{}' (цель {}, на цели: {})",
									cmd, DescribeTriggerTarget(c, o, r), ListAttachedTriggers(ScriptOfTarget(c, o, r))));
		return false;
	}
	// copy variables
	if (*trig && runtrig) {
		runtrig->var_list = (*trig)->var_list;
	}
	trig_index[runtrig->get_rnum()]->total_online++;
	trigger_list.add(runtrig);
	if (!GET_TRIG_DEPTH(runtrig)) {
		*retval = script_driver(trggo, runtrig, trgtype, TRIG_NEW);
	}
	return (true);
}

CharData *dg_caster_owner_obj(ObjData *obj) {
	if (obj->get_carried_by()) {
		return obj->get_carried_by();
	}
	if (obj->get_worn_by()) {
		return obj->get_worn_by();
	}
	return nullptr;
}

RoomData *dg_room_of_obj(ObjData *obj) {

	if (obj->get_in_room() > kNowhere) {
		return world[obj->get_in_room()];
	}

	if (obj->get_carried_by()) {
		return world[obj->get_carried_by()->in_room];
	}

	if (obj->get_worn_by()) {
		return world[obj->get_worn_by()->in_room];
	}

	if (obj->get_in_obj()) {
		return dg_room_of_obj(obj->get_in_obj());
	}

	return nullptr;
}
void add_stuf_zone(Trigger *trig, char *cmd) {
	int obj_vnum, vnumum, room_rnum;
		obj_vnum = number(15010, 15019);
		vnumum = number(15021, 15084);
		ObjData::shared_ptr object;
		object = world_objects.create_from_prototype_by_vnum(obj_vnum);
		if (!object) {
			trig_log(trig, fmt::format("Add stuf: wrong ObjVnum {}, команда: '{}'", obj_vnum, cmd));
			return;
		}
		room_rnum = GetRoomRnum(vnumum);
		if (room_rnum != kNowhere) {
			object->set_vnum_zone_from(zone_table[world[room_rnum]->zone_rn].vnum);
			PlaceObjToRoom(object.get(), room_rnum);
			load_otrigger(object.get());
		}
		obj_vnum = number(15020, 15029);
		vnumum = number(15021, 15084);
		object = world_objects.create_from_prototype_by_vnum(obj_vnum);
		if (!object) {
			trig_log(trig, fmt::format("Add stuf: wrong ObjVnum {}, команда: '{}'", obj_vnum, cmd));
			return;
		}
		room_rnum = GetRoomRnum(vnumum);
		if (room_rnum != kNowhere) {
			object->set_vnum_zone_from(zone_table[world[room_rnum]->zone_rn].vnum);
			PlaceObjToRoom(object.get(), room_rnum);
			load_otrigger(object.get());
		}
		obj_vnum = number(15030, 15039);
		vnumum = number(15021, 15084);
		object = world_objects.create_from_prototype_by_vnum(obj_vnum);
		if (!object) {
			trig_log(trig, fmt::format("Add stuf: wrong ObjVnum {}, команда: '{}'", obj_vnum, cmd));
			return;
		}
		room_rnum = GetRoomRnum(vnumum);
		if (room_rnum != kNowhere) {
			object->set_vnum_zone_from(zone_table[world[room_rnum]->zone_rn].vnum);
			PlaceObjToRoom(object.get(), room_rnum);
			load_otrigger(object.get());
		}
}
// create a UID variable from the id number
void makeuid_var(void *go, Script *sc, Trigger *trig, int type, char *cmd) {
	char arg[kMaxInputLength], varname[kMaxInputLength];
	char result[kMaxInputLength], *uid_p;
	char uid[kMaxInputLength];

	uid_p = two_arguments(cmd, arg, varname);
	skip_spaces(&uid_p);

	if (!*varname) {
		trig_log(trig, fmt::format("makeuid w/o an arg, команда: '{}'", cmd));
		return;
	}

	if (!uid_p || !*uid_p || atoi(uid_p + 1) == 0) {
		trig_log(trig, fmt::format("makeuid invalid id arg, команда: '{}'", cmd));
		return;
	}

	eval_expr(uid_p, result, sizeof(result), go, sc, trig, type);
	snprintf(uid, sizeof(uid), "%s", result);
	add_var_cntx(trig->var_list, varname, uid, 0);
}

/**
* Added 17/04/2000
* calculate a UID variable from the VNUM
* calcuid <переменная куда пишется id> <внум> <room|mob|obj> <порядковый номер от 1 до х>
* если порядковый не указан - возвращается первое вхождение.
*/
void calcuid_var(void *go, Trigger *trig, int type, char *cmd) {
	char arg[kMaxInputLength], varname[kMaxInputLength];
	char *t, vnum[kMaxInputLength], what[kMaxInputLength];
	char uid[kMaxInputLength], count[kMaxInputLength];
	char uid_type;
	long result = -1;

	t = two_arguments(cmd, arg, varname);
	three_arguments(t, vnum, what, count);

	if (!*varname) {
		trig_log(trig, fmt::format("calcuid w/o an arg, команда: '{}'", cmd));
		return;
	}

	if (!*vnum || (result = atoi(vnum)) == 0) {
		trig_log(trig, fmt::format("calcuid invalid VNUM arg, команда: '{}'", cmd));
		return;
	}

	if (!*what) {
		trig_log(trig, fmt::format("calcuid exceed TYPE arg, команда: '{}'", cmd));
		return;
	}

	int count_num = 0;
	if (*count) {
		count_num = atoi(count) - 1;    //В dg индексация с 1
		if (count_num < 0) {
			//Произойдет, если в dg пришел индекс 0 (ошибка)
			trig_log(trig, fmt::format("calcuid invalid count: '{}'", count));
			return;
		}
	}
	if (!str_cmp(what, "room")) {
		uid_type = UID_ROOM;
		result = find_room_uid(result);
	} else if (!str_cmp(what, "mob")) {
		uid_type = UID_CHAR;
		result = find_id_by_char_vnum(result, count_num);
	} else if (!str_cmp(what, "obj")) {
		uid_type = UID_OBJ;
		result = find_obj_by_id_vnum__calcuid(result, count_num, type, go);
	} else {
		trig_log(trig, fmt::format("calcuid unknown TYPE arg, команда: '{}'", cmd));
		return;
	}

	if (result <= -1) {
		trig_log(trig, fmt::format("calcuid target not found vnum: {}, count: {}.", vnum, count_num + 1));

		*uid = '\0';

		return;
	}
	snprintf(uid, sizeof(uid), "%c%ld", uid_type, result);
	add_var_cntx(trig->var_list, varname, uid, 0);
}

/*
 * Поиск чаров с записью в переменную UID-а в случае онлайна человека
 * Возвращает в указанную переменную UID первого PC, с именем которого
 * совпадает аргумент
 */
void charuid_var(void * /*go*/, Script * /*sc*/, Trigger *trig, char *cmd) {
	char arg[kMaxInputLength], varname[kMaxInputLength];
	char who[kMaxInputLength], uid[kMaxInputLength];
	char uid_type = UID_CHAR;

	int result = -1;

	three_arguments(cmd, arg, varname, who);

	if (!*varname) {
		trig_log(trig, fmt::format("charuid w/o an arg, команда: '{}'", cmd));
		return;
	}

	if (!*who) {
		trig_log(trig, fmt::format("charuid name is missing, команда: '{}'", cmd));
		return;
	}
	for (auto d = descriptor_list; d; d = d->next) {
		if (d->state != EConState::kPlaying)
			continue;
		if (!HERE(d->character) || !isname(who, d->character->get_name())) {
			continue;
		}
		if (d->character->in_room != kNowhere) {
			result = d->character->get_uid();
		}
	}
	if (result <= -1) {
//		sprintf(buf2, "charuid target not found, name: '%s'", who);
//		trig_log(trig, buf2);
		*uid = '\0';
		return;
	}

	snprintf(uid, sizeof(uid), "%c%d", uid_type, result);
	add_var_cntx(trig->var_list, varname, uid, 0);
}

// поиск всех чаров с лд
void charuidall_var(void * /*go*/, Script * /*sc*/, Trigger *trig, char *cmd) {
	char arg[kMaxInputLength], varname[kMaxInputLength];
	char who[kMaxInputLength], uid[kMaxInputLength];
	char uid_type = UID_CHAR_ALL;

	int result = -1;

	three_arguments(cmd, arg, varname, who);

	if (!*varname) {
		trig_log(trig, fmt::format("charuidall w/o an arg, команда: '{}'", cmd));
		return;
	}

	if (!*who) {
		trig_log(trig, fmt::format("charuidall name is missing, команда: '{}'", cmd));
		return;
	}
	for (const auto &tch : character_list) {
		if (tch->IsNpc()) {
			continue;
		}
		if (str_cmp(who, GET_NAME(tch))) {
			continue;
		}
		if (tch->in_room != kNowhere) {
			result = tch->get_uid();
			break;
		}
	}
	if (result <= -1) {
//		sprintf(buf2, "charuidld target not found, name: '%s'", who);
//		trig_log(trig, buf2);
		*uid = '\0';
		return;
	}
	snprintf(uid, sizeof(uid), "%c%d", uid_type, result);
	add_var_cntx(trig->var_list, varname, uid, 0);
}


// * Поиск мобов для calcuidall_var.
std::string ListAllMobsByVnum(MobVnum vnum) {
	Characters::list_t mobs;
	std::string str;
	std::stringstream ss;

	character_list.get_mobs_by_vnum(vnum, mobs);
	if (mobs.empty()) {
		return "";
	} else {
		for (const auto &mob : mobs) {
			ss << UID_CHAR << mob->get_uid() << " ";
		}
	}
	str = ss.str();
	str.pop_back();
	return str;
}

// * Поиск предметов для calcuidall_var.
std::string ListAllObjsByVnum(MobVnum mvn) {
	std::string str;
	std::stringstream ss;

	world_objects.foreach_with_vnum(mvn, [&ss](const ObjData::shared_ptr &i) {
		ss << UID_OBJ << i->get_uid() << " ";
	});
	if (!ss.str().empty()) {
		str = ss.str();
		str.pop_back();
	}
	return str;
}

// * Копи-паст с calcuid_var для возврата строки со всеми найденными уидами мобов/предметов (до 25ти вхождений).
void calcuidall_var(void * /*go*/, Script * /*sc*/, Trigger *trig, int/* type*/, char *cmd) {
	char arg[kMaxTrglineLength], varname[kMaxTrglineLength];
	char *t, str_vnum[kMaxInputLength], what[kMaxInputLength];
	int vnum;
	std::string uid;
	std::string  result;

	uid[0] = '\0';
	t = two_arguments(cmd, arg, varname);
	two_arguments(t, str_vnum, what);

	if (!*varname) {
		trig_log(trig, fmt::format("calcuidall w/o an arg, команда: '{}'", cmd));
		return;
	}

	if (!*str_vnum || (vnum = atoi(str_vnum)) == 0) {
		trig_log(trig, fmt::format("calcuidall invalid VNUM arg, команда: '{}'", cmd));
		return;
	}

	if (!*what) {
		trig_log(trig, fmt::format("calcuidall exceed TYPE arg, команда: '{}'", cmd));
		return;
	}

	if (!str_cmp(what, "mob")) {
		result = ListAllMobsByVnum(vnum);
	} else if (!str_cmp(what, "obj")) {
		result = ListAllObjsByVnum(vnum);
	} else {
		trig_log(trig, fmt::format("calcuidall unknown TYPE arg, команда: '{}'", cmd));
		return;
	}

	if (result.empty()) {
		trig_log(trig, fmt::format("calcuidall target not found '{}'", vnum));
		return;
	}
	add_var_cntx(trig->var_list, varname, result, 0);
}

/*
 * processes a script return command.
 * returns the new value for the script to return.
 */
int process_return(Trigger *trig, char *cmd) {
	char arg1[kMaxInputLength], arg2[kMaxInputLength];

	two_arguments(cmd, arg1, arg2);

	if (!*arg2) {
		trig_log(trig, fmt::format("return w/o an arg, команда: '{}'", cmd));
		return 1;
	}

	return atoi(arg2);
}

void ClearContextVar(Trigger *trig,char *cmd) {
	char arg[kMaxInputLength], *var;
	int id;

	var = one_argument(cmd, arg);

	if (!*var) {
		trig_log(trig, fmt::format("clearcontext w/o an arg, команда: '{}'", cmd));
		return;
	}
	id = atoi(var);

	if (id == 0) {
		trig_log(trig, fmt::format("clearcontext попытка удалить в 0 контексте, команда: '{}'", cmd));
		return;
	}
	std::erase_if(worlds_vars, [id](const TriggerVar &vd) { return (vd.context == id); });
}

/*
 * removes a variable from the global vars of sc,
 * or the local vars of trig if not found in global list.
 */
void process_unset(Script *sc, Trigger *trig, char *cmd) {
	// var -- это весь остаток строки после имени команды, а не первое слово,
	// и регистр у него не понижается: one_argument правит только first_arg.
	std::string var(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(var, var);

	if (var.empty()) {
		trig_log(trig, fmt::format("unset w/o an arg, команда: '{}'", cmd));
		return;
	}

	if (!remove_var_cntx(worlds_vars, var, trig->context))
		if (!remove_var_cntx(sc->global_vars, var, trig->context))
			remove_var_cntx(trig->var_list, var, 0);
}

/*
 * copy a locally owned variable to the globals of another script
 *     'remote <variable_name> <uid>'
 */
void process_remote(Script *sc, Trigger *trig, char *cmd) {
	Script *sc_remote = nullptr;
	long uid, context;
	RoomData *room;
	CharData *mob;
	ObjData *obj;

	std::string rest(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(rest, rest);    // имя команды нам не нужно
	const std::string var_name = utils::ExtractFirstArgumentLower(rest, rest);
	const std::string uid_str = utils::ExtractFirstArgumentLower(rest, rest);

	if (var_name.empty() || uid_str.empty()) {
		trig_log(trig, fmt::format("remote: invalid arguments, команда: '{}'", cmd));
		return;
	}

	// find the locally owned variable
	auto vd = find_var_cntx(trig->var_list, var_name, 0);
	if (vd.name.empty())
		vd = find_var_cntx(sc->global_vars, var_name, trig->context);

	if (vd.name.empty()) {
		trig_log(trig, fmt::format("local var '{}' not found in remote call", var_name));
		return;
	}

	// find the target script from the uid number
	uid = atoi(uid_str.c_str() + 1);
	if (uid <= 0) {
		trig_log(trig, fmt::format("remote: illegal uid '{}'", uid_str));
		return;
	}

	// for all but PC's, context comes from the existing context.
	// for PC's, context is 0 (global)
//  context = vd->context;
// Контекст можно брать как vd->context или sc->context
// Если брать vd->context, то теряем контекст при переносе локальной переменной
// Если брать sc->context, то по-моему получится правильней, а именно:
// Для локальной переменной контекст значения не играет, т.о.
// если есть желание перенести локальную переменную заранее установите
// контекст в 0. Для глобальной переменной переменная с контекстом 0
// "покрывает" отсутствующие контексты
	context = trig->context;

	if ((room = get_room(uid_str.c_str()))) {
		sc_remote = SCRIPT(room).get();
	} else if ((mob = get_char(uid_str.c_str()))) {
		sc_remote = SCRIPT(mob).get();
		if (!mob->IsNpc()) {
			context = 0;
		}
	} else if ((obj = get_obj(uid_str.c_str()))) {
		sc_remote = obj->get_script().get();
	} else {
		trig_log(trig, fmt::format("remote: uid '{}' invalid", uid));
		return;
	}

	if (sc_remote == nullptr) {
		return;        // no script to assign
	}

	add_var_cntx(sc_remote->global_vars, vd.name, vd.value, context);
}

/*
 * command-line interface to rdelete
 * named vdelete so people didn't think it was to delete rooms
 */
void do_vdelete(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	//  struct TriggerVar *vd, *vd_prev=NULL;
	Script *sc_remote = nullptr;
	long uid; //, context;
	RoomData *room;
	CharData *mob;
	ObjData *obj;

	std::string rest(argument ? argument : "");
	const std::string var_name = utils::ExtractFirstArgumentLower(rest, rest);
	const std::string uid_str = utils::ExtractFirstArgumentLower(rest, rest);

	if (var_name.empty() || uid_str.empty()) {
		SendMsgToChar("Usage: vdelete <variablename> <id>\r\n", ch);
		return;
	}

	// find the target script from the uid number
	uid = atoi(uid_str.c_str() + 1);
	if (uid <= 0) {
		SendMsgToChar("vdelete: illegal id specified.\r\n", ch);
		return;
	}

	if ((room = get_room(uid_str.c_str()))) {
		sc_remote = SCRIPT(room).get();
	} else if ((mob = get_char(uid_str.c_str()))) {
		sc_remote = SCRIPT(mob).get();
	} else if ((obj = get_obj(uid_str.c_str()))) {
		sc_remote = obj->get_script().get();
	} else {
		SendMsgToChar("vdelete: cannot resolve specified id.\r\n", ch);
		return;
	}

	if ((sc_remote == nullptr) || (sc_remote->global_vars.empty())) {
		SendMsgToChar("That id represents no global variables.\r\n", ch);
		return;
	}

	// find the global
	if (remove_var_cntx(sc_remote->global_vars, var_name, 0)) {
		SendMsgToChar("Deleted.\r\n", ch);
	} else {
		SendMsgToChar("That variable cannot be located.\r\n", ch);
	}
}

/*
 * delete a variable from the globals of another script
 *     'rdelete <variable_name> <uid>'
 */
void process_rdelete(Script * /*sc*/, Trigger *trig, char *cmd) {
	//  struct TriggerVar *vd, *vd_prev=NULL;
	Script *sc_remote = nullptr;
	long uid; //, context;
	RoomData *room;
	CharData *mob;
	ObjData *obj;

	std::string rest(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(rest, rest);    // имя команды нам не нужно
	const std::string var_name = utils::ExtractFirstArgumentLower(rest, rest);
	const std::string uid_str = utils::ExtractFirstArgumentLower(rest, rest);

	if (var_name.empty() || uid_str.empty()) {
		trig_log(trig, fmt::format("rdelete: invalid arguments, команда: '{}'", cmd));
		return;
	}

	// find the target script from the uid number
	uid = atoi(uid_str.c_str() + 1);
	if (uid <= 0) {
		trig_log(trig, fmt::format("rdelete: illegal uid '{}'", uid_str));
		return;
	}

	if ((room = get_room(uid_str.c_str()))) {
		sc_remote = SCRIPT(room).get();
	} else if ((mob = get_char(uid_str.c_str()))) {
		sc_remote = SCRIPT(mob).get();
	} else if ((obj = get_obj(uid_str.c_str()))) {
		sc_remote = obj->get_script().get();
	} else {
		trig_log(trig, fmt::format("remote: uid '{}' invalid", uid));
		return;
	}

	if (sc_remote == nullptr) {
		return;        // no script to delete a trigger from
	}
	if (sc_remote->global_vars.empty()) {
		return;        // no script globals
	}

	// find the global
	remove_var_cntx(sc_remote->global_vars, var_name, trig->context);
}

// * makes a local variable into a global variable
void process_global(Script *sc, Trigger *trig, char *cmd, long id) {
	// var -- это весь остаток строки после имени команды, а не первое слово,
	// и регистр у него не понижается: one_argument правит только first_arg.
	std::string var(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(var, var);

	if (var.empty()) {
		trig_log(trig, fmt::format("global w/o an arg, команда: '{}'", cmd));
		return;
	}

	auto vd = find_var_cntx(trig->var_list, var, 0);

	if (vd.name.empty()) {
		trig_log(trig, fmt::format("local var '{}' not found in global call", var));
		return;
	}

	add_var_cntx(sc->global_vars, vd.name, vd.value, id);
	remove_var_cntx(trig->var_list, vd.name, 0);
}

// * makes a local variable into a world variable
void process_worlds(Script * /*sc*/, Trigger *trig, char *cmd, long id) {
	// var -- это весь остаток строки после имени команды, а не первое слово,
	// и регистр у него не понижается: one_argument правит только first_arg.
	std::string var(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(var, var);

	if (var.empty()) {
		trig_log(trig, fmt::format("worlds w/o an arg, команда: '{}'", cmd));
		return;
	}

	auto vd = find_var_cntx(trig->var_list, var, 0);

	if (vd.name.empty()) {
		trig_log(trig, fmt::format("local var '{}' not found in worlds call", var));
		return;
	}

	add_var_cntx(worlds_vars, vd.name, vd.value, id);
	remove_var_cntx(trig->var_list, vd.name, 0);
}

// set the current context for a script
void process_context(Script * /*sc*/, Trigger *trig, char *cmd) {
	// var -- это весь остаток строки после имени команды, а не первое слово,
	// и регистр у него не понижается: one_argument правит только first_arg.
	std::string var(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(var, var);

	if (var.empty()) {
		trig_log(trig, fmt::format("context w/o an arg, команда: '{}'", cmd));
		return;
	}
	trig->context = atol(var.c_str());
}

// extract <имя переменной> <номер> <текст> -- кладёт в переменную N-е слово текста
void extract_value(Script * /*sc*/, Trigger *trig, char *cmd) {
	std::string rest(cmd ? cmd : "");
	utils::ExtractFirstArgumentLower(rest, rest);    // имя команды нам не нужно
	const std::string to = utils::ExtractFirstArgumentLower(rest, rest);

	const int num = atoi(rest.c_str());
	if (num < 1) {
		trig_log(trig, "extract number < 1!");
		return;
	}
	utils::ExtractFirstArgumentLower(rest, rest);    // сам номер уже прочитан выше

	std::string word;
	for (int i = 0; i < num; ++i) {
		word = utils::ExtractFirstArgumentLower(rest, rest);
	}

	add_var_cntx(trig->var_list, to, word, 0);
}

//  This is the core driver for scripts.
//  define this if you want measure time of you scripts
int timed_script_driver(void *go, Trigger *trig, int type, int mode);

int script_driver(void *go, Trigger *trig, int type, int mode) {
	int timewarning = 50; //  в текущий момент миллисекунды
	int return_code;

	CharacterLinkDrop = false;
	const auto vnum = GET_TRIG_VNUM(trig);

	auto now = std::chrono::system_clock::now();
	auto now_ms = std::chrono::time_point_cast<std::chrono::milliseconds>(now);
	auto start = now_ms.time_since_epoch();

	return_code = timed_script_driver(go, trig, type, mode);
	now = std::chrono::system_clock::now();
	now_ms = std::chrono::time_point_cast<std::chrono::milliseconds>(now);
	auto end = now_ms.time_since_epoch();

	long timediff = end.count() - start.count();
	if (timediff > timewarning) { 
		mudlog(fmt::format("[TrigVNum: {}] : work time overflow {} ms, warning > {} ms.",
						   vnum, timediff, timewarning), BRF, -1, ERRLOG, true);
	}
	// Stop time
	return return_code;
}

void do_dg_add_currency(void * /*go*/, Script * /*sc*/, Trigger *trig, int/* script_type*/, char *cmd) {
	CharData *ch = nullptr;
	char junk[kMaxInputLength];
	char charname[kMaxInputLength], cur_id[kMaxInputLength], value_c[kMaxInputLength];

	half_chop(cmd, junk, cmd);
	half_chop(cmd, charname, cmd);
	half_chop(cmd, cur_id, cmd);
	half_chop(cmd, value_c, cmd);

	if (!*charname || !*cur_id || !*value_c) {
		trig_log(trig, "dg_addcurrency usage: <target> <currency_id> <value>");
		return;
	}
	const auto *cur = &currencies::FindByTextIdNoCase(cur_id);
	if (cur->GetId() < 0) {
		trig_log(trig, fmt::format("dg_addcurrency: unknown currency '{}'!", cur_id));
		return;
	}
	ch = get_char(charname);
	if (!ch) {
		trig_log(trig, "dg_addcurrency: cannot locate target!");
		return;
	}
	const long added = currencies::AddHand(*ch, cur->GetTextId(), atoi(value_c));
	LogTriggerCurrency(ch, *cur, added, trig);
}

int timed_script_driver(void *go, Trigger *trig, int type, int mode) {
	static int depth = 0;
	int ret_val = 1, stop = false;
	char cmd[kMaxTrglineLength];
	Script *sc = 0;
	unsigned long loops = 0;
	Trigger *prev_trig;

	curr_trig_vnum = GET_TRIG_VNUM(trig);
	void mob_command_interpreter(CharData *ch, char *argument, Trigger *trig);
	void obj_command_interpreter(ObjData *obj, char *argument, Trigger *trig);
	void wld_command_interpreter(RoomData *room, char *argument, Trigger *trig);

	if (depth > kMaxScriptDepth) {
		trig_log(trig, "Triggers recursed beyond maximum allowed depth.");
		return ret_val;
	}

	switch (type) {
		case MOB_TRIGGER: sc = SCRIPT((CharData *) go).get();
			break;

		case OBJ_TRIGGER: sc = ((ObjData *) go)->get_script().get();
			break;

		case WLD_TRIGGER: sc = SCRIPT((RoomData *) go).get();
			break;
	}
	if (trig->get_attach_type() != type) {
		log("SCRIPTDRIVER: типы триггеров отличаются, триггер %d ", trig_index[trig->get_rnum()]->vnum);
	}
	if (!sc) {
		log("SCRIPTDRIVER: SC отсутсвует триггер %d ", trig_index[trig->get_rnum()]->vnum);
		return ret_val;
	}

	if (sc->is_purged()) {
		return ret_val;
	}
	// issue #3523: моб выведен из игрового мира (extract_char выставил
	// in_room == kNowhere) -- триггер на нём не выполняем. Признак надёжнее
	// устаревшего флага purged (оставлен лишь для совместимости).
	if (type == MOB_TRIGGER && static_cast<CharData *>(go)->in_room == kNowhere) {
		return ret_val;
	}

	prev_trig = cur_trig;
	cur_trig = trig;

	depth++;
	last_trig_vnum = GET_TRIG_VNUM(trig);

	if (mode == TRIG_NEW) {
		GET_TRIG_DEPTH(trig) = 1;
		GET_TRIG_LOOPS(trig) = 0;
		trig->context = 0;
	}
	
	cmdlist_element::shared_ptr cl;

	switch  (mode) {
		case TRIG_NEW: cl = *trig->cmdlist;
		break;
		case TRIG_CONTINUE: cl =  trig->wait_line->next;
		break;
		case TRIG_FROM_LINE: cl = trig->curr_line;
		break;
		
	}
	for (; !stop && cl && trig && GET_TRIG_DEPTH(trig) && !trig->is_halted(); cl = cl ? cl->next : cl) { 
//		log("Drive go <%s>",cl->cmd.c_str());
		last_trig_line_num = cl->line_num;
		trig->curr_line = cl;
		// Скрипт тронул игрока, ушедшего в ЛД (флаг ставит разбор его UID, см.
		// find_replacement) -- дальше не идем. Записи об этом нет намеренно: условие
		// штатное и частое, любой случайный триггер на вещи такого игрока дает его на
		// каждом ходу DG, а errlog -- место для беды. Прежние строки оставлены ниже
		// закомментированными во всех семи проверках: нужна отладка -- раскомментировать.
		if (CharacterLinkDrop) {
			//mudlog(fmt::format("[TrigVnum: {}] Character in LinkDrop in 'Drive go'.", last_trig_vnum), BRF, -1, ERRLOG, true);
			break;
		}
		const char *p = nullptr;
		for (p = cl->cmd.c_str(); !stop && trig && *p && isspace(*p); p++);
		// Пустая строка -- не команда. Триггер без тела (в мире такие есть: 75303 "[m03]
		// родился коварный карлик") дает ровно одну такую строку, и она доезжала до
		// интерпретатора команд -- в сислог на каждый ресет шло "Unknown mob cmd: ''".
		if (!*p || *p == '*' || *p == '/')    // empty line or comment
		{
			continue;
		} else if (!strncmp(p, "if ", 3)) {
			if (process_if(p + 3, go, sc, trig, type)) {
				GET_TRIG_DEPTH(trig)++;
			} else {
				cl = find_else_end(trig, cl, go, sc, type);
			}
			if (CharacterLinkDrop) {
				//mudlog(fmt::format("[TrigVnum: {}] Character in LinkDrop.\r\n", last_trig_vnum), BRF, -1, ERRLOG, true);
				break;
			}
		} else if (!strncmp(p, "elseif ", 7) || !strncmp(p, "else", 4)) {
			cl = find_end(trig, cl);
			GET_TRIG_DEPTH(trig)--;
			if (CharacterLinkDrop) {
				//mudlog(fmt::format("[TrigVnum: {}] Character in LinkDrop.\r\n", last_trig_vnum), BRF, -1, ERRLOG, true);
				break;
			}
		} else if (!strncmp(p, "while ", 6)) {
			const auto temp = find_done(trig, cl);
			if (process_if(p + 6, go, sc, trig, type)) {
				if (temp) {
					temp->original = cl;
				}
			} else {
				cl = temp;
			}
			if (CharacterLinkDrop) {
				//mudlog(fmt::format("[TrigVnum: {}] Character in LinkDrop.\r\n", last_trig_vnum), BRF, -1, ERRLOG, true);
				break;
			}
		} else if (!strncmp(p, "foreach ", 8)) {
			const auto temp = find_done(trig, cl);
			if (process_foreach_begin(p + 8, go, sc, trig, type)) {
				if (temp) {
					temp->original = cl;
				}
			} else {
				cl = temp;
			}
			if (CharacterLinkDrop) {
				//mudlog(fmt::format("[TrigVnum: {}] Character in LinkDrop.\r\n", last_trig_vnum), BRF, -1, ERRLOG, true);
				break;
			}
		} else if (!strncmp(p, "switch ", 7)) {
			cl = find_case(trig, cl, go, sc, type, p + 7);
			if (CharacterLinkDrop) {
				//mudlog(fmt::format("[TrigVnum: {}] Character in LinkDrop.\r\n", last_trig_vnum), BRF, -1, ERRLOG, true);
				break;
			}
		} else if (!strncmp(p, "end", 3)) {
			GET_TRIG_DEPTH(trig)--;
		} else if (!strncmp(p, "done", 4)) {
			if (*p == 'c') {
				const auto temp = find_done(trig, cl);
				if (temp) {
					cl->original = temp->original;
				}
			}
			if (cl->original) {
				auto orig_cmd = cl->original->cmd.c_str();
				while (*orig_cmd && isspace(*orig_cmd)) {
					orig_cmd++;
				}

				if ((*orig_cmd == 'w' && process_if(orig_cmd + 6, go, sc, trig, type))
					|| (*orig_cmd == 'f' && process_foreach_done(orig_cmd + 8, go, sc, trig, type))) {
					cl = cl->original;
					loops++;
					GET_TRIG_LOOPS(trig)++;

					if (loops == 30) {
						char wait_cmd[] = "wait 1";
						process_wait(go, trig, type, wait_cmd, cl);
						depth--;
						cur_trig = prev_trig;
						return ret_val;
					}
					if (GET_TRIG_LOOPS(trig) == 500) {
						trig_log(trig, "looping 500 times.", LGH);
					}
					if (GET_TRIG_LOOPS(trig) == 1000) {
						trig_log(trig, "looping 1000 times.", DEF);
					}
					if (GET_TRIG_LOOPS(trig) >= 10000) {
						trig_log(trig, fmt::format("looping 10000 times, cancelled"));
						loops = 0;
						cl = find_done(trig, cl);
					}
				}
			}
		} else if (!strncmp(p, "break", 5)) {
			cl = find_done(trig, cl);
		} else if (!strncmp(p, "continue", 8)) {
			cl = find_continue_done(trig, cl);
		} else if (!strncmp(p, "case", 4) || !strncmp(p, "default", 7))
			// Do nothing, this allows multiple cases to a single instance.
			// "default" попал сюда вместе с "case": прыжок по switch его понимает
			// (find_case), но провал из предыдущей ветки без break доводил саму строку
			// до интерпретатора команд -- в комнатном триггере это "Unknown world cmd:
			// 'default'". Таких строк в мире 811, и мобий лог ниже закричал бы на каждой.
		{
		} else {
			var_subst(go, sc, trig, type, p, cmd, sizeof(cmd));
			if (CharacterLinkDrop) {
				//mudlog(fmt::format("[TrigVnum: {}] Character in LinkDrop.\r\n", last_trig_vnum), BRF, -1, ERRLOG, true);
				break;
			}
			if (IsFieldCallStatement(p)) {
				// Поле уже отработало внутри var_subst; возвращенное значение не команда.
			} else if (IsBlankAfterSubst(cmd)) {
				// После подстановки от строки ничего не осталось -- исполнять нечего.
			} else if (!strncmp(cmd, "eval ", 5)) {
				process_eval(go, sc, trig, type, cmd);
			} else if (!strncmp(cmd, "nop ", 4) || !str_cmp(cmd, "nop")) { ;
				// nop: do nothing. Пробел в образце требовал аргумента, и одинокий "nop"
				// (в мире три таких) проваливался в интерпретатор как неизвестная команда.
			} else if (!strncmp(cmd, "add_stuf_zone ", 14)) {
				add_stuf_zone(trig, cmd);
			} else if (!strncmp(cmd, "extract ", 8)) {
				extract_value(sc, trig, cmd);
			} else if (!strncmp(cmd, "makeuid ", 8)) {
				makeuid_var(go, sc, trig, type, cmd);
			} else if (!strncmp(cmd, "calcuid ", 8)) {
				calcuid_var(go, trig, type, cmd);
			} else if (!strncmp(cmd, "calcuidall ", 11)) {
				calcuidall_var(go, sc, trig, type, cmd);
			} else if (!strncmp(cmd, "charuid ", 8)) {
				charuid_var(go, sc, trig, cmd);
			} else if (!strncmp(cmd, "charuidall ", 11)) {
				charuidall_var(go, sc, trig, cmd);
			} else if (!strncmp(cmd, "halt", 4)) {
				if (process_halt(trig, cmd)) {
					break;
				}
			} else if (!strncmp(cmd, "dgcast ", 7)) {
				do_dg_cast(go, trig, type, cmd);
				if (type == MOB_TRIGGER
						&& (static_cast<CharData *>(go)->purged()
							|| static_cast<CharData *>(go)->in_room == kNowhere)) {
					depth--;
					cur_trig = prev_trig;
					return ret_val;
				}
			} else if (!strncmp(cmd, "dgaffect ", 9)) {
				do_dg_affect(go, sc, trig, type, cmd);
			} else if (!strncmp(cmd, "global ", 7)) {
				process_global(sc, trig, cmd, trig->context);
			} else if (!strncmp(cmd, "addcurrency ", 12)) {
				do_dg_add_currency(go, sc, trig, type, cmd);
			} else if (!strncmp(cmd, "bonus ", 6)) {
				Bonus::dg_do_bonus(cmd + 6);
			} else if (!strncmp(cmd, "worldecho ", 10)) {
				do_worldecho(cmd + 10);
			} else if (!strncmp(cmd, "worlds ", 7)) {
				process_worlds(sc, trig, cmd, trig->context);
			} else if (!strncmp(cmd, "context ", 8)) {
				process_context(sc, trig, cmd);
			} else if (!strncmp(cmd, "remote ", 7)) {
				process_remote(sc, trig, cmd);
			} else if (!strncmp(cmd, "rdelete ", 8)) {
				process_rdelete(sc, trig, cmd);
			} else if (!strncmp(cmd, "return ", 7)) {
				ret_val = process_return(trig, cmd);
			} else if (!strncmp(cmd, "set ", 4)) {
				process_set(sc, trig, cmd);
			} else if (!strncmp(cmd, "unset ", 6)) {
				process_unset(sc, trig, cmd);
			} else if (!strncmp(cmd, "clearcontext ", 13)) {
				ClearContextVar(trig, cmd);
			} else if (!strncmp(cmd, "log ", 4)) {
				trig_log(trig, cmd + 4);
			} else if (!strncmp(cmd, "syslog ", 7)) {
				log("TRIGGER LOG (Trigger: %s, VNum: %i) : %s", GET_TRIG_NAME(trig), GET_TRIG_VNUM(trig), cmd + 7);
			} else if (!strncmp(cmd, "wait ", 5)) {
				// Триггер удара оружием идет посреди расчета урона: после wait цели может уже не
				// быть. Поэтому wait в нем не откладывает, а заканчивает триггер обычным путем
				// (со сбросом глубины -- иначе триггер больше не запустится), issue #4354.
				if (type == OBJ_TRIGGER && IS_SET(GET_TRIG_TYPE(trig), OTRIG_WEAPON_HIT)) {
					mudlog(fmt::format("&YВНИМАНИЕ&G wait в триггере удара оружием '{}' (VNUM={}): код после wait не выполняется.",
									   GET_TRIG_NAME(trig), GET_TRIG_VNUM(trig)),
						   BRF, kLvlBuilder, ERRLOG, true);
					stop = true;
					continue;
				}
				process_wait(go, trig, type, cmd, cl);
				depth--;
				cur_trig = prev_trig;
				return ret_val;
			} else if (!strncmp(cmd, "attach ", 7)) {
				process_attach(go, sc, trig, type, cmd);
			} else if (!strncmp(cmd, "detach ", 7)) {
				trig = process_detach(go, sc, trig, type, cmd);
			} else if (!strncmp(cmd, "run ", 4)) {
				process_run(go, &sc, &trig, type, cmd, &ret_val);
				if (!trig || !sc) {
					depth--;
					cur_trig = prev_trig;
					return ret_val;
				}
				stop = ret_val;
			} else if (!strncmp(cmd, "exec ", 5)) {
				process_run(go, &sc, &trig, type, cmd, &ret_val);
				if (!trig || !sc) {
					depth--;
					cur_trig = prev_trig;
					return ret_val;
				}\

			} else if (!strncmp(cmd, "arena_round", 11)) {
				process_arena_round(trig, cmd);
			} else if (!strncmp(cmd, "version", 7)) {
				mudlog(DG_SCRIPT_VERSION, BRF, kLvlBuilder, SYSLOG, true);
			} else {
				switch (type) {
					case MOB_TRIGGER:
						//last_trig_vnum = GET_TRIG_VNUM(trig);
						mob_command_interpreter((CharData *) (go), cmd, trig);
						break;

					case OBJ_TRIGGER:
						//last_trig_vnum = GET_TRIG_VNUM(trig);
						obj_command_interpreter((ObjData *) go, cmd, trig);
						break;

					case WLD_TRIGGER:
						//last_trig_vnum = GET_TRIG_VNUM(trig);
						wld_command_interpreter((RoomData *) go, cmd, trig);
						break;
				}
			}
			// issue #3523: если команда повесила на триггер wait (моб в стане),
			// выходим из script_driver -- событие позже повторит ту же строку
			// (TRIG_FROM_LINE). Без этого остаток триггера отработал бы вхолостую.
			if (trig && GET_TRIG_WAIT(trig).time_remaining > 0) {
				depth--;
				cur_trig = prev_trig;
				return ret_val;
			}
			if (trig && trig->is_halted())
				break;
			if (sc->is_purged()
					|| (type == MOB_TRIGGER
						&& (static_cast<CharData *>(go)->purged()
							|| static_cast<CharData *>(go)->in_room == kNowhere))) {
				depth--;
				cur_trig = prev_trig;
				return ret_val;
			}
		}
	}

	if (trig) {
		trig->clear_var_list();
		GET_TRIG_DEPTH(trig) = 0;
		if (trig->is_runned) {
			sc->remove_trigger(trig);
		}
	}

	depth--;
	cur_trig = prev_trig;
	return ret_val;
}

void do_worldecho(char *msg) {
	for (auto d = descriptor_list; d; d = d->next) {
		if (d->state == EConState::kPlaying) {
			SendMsgToChar(d->character.get(), "%s\r\n", msg);
		}
	}
}

void do_tlist(CharData *ch, char *argument, int cmd, int/* subcmd*/) {
	int first, last, nr, found = 0;

	std::string rest(argument ? argument : "");
	const std::string first_arg = utils::ExtractFirstArgumentLower(rest, rest);
	const std::string last_arg = utils::ExtractFirstArgumentLower(rest, rest);

	if (first_arg.empty()) {
		SendMsgToChar("Usage: tlist <начальный номер или зона> [<конечный номер>]\r\n", ch);
		return;
	}

	// Один аргумент -- номер зоны: листаем все её триггеры (vnum / 100 == зона).
	// Два аргумента -- диапазон vnum [first, last].
	first = atoi(first_arg.c_str());
	if (!last_arg.empty()) {
		last = atoi(last_arg.c_str());
	} else {
		first *= 100;
		last = first + 99;
	}

	if ((first < 0) || (first > kMaxProtoNumber) || (last < 0) || (last > kMaxProtoNumber)) {
		SendMsgToChar(fmt::format("Значения должны быть между 0 и {}.\n\r", kMaxProtoNumber), ch);
		return;
	}

	if (first > last) {
		SendMsgToChar("Второе значение должно быть больше первого.\n\r", ch);
		return;
	}

	if (first + 200 < last) {
		SendMsgToChar("Максимальный показываемый промежуток - 200.\n\r", ch);
		return;
	}

	// Билдеру доступна только его зона (сравниваем по зоне vnum, а не по сырому аргументу).
	if (!privilege::HasPrivilege(ch, std::string(cmd_info[cmd].command), 0, 0, false)
		&& (GET_OLC_ZONE(ch) != first / 100 || GET_OLC_ZONE(ch) != last / 100)) {
		SendMsgToChar("Чаво?\r\n", ch);
		return;
	}

	// trig_index отсортирован по vnum -- бинарным поиском находим первый триггер
	// с vnum >= first, а не сканируем все >16k триггеров последовательно.
	const auto start = std::lower_bound(trig_index, trig_index + top_of_trigt, first,
		[](const IndexData *trig, int vnum) { return trig->vnum < vnum; });
	nr = start - trig_index;

	std::string pagebuf;
	for (; nr < top_of_trigt && (trig_index[nr]->vnum <= last); nr++) {
		std::string out;
		out += fmt::format("{:2}) [{:5}] {:<50} ", ++found,
						   trig_index[nr]->vnum, trig_index[nr]->proto->get_name());
		if (trig_index[nr]->proto->get_attach_type() == MOB_TRIGGER) {
			out += "[MOB] ";
			out += sprintbit(trig_index[nr]->proto->get_trigger_type(), trig_types);
		}
		if (trig_index[nr]->proto->get_attach_type() == OBJ_TRIGGER) {
			out += "[OBJ] ";
			out += sprintbit(GET_TRIG_TYPE(trig_index[nr]->proto), otrig_types);
		}
		if (trig_index[nr]->proto->get_attach_type() == WLD_TRIGGER) {
			out += "[WLD] ";
			out += sprintbit(GET_TRIG_TYPE(trig_index[nr]->proto), wtrig_types);
		}
		out += "\r\nПрикреплен к: ";
		if (!owner_trig[trig_index[nr]->vnum].empty()) {
			for (auto it = owner_trig[trig_index[nr]->vnum].begin(); it != owner_trig[trig_index[nr]->vnum].end();
				 ++it) {
//				out += "[";
				std::string out_tmp = "";
				for (const auto trigger_vnum : it->second) {
					out_tmp += fmt::format("{} ", trigger_vnum);
				}
				if (it->first != -1) {
					out += "attach из " + std::to_string(it->first) + " к: ";
				}
				out += out_tmp;// + "]";
			}
			out += "\r\n";
		} else {
			out += "-\r\n";
		}
		pagebuf += out;
	}

	if (!found) {
		SendMsgToChar("В этом промежутке триггеров нет.\n\r", ch);
	} else {
		page_string(ch->desc, pagebuf);
	}
}

void do_tstat(CharData *ch, char *argument, int cmd, int/* subcmd*/) {
	int vnum, rnum;
	char str[kMaxInputLength];
	bool need_number = false;

	half_chop(argument, str, argument);

	if (!str_cmp(str, "-n")) {
		need_number = true;
		snprintf(str, sizeof(str), "%s", argument);
	}
	auto first = atoi(str);
	if (!(privilege::HasPrivilege(ch, std::string(cmd_info[cmd].command), 0, 0, false)) && (GET_OLC_ZONE(ch) != first / 100)) {
		SendMsgToChar("Чаво?\r\n", ch);
		return;
	}
	if (*str) {
		vnum = atoi(str);
		rnum = GetTriggerRnum(vnum);
		if (rnum < 0) {
			SendMsgToChar("That vnum does not exist.\r\n", ch);
			return;
		}

		do_stat_trigger(ch, trig_index[rnum]->proto, need_number);
	} else
		SendMsgToChar("Usage: tstat [-n] <vnum>\r\n", ch);
}

// read a line in from a file, return the number of entities read
int fgetline(FILE *file, char *p) {
	int count = 0;

	do {
		*p = fgetc(file);
		if (*p != '\n' && !feof(file)) {
			p++;
			count++;
		}
	} while (*p != '\n' && !feof(file));

	if (*p == '\n')
		*p = '\0';

	return count;
}

// load in a character's saved variables
void read_saved_vars(CharData *ch) {
	FILE *file;
	long context;
	char fn[127];
	char input_line[1024], *p;
	char varname[32], *v;
	char context_str[16], *c;

	// find the file that holds the saved variables and open it
	get_filename(GET_NAME(ch), fn, sizeof(fn), kScriptVarsFile);
	file = fopen(fn, "r");

	// if we failed to open the file, return
	if (!file) {
		return;
	}

	// walk through each line in the file parsing variables
	do {
		if (fgetline(file, input_line) > 0) {
			p = input_line;
			v = varname;
			c = context_str;
			skip_spaces(&p);
			while (*p && *p != ' ' && *p != '\t')
				*v++ = *p++;
			*v = '\0';
			skip_spaces(&p);
			while (*p && *p != ' ' && *p != '\t')
				*c++ = *p++;
			*c = '\0';
			skip_spaces(&p);

			context = atol(context_str);
			add_var_cntx(SCRIPT(ch)->global_vars, varname, p, context);
		}
	} while (!feof(file));

	// close the file and return
	fclose(file);
}

// save a characters variables out to disk
void save_char_vars(CharData *ch) {
	FILE *file;
	char fn[127];

	if (ch->IsNpc())
		return;
	if (ch->script->global_vars.empty())
		return;
	get_filename(GET_NAME(ch), fn, sizeof(fn), kScriptVarsFile);
	std::remove(fn);
	file = fopen(fn, "wt");
	for (auto vars: ch->script->global_vars) {
		if (vars.name[0] != '-')    // don't save if it begins with -
			fprintf(file, "%s %ld %s\n", vars.name.c_str(), vars.context, vars.value.c_str());
	}
	fclose(file);
}

class TriggerRemoveObserverI : public TriggerEventObserver {
 public:
	TriggerRemoveObserverI(TriggersList::iterator *owner) : m_owner(owner) {}

	virtual void notify(Trigger *trigger) override;

 private:
	TriggersList::iterator *m_owner;
};

void TriggerRemoveObserverI::notify(Trigger *trigger) {
	m_owner->remove_event(trigger);
}

TriggersList::iterator::iterator(TriggersList *owner, const IteratorPosition position)
	: m_owner(owner), m_removed_trigger(nullptr) {
	m_iterator = position == BEGIN ? m_owner->m_list.begin() : m_owner->m_list.end();
	setup_observer();
}

TriggersList::iterator::iterator(const iterator &rhv)
	: m_owner(rhv.m_owner), m_iterator(rhv.m_iterator), m_removed_trigger(nullptr) {
	setup_observer();
}

TriggersList::iterator::~iterator() {
	m_owner->unregister_observer(m_observer);
}

TriggersList::TriggersList::iterator &TriggersList::iterator::operator++() {
	if (!m_removed_trigger) {
		++m_iterator;
	} else {
		m_removed_trigger = nullptr;
	}

	return *this;
}

void TriggersList::iterator::setup_observer() {
	m_observer = std::make_shared<TriggerRemoveObserverI>(this);
	m_owner->register_observer(m_observer);
}

void TriggersList::iterator::remove_event(Trigger *trigger) {
	if (m_iterator != m_owner->m_list.end()
		&& *m_iterator == trigger) {
		++m_iterator;
		m_removed_trigger = trigger;
	}
}

class TriggerRemoveObserver : public TriggerEventObserver {
 public:
	explicit TriggerRemoveObserver(TriggersList *owner) : m_owner(owner) {}

	void notify(Trigger *trigger) override;

 private:
	TriggersList *m_owner;
};

void TriggerRemoveObserver::notify(Trigger *trigger) {
	m_owner->remove(trigger);
}

TriggersList::TriggersList() {
	m_observer = std::make_shared<TriggerRemoveObserver>(this);
}

TriggersList::~TriggersList() {
	clear();
}

// Return true if trigger successfully added
// Return false if trigger with same rnum already exists and can not be added
bool TriggersList::add(Trigger *trigger, const bool to_front /*= false*/) {
	for (const auto &i : m_list) {
		if (trigger->get_rnum() == i->get_rnum() && !trigger->is_runned
			&& !(i->is_runned && i->get_script_language() == TriggerScriptLanguage::Lua
				&& trigger->get_script_language() == TriggerScriptLanguage::Lua)) {
			//Мы не можем здесь заменить имеющийся триггер на новый
			//т.к. имеющийся триггер может уже использоваться или быть в ожидание (wait command)
			return false;
		}
	}
	trigger_list.register_remove_observer(trigger, m_observer);

	if (to_front) {
		m_list.push_front(trigger);
	} else {
		m_list.push_back(trigger);
	}

	return true;
}

void TriggersList::remove(Trigger *const trigger) {
	const auto i = std::find(m_list.begin(), m_list.end(), trigger);
	if (i != m_list.end()) {
		remove(i);
	}
}

TriggersList::triggers_list_t::iterator TriggersList::remove(const triggers_list_t::iterator &iterator) {
	Trigger *trigger = *iterator;
	trigger_list.unregister_remove_observer(trigger, m_observer);
	for (const auto &observer : m_iterator_observers) {
		observer->notify(trigger);
	}

	triggers_list_t::iterator result = m_list.erase(iterator);
	ExtractTrigger(trigger);

	return result;
}

void TriggersList::register_observer(const TriggerEventObserver::shared_ptr &observer) {
	m_iterator_observers.insert(observer);
}

void TriggersList::unregister_observer(const TriggerEventObserver::shared_ptr &observer) {
	m_iterator_observers.erase(observer);
}

Trigger *TriggersList::find(const int vnum) {
	return find_by_vnum(vnum);
}

Trigger *TriggersList::find_by_vnum(const int vnum) {
	for (const auto &i : m_list) {
		if (trig_index[i->get_rnum()]->vnum == vnum && !i->is_runned) {
			return  i;
		}
	}

	return nullptr;
}

Trigger *TriggersList::remove_by_vnum(const int vnum) {
	Trigger *to_remove = find_by_vnum(vnum);

	if (to_remove) {
		remove(to_remove);
	}

	return to_remove;
}

long TriggersList::get_type() const {
	long result = 0;
	for (const auto &i : m_list) {
		if (!(i->is_runned && i->get_script_language() == TriggerScriptLanguage::Lua)) {
			result |= i->get_trigger_type();
		}
	}

	return result;
}

bool TriggersList::has_trigger(const Trigger *const trigger) {
	for (const auto &i : m_list) {
		if (i->get_rnum() == trigger->get_rnum()) {
			return true;
		}
	}
	return false;
}

void TriggersList::clear() {
	while (!m_list.empty()) {
		remove(*m_list.begin());    // Do all stuff related to removing trigger from the list. Specifically, unregister all observers.
	}
}

std::ostream &TriggersList::dump(std::ostream &os) const {
	bool first = true;
	for (const auto t : m_list) {
		if (!first) {
			os << ", ";
		}
		os << trig_index[t->get_rnum()]->vnum;
		first = false;
	}

	return os;
}

Script::Script() :
	types(0),
	m_purged(false) {
}

// don't copy anything for now
Script::Script(const Script &) :
	types(0),
	m_purged(false) {
}

Script::~Script() {
		script_trig_list.clear();
		clear_global_vars();
}

int Script::remove_trigger(TrgVnum tvn, Trigger *&trig_addr) {
	Trigger *address_of_removed_trigger = nullptr;

	address_of_removed_trigger = script_trig_list.remove_by_vnum(tvn);
	if (!address_of_removed_trigger) {
		return 0;    // nothing has been removed
	}

	if (address_of_removed_trigger == trig_addr) {
		trig_addr = nullptr;    // mark that this trigger was removed: trig_addr is not null if trigger is still in the memory
	}

	// update the script type bitvector
	types = script_trig_list.get_type();

	return 1;
}

int Script::remove_trigger(TrgVnum tvn) {
	Trigger *dummy = nullptr;
	return remove_trigger(tvn, dummy);
}

void Script::remove_trigger(Trigger *trig) {
	script_trig_list.remove(trig);
}

void Script::cleanup() {
	script_trig_list.clear();
	clear_global_vars();
}

const char *Trigger::DEFAULT_TRIGGER_NAME = "no name";

Trigger::Trigger() :
	cmdlist(new cmdlist_element::shared_ptr()),
	narg(0),
	add_flag{false},
	depth(0),
	loops(-1),
	var_list(),
	context(0),
	is_runned(0),
	nr(kNothing),
	attach_type(0),
	name(DEFAULT_TRIGGER_NAME),
	trigger_type(0),
	halted(false) {
}

Trigger::Trigger(const int rnum, const char *name, const int attach_type, const long trigger_type) :
	cmdlist(new cmdlist_element::shared_ptr()),
	narg(0),
	add_flag{false},
	depth(0),
	loops(-1),
	var_list(),
	context(0),
	is_runned(0),
	nr(rnum),
	attach_type(attach_type),
	name(name),
	trigger_type(trigger_type),
	halted(false) {
}

Trigger::Trigger(const int rnum, std::string &&name, const int attach_type, const long trigger_type) :
	cmdlist(new cmdlist_element::shared_ptr()),
	narg(0),
	add_flag{false},
	depth(0),
	loops(-1),
	var_list(),
	context(0),
	is_runned(0),
	nr(rnum),
	attach_type(attach_type),
	name(name),
	trigger_type(trigger_type),
	halted(false) {
}

Trigger::Trigger(const int rnum, const char *name, const long trigger_type) : Trigger(rnum, name, 0, trigger_type) {
}

Trigger::Trigger(const Trigger &from) :
	cmdlist(from.cmdlist),
	narg(from.narg),
	add_flag(from.add_flag),
	arglist(from.arglist),
	depth(from.depth),
	loops(from.loops),
	var_list(from.var_list),
	context(from.context),
	is_runned(from.is_runned),
	nr(from.nr),
	attach_type(from.attach_type),
	name(from.name),
	trigger_type(from.trigger_type),
	script_language(from.script_language),
	lua_script_source(from.lua_script_source),
	halted(from.halted) {
}

void Trigger::reset() {
	nr = kNothing;
	attach_type = 0;
	name = DEFAULT_TRIGGER_NAME;
	trigger_type = 0;
	script_language = TriggerScriptLanguage::Dg;
	lua_script_source.clear();
	cmdlist.reset();
	wait_line.reset();
	curr_line.reset();
	narg = 0;
	add_flag = false;
	arglist.clear();
	depth = 0;
	loops = -1;
	wait_event.time_remaining = 0;
	var_list.clear();
	context = 0;
	is_runned = false;
}

Trigger &Trigger::operator=(const Trigger &right) {
	reset();

	nr = right.nr;
	set_attach_type(right.get_attach_type());
	name = right.name;
	trigger_type = right.trigger_type;
	script_language = right.script_language;
	lua_script_source = right.lua_script_source;
	cmdlist = right.cmdlist;
	narg = right.narg;
	add_flag = right.add_flag;
	arglist = right.arglist;
	halted = right.halted;
	return *this;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
