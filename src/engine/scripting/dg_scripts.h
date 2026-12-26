/**************************************************************************
*  File: dg_scripts.h                                     Part of Bylins  *
*  Usage: header file for script structures and contstants, and           *
*         function prototypes for scripts.cpp                             *
*                                                                         *
*                                                                         *
*  $Author$                                                        *
*  $Date$                                           *
*  $Revision$                                                       *
**************************************************************************/

#ifndef DG_SCRIPTS_H_
#define DG_SCRIPTS_H_

#include <unordered_set>
#include <string_view>
#include "gameplay/skills/skills.h"
#include "engine/structs/structs.h"
#include "utils/logger.h"
#include <optional>
#include "gameplay/abilities/feats.h"
#include "dg_event.h"
#include "utils/logger.h"

#include <compare>
#include <utility>

struct RoomData;    // forward declaration to avoid inclusion of room.hpp and any dependencies of that header.

#define DG_SCRIPT_VERSION "DG Scripts Version 0.6  01/2024"

const int MOB_TRIGGER = 0;
const int OBJ_TRIGGER = 1;
const int WLD_TRIGGER = 2;

enum class TriggerScriptLanguage {
	Dg,
	Lua
};

extern const char *attach_name[];
const int DG_NO_TRIG = 256;    // don't check act trigger   //

// mob trigger types //
#define MTRIG_RANDOM_GLOBAL           (1 << 0)    // check even if zone empty   //
#define MTRIG_RANDOM           (1 << 1)    // checked randomly           //
#define MTRIG_COMMAND          (1 << 2)    // character types a command  //
#define MTRIG_SPEECH           (1 << 3)    // a char says a word/phrase  //
#define MTRIG_ACT              (1 << 4)    // word or phrase sent to act //
#define MTRIG_DEATH            (1 << 5)    // character dies             //
#define MTRIG_GREET            (1 << 6)    // something enters room seen //
#define MTRIG_GREET_ALL        (1 << 7)    // anything enters room       //
#define MTRIG_ENTRY            (1 << 8)    // the mob enters a room      //
#define MTRIG_RECEIVE          (1 << 9)    // character is given obj     //
#define MTRIG_FIGHT            (1 << 10)    // each pulse while fighting  //
#define MTRIG_HITPRCNT         (1 << 11)    // fighting and below some hp //
#define MTRIG_BRIBE               (1 << 12)    // coins are given to mob     //
#define MTRIG_LOAD             (1 << 13)    // the mob is loaded          //
#define MTRIG_KILL               (1 << 14) //trig for mob's kill list
#define MTRIG_DAMAGE           (1 << 15)    // someone damage mob           //
#define MTRIG_GREET_PC         (1 << 16)
#define MTRIG_GREET_PC_ALL     (1 << 17)
#define MTRIG_INCOME           (1 << 18)    // mob income to room //
#define MTRIG_INCOME_PC        (1 << 19)    // mob income to room if PC there //
#define MTRIG_START_FIGHT      (1 << 20) // начало боя с мобом
#define MTRIG_ROUND_NUM        (1 << 21) // на х раунде боя
#define MTRIG_CAST             (1 << 22) // каст в моба
#define MTRIG_TIMECHANGE       (1 << 23) // смена времени

// obj trigger types //
#define OTRIG_RANDOM_GLOBAL           (1 << 0)    // unused                     //
#define OTRIG_RANDOM           (1 << 1)    // checked randomly           //
#define OTRIG_COMMAND          (1 << 2)    // character types a command  //
#define OTRIG_PURGE           (1 << 3)    // object purge  //
#define OTRIG_FIGHT           (1 << 4)    // every fight round  //
#define OTRIG_TIMER            (1 << 5)    // item's timer expires       //
#define OTRIG_GET              (1 << 6)    // item is picked up          //
#define OTRIG_DROP             (1 << 7)    // character trys to drop obj //
#define OTRIG_GIVE             (1 << 8)    // character trys to give obj //
#define OTRIG_WEAR             (1 << 9)    // character trys to wear obj //
#define OTRIG_REMOVE           (1 << 11)    // character trys to remove obj //

#define OTRIG_LOAD             (1 << 13)    // the object is loaded       //

#define OTRIG_UNLOCK           (1 << 14)
#define OTRIG_OPEN             (1 << 15)
#define OTRIG_LOCK             (1 << 16)
#define OTRIG_CLOSE            (1 << 17)
#define OTRIG_PICK             (1 << 18)
#define OTRIG_GREET_ALL_PC     (1 << 19)    // любой персонаж вошел в комнату //
#define OTRIG_TIMECHANGE       (1 << 20) // смена времени
#define OTRIG_PUT              (1 << 21) // положили предмет в контейнер
#define OTRIG_WEAPON_HIT       (1 << 22) // оружие нанесло физический урон (issue #4354)

// wld trigger types //
#define WTRIG_RANDOM_GLOBAL           (1 << 0)    // check even if zone empty   //
#define WTRIG_RANDOM           (1 << 1)    // checked randomly           //
#define WTRIG_COMMAND          (1 << 2)    // character types a command  //
#define WTRIG_SPEECH           (1 << 3)    // a char says word/phrase    //
#define WTRIG_ENTER_PC         (1 << 4)
#define WTRIG_RESET            (1 << 5)    // zone has been reset        //
#define WTRIG_ENTER            (1 << 6)    // character enters room      //
#define WTRIG_DROP             (1 << 7)    // something dropped in room  //

#define WTRIG_UNLOCK           (1 << 8)
#define WTRIG_OPEN             (1 << 9)
#define WTRIG_LOCK             (1 << 10)
#define WTRIG_CLOSE            (1 << 11)
#define WTRIG_PICK             (1 << 12)
#define WTRIG_TIMECHANGE       (1 << 13)
#define WTRIG_KILL_PC          (1 << 14)

// obj command trigger types //
#define OCMD_EQUIP             (1 << 0)    // obj must be in char's equip //
#define OCMD_INVEN             (1 << 1)    // obj must be in char's inven //
#define OCMD_ROOM              (1 << 2)    // obj must be in char's room  //

#define TRIG_NEW                0    // trigger starts from top  //
#define TRIG_CONTINUE            1    // trigger continue after wait       //
#define TRIG_FROM_LINE            2    // trigger restarting       //

// Код возврата боевого триггера предмета (OTRIG_FIGHT) -- маска того, чего боец в этом раунде
// НЕ делает. Биты собираются по всем надетым и несомым предметам (fight_otrigger).
//
// Бит 0 намеренно не занят: и script_driver, и Lua-движок по умолчанию возвращают 1, поэтому
// батл-триггер, который не сказал `return` явно, отдаёт единицу -- и она не должна ничего
// запрещать. Пока kNoCastMagic занимал нулевой бит, такой триггер молча лишал владельца
// предмета возможности колдовать в бою: заклинание вставало в очередь ("Вы приготовились
// применить..."), а process_player_attack его не пускал -- бой шёл одними руками (#4141).
const Bitvector kNormalRound = 0;
const Bitvector kNoCastMagic = 1 << 1;
const Bitvector kNoExtraAttack = 1 << 2;
const Bitvector kNoLeftHandAttack = 1 << 3;
const Bitvector kNoRightHandAttack = 1 << 4;

const Bitvector kOtrigDropInroom = 1 << 0;
const Bitvector kOtrigPutContainer = 1 << 1;

/*
 * These are slightly off of kPulseMobile so
 * everything isn't happening at the same time
 */
constexpr long long PULSE_DG_SCRIPT = 13*kRealSec;
const int kMaxScriptDepth = 512;					 // maximum depth triggers can recurse into each other

struct wait_event_data {
	Trigger *trigger;
	void *go;
	int type;
	bool from_current = false;  // возобновить с текущей строки (TRIG_FROM_LINE), а не со следующей
};

// Повесить на триггер wait через штатный trig_wait_event (issue #3523).
// from_current=true -> по таймеру продолжить с текущей строки (TRIG_FROM_LINE).
void hang_trig_wait(void *go, Trigger *trig, int type, long time, bool from_current = false);

// one line of the trigger //
class cmdlist_element {
 public:
	using shared_ptr = std::shared_ptr<cmdlist_element>;

	std::string cmd;        // one line of a trigger //
	int line_num;
	shared_ptr original;
	shared_ptr next;
};

struct TriggerVar {
	std::string name;        // name of variable  //
	std::string value;        // value of variable //
	long context;        // 0: global context //
};

// structure for triggers //
class Trigger {
 public:
	using cmdlist_ptr = std::shared_ptr<cmdlist_element::shared_ptr>;

	static const char *DEFAULT_TRIGGER_NAME;

	Trigger();
	Trigger(const Trigger &from);
	Trigger &operator=(const Trigger &right);
	Trigger(int rnum, const char *name, long trigger_type);
	Trigger(int rnum, const char *name, int attach_type, long trigger_type);
	Trigger(int rnum, std::string &&name, int attach_type, long trigger_type);

	virtual ~Trigger() = default;    // make constructor virtual to be able to create a mock for this class

	[[nodiscard]] auto get_rnum() const { return nr; }
	void set_rnum(const sh_int _) { nr = _; }
	void set_attach_type(const int _) { attach_type = _; }
	[[nodiscard]] auto get_attach_type() const { return attach_type; }
	[[nodiscard]] const auto &get_name() const { return name; }
	void set_name(const std::string &_) { name = _; }
	[[nodiscard]] auto get_trigger_type() const { return trigger_type; }
	void set_trigger_type(const long _) { trigger_type = _; }
	[[nodiscard]] auto get_script_language() const { return script_language; }
	void set_script_language(const TriggerScriptLanguage _) { script_language = _; }
	[[nodiscard]] const std::string &get_lua_script_source() const { return lua_script_source; }
	void set_lua_script_source(std::string source) { lua_script_source = std::move(source); }
	[[nodiscard]] bool has_lua_script_source() const { return !lua_script_source.empty(); }
	void clear_var_list() {var_list.clear();}
	cmdlist_ptr cmdlist;    // top of command list             //
	cmdlist_element::shared_ptr wait_line;    // ptr to current line of trigger after wait  //
	cmdlist_element::shared_ptr curr_line;    // ptr to current line of trigger //
	void halt() { halted = true;}
	bool is_halted() { return halted; }
	int narg;        // numerical argument              //
	bool add_flag;		//пока только мобам
	std::string arglist;        // argument list                   //
	int depth;        // depth into nest ifs/whiles/etc  //
	int loops;        // loop iteration counter          //
	TriggerEvent wait_event;    // event to pause the trigger      //
	std::list<TriggerVar> var_list;    // list of local vars for trigger  //
	long context;
	bool is_runned;

 private:
	void reset();

	int nr;            // trigger's rnum                  //
	int attach_type;    // mob/obj/wld intentions          //
	std::string name;    // name of trigger
	long trigger_type;    // type of trigger (for bitvector) //
	TriggerScriptLanguage script_language = TriggerScriptLanguage::Dg;
	std::string lua_script_source;
	bool halted;
};

class TriggerEventObserver {
 public:
	using shared_ptr = std::shared_ptr<TriggerEventObserver>;

	virtual ~TriggerEventObserver() = default;

	virtual void notify(Trigger *trigger) = 0;
};

/**
* In addition to simple list properties this class provides safe iterators allowing to remove triggers
* from list while iterating. However this class doesn't perform any checks.
*/
class TriggersList {
 public:
	using triggers_list_t = std::list<Trigger *>;

	enum IteratorPosition {
		BEGIN,
		END
	};

	class iterator {
	 public:
		iterator(const iterator &rhv);
		~iterator();

		Trigger *operator*() { return *m_iterator; }
		Trigger *operator->() { return *m_iterator; }
		iterator &operator++();
	  	auto operator!=(const TriggersList::iterator &other) const { return this->m_iterator != other.m_iterator; };
	  	bool operator==(const iterator &other) const { return this->m_iterator == other.m_iterator; };
		explicit operator bool() const { return m_iterator != m_owner->m_list.end(); }

	 private:
		iterator(TriggersList *owner, IteratorPosition position);

		friend class TriggerRemoveObserverI;
		friend class TriggersList;

		void setup_observer();
		void remove_event(Trigger *trigger);

		TriggersList *m_owner;
		triggers_list_t::const_iterator m_iterator;
		TriggerEventObserver::shared_ptr m_observer;
		Trigger *m_removed_trigger;
	};

	TriggersList();
	~TriggersList();

	bool add(Trigger *trigger, bool to_front = false);
	void remove(Trigger *trigger);
	Trigger *find(int vnum);
	Trigger *find_by_vnum(int vnum);
	Trigger *remove_by_vnum(int vnum);
	long get_type() const;
	bool has_trigger(const Trigger *trigger);
	void clear();
	bool empty() const { return m_list.empty(); }

	iterator begin() { return {this, BEGIN}; }
	iterator end() { return {this, END}; }

	explicit operator bool() const { return !m_list.empty(); }

	std::ostream &dump(std::ostream &os) const;

 private:
	using iterator_observers_t = std::unordered_set<TriggerEventObserver::shared_ptr>;

	triggers_list_t::iterator remove(const triggers_list_t::iterator &iterator);
	void register_observer(const TriggerEventObserver::shared_ptr &observer);
	void unregister_observer(const TriggerEventObserver::shared_ptr &observer);

	triggers_list_t m_list;
	TriggerEventObserver::shared_ptr m_observer;
	iterator_observers_t m_iterator_observers;
};

inline std::ostream &operator<<(std::ostream &os, const TriggersList &triggers_list) {
	return triggers_list.dump(os);
}

// a complete script (composed of several triggers) //
class Script {
 public:
	using shared_ptr = std::shared_ptr<Script>;

	// привет костыли
	Script();
	Script(const Script &script);
	~Script();
  	Script &operator=(const Script &script) = delete;

	/*
	*  removes the trigger specified by name, and the script of o if
	*  it removes the last trigger.  name can either be a number, or
	*  a 'silly' name for the trigger, including things like 2.beggar-death.
	*  returns 0 if did not find the trigger, otherwise 1.  If it matters,
	*  you might need to check to see if all the triggers were removed after
	*  this function returns, in order to remove the script.
	*/
	int remove_trigger(TrgVnum tvn, Trigger *&trig_addr);
	int remove_trigger(TrgVnum tvn);
	void remove_trigger(Trigger *trig);

	void clear_global_vars() {global_vars.clear();}
	void cleanup();

	bool has_triggers() const { return !script_trig_list.empty(); }
	bool is_purged() const { return m_purged; }
	void set_purged(bool purged = true) { m_purged = purged; }

	long types;        // bitvector of trigger types //
	TriggersList script_trig_list;    // list of triggers           //
	std::list<TriggerVar> global_vars;    // list of global variables   //

 private:
	bool m_purged;
};

// used for actor memory triggers //
struct script_memory {
	long id;        // id of whom to remember //
	char *cmd;        // command, or NULL for generic //
	struct script_memory *next;
};

// Имя того, на кого указывает UID переменной триггера; если не нашли -- сам UID.
std::string find_uid_name(const char *uid);

// function prototypes from triggers.cpp (and others) //
void act_mtrigger(CharData *ch,
				  char *str,
				  CharData *actor,
				  CharData *victim,
				  const ObjData *object,
				  const ObjData *target,
				  char *arg);
void speech_mtrigger(CharData *actor, char *str);
void speech_wtrigger(CharData *actor, char *str);
void greet_mtrigger(CharData *actor, int dir);
int entry_mtrigger(CharData *ch);
void income_mtrigger(CharData *actor, int dir);
int enter_wtrigger(RoomData *room, CharData *actor, int dir);
int drop_otrigger(ObjData *obj, CharData *actor, Bitvector argument);
void timer_otrigger(ObjData *obj);
int get_otrigger(ObjData *obj, CharData *actor);
int drop_wtrigger(ObjData *obj, CharData *actor);
int give_otrigger(ObjData *obj, CharData *actor, CharData *victim);
void greet_otrigger(CharData *actor, int dir);
int receive_mtrigger(CharData *ch, CharData *actor, ObjData *obj);
void bribe_mtrigger(CharData *ch, CharData *actor, int amount);
int wear_otrigger(ObjData *obj, CharData *actor, int where);
int remove_otrigger(ObjData *obj, CharData *actor);
int put_otrigger(ObjData *obj, CharData *actor, ObjData *cont);
int command_mtrigger(CharData *actor, char *cmd, const char *argument);
int command_otrigger(CharData *actor, char *cmd, const char *argument);
int command_wtrigger(CharData *actor, char *cmd, const char *argument);
int death_mtrigger(CharData *ch, CharData *actor);
int kill_mtrigger(CharData *ch, CharData *actor);
int fight_mtrigger(CharData *ch);
void hitprcnt_mtrigger(CharData *ch);
int damage_mtrigger(CharData *damager, CharData *victim, int amount, const char* name_skillorspell, int is_skill, ObjData *obj);
void random_mtrigger(CharData *ch);
void random_otrigger(ObjData *obj);
Bitvector fight_otrigger(CharData *actor);
void weapon_hit_otrigger(ObjData *weapon, CharData *actor, CharData *victim, int damage);
void random_wtrigger(RoomData *room, const TriggersList &list);
void reset_wtrigger(RoomData *ch);
void load_mtrigger(CharData *ch);
void load_otrigger(ObjData *obj);
void purge_otrigger(ObjData *obj);
int start_fight_mtrigger(CharData *ch, CharData *actor);
void round_num_mtrigger(CharData *ch, CharData *actor);
int cast_mtrigger(CharData *ch, CharData *actor, ESpell spell_id);
void kill_pc_wtrigger(CharData *killer, CharData *victim);

// function prototypes from scripts.cpp //
void script_trigger_check(int mode);
void script_timechange_trigger_check(int time, int time_day);
bool add_trigger(Script *sc, Trigger *t, int loc);

void do_stat_trigger(CharData *ch, Trigger *trig);
void do_sstat_room(RoomData *rm, CharData *ch);
void do_sstat_room(CharData *ch);
void do_sstat_object(CharData *ch, ObjData *j);
void do_sstat_character(CharData *ch, CharData *k);
void print_worlds_vars(CharData *ch, std::optional<long> context);
extern std::list<TriggerVar> worlds_vars;

void script_log(const char *msg,
				LogMode type = LogMode::OFF);//type нужен чтоб не спамить мессаги тем у кого errlog не полный а краткий например
void trig_log(Trigger *trig, std::string msg, LogMode type = LogMode::OFF);
// issue #4207: то же, но только в файл сислога, без потока богам -- для диагностики,
// которая пишет строку на каждое исполнение.
void trig_log_quiet(Trigger *trig, const std::string &msg);

// issue #4163: называет место, где цель команды задана текстом, а не UID. Пишет по одной строке
// на место (внум триггера плюс номер строки) за загрузку -- иначе лог заливает, потому что те же
// строки исполняются постоянно.
void script_log_text_target(Trigger *trig, std::string_view command, std::string_view target);

using obj2triggers_t = std::unordered_map<ObjVnum, std::list<TrgVnum>>;
extern obj2triggers_t &obj2triggers;

// Добавляет в obj2triggers предметы, которые грузит скрипт триггера (см. 'vnum trig').
void IndexTriggerObjLoads(TrgVnum trig_vnum, const Trigger *trig);
// То же, но сначала убирает прежние записи триггера -- для правки скрипта в trigedit.
void ReindexTriggerObjLoads(TrgVnum trig_vnum, const Trigger *trig);

class GlobalTriggersStorage {
 public:
	~GlobalTriggersStorage();

	bool add(Trigger *trigger);
	void remove(Trigger *trigger);
	void shift_rnums_from(Rnum rnum);
	bool has_triggers_with_rnum(const Rnum rnum) const {
		return m_rnum2triggers_set.find(rnum) != m_rnum2triggers_set.end();
	}
	const auto &get_triggers_with_rnum(const Rnum rnum) const { return m_rnum2triggers_set.at(rnum); }
	void register_remove_observer(Trigger *trigger, const TriggerEventObserver::shared_ptr &observer);
	void unregister_remove_observer(Trigger *trigger, const TriggerEventObserver::shared_ptr &observer);
private:
	using triggers_set_t = std::unordered_set<Trigger *>;
	using storage_t = triggers_set_t;
	using rnum2triggers_set_t = std::unordered_map<Rnum, triggers_set_t>;
	using observers_set_t = std::unordered_set<TriggerEventObserver::shared_ptr>;
	using observers_t = std::unordered_map<Trigger *, observers_set_t>;

	storage_t m_triggers;
	rnum2triggers_set_t m_rnum2triggers_set;
	observers_t m_observers;
};

extern GlobalTriggersStorage &trigger_list;

void dg_obj_trigger(char *line, size_t line_size, ObjData *obj);
void assign_triggers(void *i, int type);
int GetTriggerRnum(int vnum);

Trigger *read_trigger(int nr);
// void add_var(struct TriggerVar **var_list, char *name, char *value, long id);
CharData *dg_caster_owner_obj(ObjData *obj);
RoomData *dg_room_of_obj(ObjData *obj);
void do_dg_cast(void *go, Trigger *trig, int type, std::string cmd);
void do_dg_affect(void *go, Script *sc, Trigger *trig, int type, std::string cmd);

void add_var_cntx(std::list<TriggerVar> &var_list, std::string name, std::string value, long id);
TriggerVar find_var_cntx(const std::list<TriggerVar> &var_list, std::string name, long id);
int remove_var_cntx(std::list<TriggerVar> &var_list, std::string name, long id);

// Строковые поля переменной: %var.strlen%, %var.trim%, %var.fullword(...)%,
// %var.contains(...)%, %var.car%, %var.cdr%, %var.words(...)% и прочие.
// Возвращает false, если поле не строковое или переменной нет -- тогда вызывающий
// ищет значение дальше. Объявлено здесь ради юнит-тестов (tests/dg_string_matching.cpp).
int text_processed(char *field, char *subfield, TriggerVar vd, char *str, size_t str_size);

// Macros for scripts //

#define UID_OBJ    '\x1c'
#define UID_ROOM   '\x1d'
#define UID_CHAR   '\x1e'
#define UID_CHAR_ALL   '\x1f'

#define GET_TRIG_NAME(t)          ((t)->get_name().c_str())
#define GET_TRIG_RNUM(t)          ((t)->get_rnum())
#define GET_TRIG_VNUM(t)      (trig_index[(t)->get_rnum()]->vnum)
#define GET_TRIG_TYPE(t)          ((t)->get_trigger_type())
#define GET_TRIG_NARG(t)          ((t)->narg)
#define GET_TRIG_DEPTH(t)         ((t)->depth)
#define GET_TRIG_LOOPS(t)         ((t)->loops)
#define GET_TRIG_WAIT(t)      ((t)->wait_event)

// player id's: 0 to ROOM_ID_BASE - 1            //
// room id's: ROOM_ID_BASE to MOBOBJ_ID_BASE - 1 //
const int kRoomToBase = 150000;
#define SCRIPT_TYPES(s)          ((s)->types)

#define GET_SHORT(ch)    ((ch)->get_npc_name().c_str())

bool CheckSript(const ObjData *go, long type);
bool CheckScript(const CharData *go, long type);
bool CheckSript(const RoomData *go, long type);

#define TRIGGER_CHECK(t, type)   (IS_SET(GET_TRIG_TYPE(t), type) && \
                  !GET_TRIG_DEPTH(t))

#define SCRIPT(o)          ((o)->script)

// typedefs that the dg functions rely on //

void timechange_mtrigger(CharData *ch, int time, int time_day);
int pick_otrigger(ObjData *obj, CharData *actor);
int open_otrigger(ObjData *obj, CharData *actor, int unlock);
int close_otrigger(ObjData *obj, CharData *actor, int lock);
int timechange_otrigger(ObjData *obj, int time, int time_day);
int pick_wtrigger(RoomData *room, CharData *actor, int dir);
int open_wtrigger(RoomData *room, CharData *actor, int dir, int unlock);
int close_wtrigger(RoomData *room, CharData *actor, int dir, int lock);
int timechange_wtrigger(RoomData *room, int time, int time_day);

void trg_featturn(CharData *ch, EFeat feat_id, int featdiff, int vnum);
void trg_skillturn(CharData *ch, ESkill skill_id, int skilldiff, int vnum);
void AddSkill(CharData *ch, ESkill skillnum, int skilldiff, int vnum);
void trg_spellturn(CharData *ch, ESpell spell_id, int spelldiff, int vnum);
void trg_spellturntemp(CharData *ch, ESpell spell_id, int spelldiff, int vnum);
void trg_spelladd(CharData *ch, ESpell spell_id, int spelldiff, int vnum);
void trg_spellitem(CharData *ch, ESpell spell_id, int spelldiff, ESpellType spell_type);
CharData *get_char(const char *name);
ObjData *get_obj(const char *name, int vnum = 0);
// external vars from db.cpp //
extern int top_of_trigt;
extern int last_trig_vnum;//последний триг в котором произошла ошибка
extern int last_trig_line_num;

// Вся строка -- один вызов поля с аргументом, "%цель.поле(...)%"? Такая строка исполняется
// ради действия поля, а подставленное значение командой не считается. Открыта для теста:
// границы правила (простая переменная, поле без скобок, вложенные подстановки) надо держать.
bool IsFieldCallStatement(const char *line);

void save_char_vars(CharData *ch);

// списки сущностей с триггерами смены времени - для быстрой итерации
// вместо перебора всего мира
extern std::unordered_set<CharData *> timechange_mobs;
extern std::unordered_set<ObjData *> timechange_objs;
extern std::unordered_set<RoomData *> timechange_rooms;

// регистрация/снятие при attach/detach триггера
// Это служебный прототип (rnum 0 -- заготовка для трупов, денег, писем)? Триггерам его
// грузить нельзя: команды load отказывают и называют место в сислоге.
bool IsServiceObjVnum(ObjVnum vnum);

void timechange_register_mob(CharData *ch);
void timechange_unregister_mob(CharData *ch);
void timechange_register_obj(ObjData *obj);
void timechange_unregister_obj(ObjData *obj);
void timechange_register_room(RoomData *room);
void timechange_unregister_room(RoomData *room);

#endif

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
