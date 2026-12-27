// $RCSfile$     $Date$     $Revision$
// Copyright (c) 2009 Krodo
// Part of Bylins http://www.mud.ru

#ifndef ROOM_HPP_INCLUDED
#define ROOM_HPP_INCLUDED

#include "gameplay/affects/affect_data.h"
#include "gameplay/core/constants.h"
#include "engine/scripting/dg_scripts.h"
#include "entities_constants.h"
#include "obj_data.h"
#include "gameplay/affects/room_affects.h"
#include "engine/core/sysdep.h"

class ExitData {
 public:
	ExitData();
	~ExitData();

	void set_keyword(std::string const &value);
	void set_vkeyword(std::string const &value);
	// установить оба падежа - именительный и винительный, разделённые "|"
	void set_keywords(std::string const &value);
	RoomRnum to_room() const;
	void to_room(const RoomRnum _);

	// Полностью пустой D-блок из .wld/yaml/sqlite (мусор из старых редакторов).
	// На рантайм не влияет и фильтруется загрузчиком, чтобы не засорять
	// отчёт show errors и зря не держать ExitData в памяти.
	bool is_empty() const;

	std::string general_description;    // When look DIR.         //

	char *keyword;        // for open/close       //
	char *vkeyword;        // алиас двери в винительном падеже для открывания/закрывания

	BitsetFlags<EExitFlag> exit_info;    // Exit info (issue.flags-migration)             //
	ubyte lock_complexity;
	ObjVnum key;        // Key's number (-1 for no key) //
	// issue.room-affect-trigger-improve (door affects): a room affect (Affect<ERoomApply>) may be hosted
	// on the EXIT/door itself, not just the room -- so a door enchantment is reachable from either side
	// via the reverse exit (see ForEachDoorAffect). Same type as RoomData::affected; runtime-only.
	room_affects::RoomAffects affected;

 private:
	RoomRnum to_room_;    // Where direction leads (kNowhere) //
};

struct TrackData {
	int track_info;        // bitvector //
	int who;            // real_number for NPC, IDNUM for PC //
	std::array<int, 6> time_income;    // time bitvector //
	std::array<int, 6> time_outgone;
	struct TrackData *next;
};

struct WeatherControl {
	int rainlevel;
	int snowlevel;
	int icelevel;
	int sky;
	int weather_type;
	int duration;
};

// Структура хранит разннобразные характеристики комнат //
struct RoomState {
	int poison; //Пока только степень зараженности для SPELL_DEADLY_FOG//
};

struct RoomData {
	using exit_data_ptr = std::shared_ptr<ExitData>;
	using people_t = std::list<CharData *>;

	RoomData();
	~RoomData();

	RoomVnum vnum;    // Rooms number  (vnum)                //
	ZoneRnum zone_rn;        // Room zone (for resetting)          //
	int sector_type;        // sector type (move/hide)            //
	int sector_state;        //*** External, change by weather     //

	char *name;        // Rooms name 'You are ...'           //
	size_t description_num;    // номер описания в глобальном списке
	char *temp_description; // для олц, пока редактора не будет нормального
	std::vector<ExtraDescription> ex_description;    // for examine/look       //
	std::array<exit_data_ptr, EDirection::kMaxDirNum> dir_option;    // Directions //
	std::array<exit_data_ptr, EDirection::kMaxDirNum> dir_option_proto;

	int light;        // Number of lightsources in room //
	int glight;        // Number of lightness person     //
	int gdark;        // Number of darkness  person     //
	struct WeatherControl weather;        // Weather state for room //
	int (*func)(CharData *, void *, int, char *);

	ObjData::triggers_list_ptr proto_script;    // list of default triggers  //
	Script::shared_ptr script;    // script info for the object //
	struct TrackData *track;

	ObjData::obj_list_t contents;    // List of items in room              //
	people_t people;    // List of NPC / PC in room           //

	room_affects::RoomAffects affected;    // affected by what spells       //

	// Всякие характеристики комнаты
	ubyte fires;        // Time when fires - костерок    //
	ubyte ices;        // Time when ices restore //

	// pkPenterUnique retired (issue.affect-flags): the imposing-caster's uid
	// for a PK-revenge pentagram moved onto the kPortalTimer affect itself
	// (Affect::pk_unique). Read via room_affects::FindRoomPkPortalUid.
	int holes;        // Дырки для камне - копателей //
	int poison;        // Степень заражения территории в SPELL_DEADLY_FOG //
	// Вместимость: сколько игроков (не мобов) может быть в комнате одновременно. kRoomCapacityUnlimited (и любое
	// неположительное значение) -- без ограничения. Как правило проверяет room_capacity::CheckEntry.
	static constexpr int kRoomCapacityUnlimited = 0;
	int capacity{kRoomCapacityUnlimited};
	bool get_flag(const Bitvector flag) const { return m_room_flags.get(static_cast<ERoomFlag>(flag)); }
	void set_flag(const Bitvector flag) { m_room_flags.set(static_cast<ERoomFlag>(flag)); }
	BitsetFlags<ERoomFlag> read_flags() const { return m_room_flags; }
	void write_flags(BitsetFlags<ERoomFlag> fl) {m_room_flags = fl; }
	void unset_flag(const Bitvector flag) { m_room_flags.unset(static_cast<ERoomFlag>(flag)); }
	bool toggle_flag(const size_t plane, const Bitvector flag) { return m_room_flags.toggle_flag(plane, flag); }
	void clear_flags() { m_room_flags.clear(); }

	void flags_from_string(const char *flag) { m_room_flags.from_string(flag); };
	bool flags_sprint(char *result, size_t result_size, const char *div, const int print_flag = 0) const {
		return m_room_flags.sprintbits(room_bits,
									   result, result_size,
									   div,
									   print_flag);
	}
	void flags_tascii(int num_planes, char *ascii, size_t ascii_size) { m_room_flags.tascii(num_planes, ascii, ascii_size); }

	void gm_flag(char *subfield, const char *const *const list, char *res) {
		m_room_flags.gm_flag(subfield,
							 list,
							 res);
	}

	CharData *first_character() const;

	void cleanup_script();
	void set_name(std::string const &name);

 private:
	BitsetFlags<ERoomFlag> m_room_flags;    // DEATH,DARK ... etc //
};

#endif // ROOM_HPP_INCLUDED

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
