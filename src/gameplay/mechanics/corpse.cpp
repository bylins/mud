// $RCSfile$     $Date$     $Revision$
// Part of Bylins http://www.mud.ru

#include "corpse.h"
#include "gameplay/economics/currencies.h"
#include "utils/grammar/gender.h"
#include "gameplay/mechanics/minions.h"
#include <fmt/format.h>

#include "engine/db/world_objects.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/core/char_equip_flags.h"
#include "engine/core/obj_handler.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/clans/house.h"
#include "utils/utils_parse.h"
#include "utils/parser_wrapper.h"
#include "utils/random.h"
#include "gameplay/mechanics/weather.h"
#include "gameplay/mechanics/sets_drop.h"

int get_virtual_race(CharData *mob);

extern int max_npc_corpse_time, max_pc_corpse_time;
extern void obj_to_corpse(ObjData *corpse, CharData *ch, int rnum, bool setload);
extern ObjData::shared_ptr CreateCurrencyObj(long quantity);
extern ObjData::shared_ptr CreateCurrencyObj(long quantity, int currency_vnum);

namespace GlobalDrop {
std::vector<table_drop> tables_drop;
typedef std::map<int /* vnum */, int /* rnum*/> OlistType;

struct global_drop {
	global_drop()
		: vnum(0),
		  mob_lvl(0),
		  max_mob_lvl(0),
		  count_mob(0),
		  mobs(0),
		  rnum(-1),
		  day_start(-1),
		  day_end(-1),
		  race_mob(-1),
		  chance(-1) {};
	int vnum; // внум шмотки, если число отрицательное - есть список внумов
	int mob_lvl;  // мин левел моба
	int max_mob_lvl; // макс. левел моба (0 - не учитывается)
	int count_mob;  // после каждых убитых в сумме мобов, заданного левела, будет падать дроп
	int mobs; // убито подходящих мобов
	int rnum; // рнум шмотки, если vnum валидный
	int day_start; // начиная с какого дня (игрового) шмотка может выпасть с моба и ...
	int day_end; // ... кончая тем днем, после которого, шмотка перестанет выпадать из моба
	int race_mob; // тип моба, с которого падает данная шмотка (-1 все)
	int chance; // процент выпадения (1..1000)
	// список внумов с общим дропом (дропается первый возможный)
	// для внумов из списка учитывается поле максимума в мире
	OlistType olist;
};

// для вещей
struct global_drop_obj {
	global_drop_obj() : vnum(0), chance(0), day_start(0), day_end(0) {};
	// vnum шмотки
	int vnum;
	// drop_chance шмотки от 0 до 1000
	int chance;
	// здесь храним типы рум, в которых может загрузится объект
	std::list<int> sects;
	int day_start;
	int day_end;
};

table_drop::table_drop(std::vector<int> mbs, int chance_, int count_mobs_, int vnum_obj_) {
	this->mobs = mbs;
	this->chance = chance_;
	this->count_mobs = count_mobs_;
	this->vnum_obj = vnum_obj_;
	this->reload_table();
}
void table_drop::reload_table() {
	this->drop_mobs.clear();
	for (int i = 0; i < this->count_mobs; i++) {
		const int mob_number = number(0, static_cast<int>(this->mobs.size() - 1));
		this->drop_mobs.push_back(this->mobs[mob_number]);
	}
}
// возвратит true, если моб найден в таблице и прошел шанс
bool table_drop::check_mob(int vnum) {
	for (size_t i = 0; i < this->drop_mobs.size(); i++) {
		if (this->drop_mobs[i] == vnum) {
			if (number(0, 1000) < this->chance)
				return true;
		}
	}
	return false;
}
int table_drop::get_vnum() {
	return this->vnum_obj;
}

void reload_tables() {
	for (size_t i = 0; i < tables_drop.size(); i++) {
		tables_drop[i].reload_table();
	}
}

typedef std::vector<global_drop> DropListType;
DropListType drop_list;

std::vector<global_drop_obj> drop_list_obj;


// Целочисленный атрибут DataNode; def при отсутствии/некорректном значении.
using parse::AttrInt;

void GlobalDropLoader::Load(parser_wrapper::DataNode data) {
	// на случай релоада -- чистим все списки
	drop_list.clear();
	drop_list_obj.clear();
	tables_drop.clear();

	// табличный дроп (<tdrop>): случайные мобы из списка
	for (auto &node : data.Children("tdrop")) {
		const int chance = AttrInt(node, "drop_chance", 0);
		const int count_mobs = AttrInt(node, "count_mobs", 0);
		const int vnum_obj = AttrInt(node, "ObjVnum", 0);
		std::vector<int> list_mobs;
		for (auto &mob : node.Children("mobs")) {
			list_mobs.push_back(AttrInt(mob, "vnum", 0));
		}
		tables_drop.emplace_back(list_mobs, chance, count_mobs, vnum_obj);
	}

	// свободный дроп вещей (<freedrop_obj>)
	for (auto &node : data.Children("freedrop_obj")) {
		global_drop_obj tmp;
		const int obj_vnum = AttrInt(node, "ObjVnum", 0);
		const int chance = AttrInt(node, "drop_chance", 0);
		int day_start = AttrInt(node, "day_start", -1); // если не определено в файле возвращаем -1
		int day_end = AttrInt(node, "day_end", -1);
		if (day_start == -1) {
			day_end = 360;
			day_start = 0;
		}
		const std::string sects = node.GetValue("sects");
		for (const auto &i : utils::Split(sects)) {
			tmp.sects.push_back(std::stoi(i));
		}
		tmp.vnum = obj_vnum;
		tmp.chance = chance;
		tmp.day_start = day_start;
		tmp.day_end = day_end;
		drop_list_obj.push_back(tmp);
	}

	// основной глобальный дроп (<drop>)
	for (auto &node : data.Children("drop")) {
		const int obj_vnum = AttrInt(node, "ObjVnum", 0);
		const int mob_lvl = AttrInt(node, "mob_lvl", 0);
		const int max_mob_lvl = AttrInt(node, "max_mob_lvl", 0);
		const int count_mob = AttrInt(node, "count_mob", 0);
		int day_start = AttrInt(node, "day_start", -1); // если не определено в файле возвращаем -1
		int day_end = AttrInt(node, "day_end", -1);
		int race_mob = AttrInt(node, "race_mob", -1);
		int chance = AttrInt(node, "drop_chance", -1);
		if (chance == -1)
			chance = 1000;
		if (day_start == -1)
			day_start = 0;
		if (day_end == -1)
			day_end = 360;

		if (obj_vnum == -1 || mob_lvl <= 0 || count_mob <= 0 || max_mob_lvl < 0) {
			mudlog(fmt::format("...bad drop attributes (ObjVnum={}, mob_lvl={}, drop_chance={}, max_mob_lvl={})",
							   obj_vnum, mob_lvl, count_mob, max_mob_lvl),
				   CMP, kLvlImmortal, SYSLOG, true);
			return;
		}
		mudlog(fmt::format("GLOBALDROP: (ObjVnum={}, mob_lvl={}, count_mob={}, max_mob_lvl={}, "
						   "day_start={}, day_end={}, race_mob={}, drop_chance={})",
						   obj_vnum, mob_lvl, count_mob, max_mob_lvl,
						   day_start, day_end, race_mob, chance),
			   CMP, kLvlImmortal, SYSLOG, true);
		global_drop tmp_node;
		tmp_node.vnum = obj_vnum;
		tmp_node.mob_lvl = mob_lvl;
		tmp_node.max_mob_lvl = max_mob_lvl;
		tmp_node.count_mob = count_mob;
		tmp_node.day_start = day_start;
		tmp_node.day_end = day_end;
		tmp_node.race_mob = race_mob;
		tmp_node.chance = chance;

		if (obj_vnum >= 0) {
			const int obj_rnum = GetObjRnum(obj_vnum);
			if (obj_rnum < 0) {
				mudlog(fmt::format("...incorrect ObjVnum={}", obj_vnum), CMP, kLvlImmortal, SYSLOG, true);
				return;
			}
			tmp_node.rnum = obj_rnum;
		} else {
			// список шмоток с единым дропом
			for (auto &item : node.Children("obj")) {
				const int item_vnum = AttrInt(item, "vnum", 0);
				if (item_vnum <= 0) {
					mudlog(fmt::format("...bad shop attributes (item_vnum={})", item_vnum),
						   CMP, kLvlImmortal, SYSLOG, true);
					return;
				}
				// проверяем шмотку
				const int item_rnum = GetObjRnum(item_vnum);
				if (item_rnum < 0) {
					mudlog(fmt::format("...incorrect item_vnum={}", item_vnum), CMP, kLvlImmortal, SYSLOG, true);
					return;
				}
				tmp_node.olist[item_vnum] = item_rnum;
			}
			if (tmp_node.olist.empty()) {
				mudlog(fmt::format("...item list empty (ObjVnum={})", obj_vnum), CMP, kLvlImmortal, SYSLOG, true);
				return;
			}
		}
		drop_list.push_back(tmp_node);
	}
}

void GlobalDropLoader::Reload(parser_wrapper::DataNode data) {
	Load(std::move(data));
}

void init() {
	// разбор конфига -- через cfg_manager (cfg/mechanics/global_drop.xml)
	MUD::CfgManager().LoadCfg("global_drop");

	// сохраненные статы по убитым ранее мобам
	const std::string &stat_file = MUD::StateManager().Path(state::EStateFile::kGlobalDropStat);
	std::ifstream file(stat_file);
	if (!file.is_open()) {
		log("SYSERROR: не удалось открыть файл на чтение: %s", stat_file.c_str());
		return;
	}
	int vnum, mobs;
	while (file >> vnum >> mobs) {
		for (DropListType::iterator i = drop_list.begin(); i != drop_list.end(); ++i) {
			if (i->vnum == vnum) {
				i->mobs = mobs;
			}
		}
	}
}

void save() {
	const std::string &stat_file = MUD::StateManager().Path(state::EStateFile::kGlobalDropStat);
	std::ofstream file(stat_file);
	if (!file.is_open()) {
		log("SYSERROR: не удалось открыть файл на запись: %s", stat_file.c_str());
		return;
	}
	for (DropListType::iterator i = drop_list.begin(); i != drop_list.end(); ++i) {
		file << i->vnum << " " << i->mobs << "\n";
	}
}

/**
 * Поиск шмотки для дропа из списка с учетом макс в мире.
 * \return rnum
 */
int get_obj_to_drop(DropListType::iterator &i) {
	std::vector<int> tmp_list;
	for (OlistType::iterator k = i->olist.begin(), kend = i->olist.end(); k != kend; ++k) {
		if ((GetObjMIW(k->second) == ObjData::UNLIMITED_GLOBAL_MAXIMUM)
			|| (k->second >= 0
				&& obj_proto.actual_count(k->second) < GetObjMIW(k->second)))
			tmp_list.push_back(k->second);
	}
	if (!tmp_list.empty()) {
		int rnd = number(0, static_cast<int>(tmp_list.size() - 1));
		return tmp_list.at(rnd);
	}
	return -1;
}

/**
 * Глобальный дроп с мобов заданных параметров.
 * Если vnum отрицательный, то поиск идет по списку общего дропа.
 */
bool check_mob(ObjData *corpse, CharData *mob) {
	if (mob->IsFlagged(EMobFlag::kMounting))
		return false;
	for (size_t i = 0; i < tables_drop.size(); i++) {
		if (tables_drop[i].check_mob(GET_MOB_VNUM(mob))) {
			int rnum;
			if ((rnum = GetObjRnum(tables_drop[i].get_vnum())) < 0) {
				log("Ошибка tdrop. Внум: %d", tables_drop[i].get_vnum());
				return true;
			}
			act("&GГде-то высоко-высоко раздался мелодичный звон бубенчиков.&n", false, mob, 0, 0, kToRoom);
			log("Фридроп: упал предмет %s с VNUM: %d",
				obj_proto[rnum]->get_short_description().c_str(),
				obj_proto[rnum]->get_vnum());
			obj_to_corpse(corpse, mob, rnum, false);
			return true;
		}
	}
	for (DropListType::iterator i = drop_list.begin(), iend = drop_list.end(); i != iend; ++i) {
		int day = time_info.month * kDaysPerMonth + time_info.day + 1;
		if (GetRealLevel(mob) >= i->mob_lvl
			&& (!i->max_mob_lvl
				|| GetRealLevel(mob) <= i->max_mob_lvl)        // моб в диапазоне уровней
			&& ((i->race_mob < 0)
				|| (GET_RACE(mob) == i->race_mob)
				|| (get_virtual_race(mob) == i->race_mob))        // совпадает раса или для всех
			&& (i->day_start <= day && i->day_end >= day)            // временной промежуток
			&& (!NPC_FLAGGED(mob, ENpcFlag::kFreeDrop))  //не падают из фридропа
			&& (!mob->has_master()
				|| mob->get_master()->IsNpc())) // не чармис

		{
			++(i->mobs);
			if (i->mobs >= i->count_mob) {
				int obj_rnum = i->vnum > 0 ? i->rnum : get_obj_to_drop(i);
				if (obj_rnum == -1) {
					i->mobs = 0;
					continue;
				}
				if (number(1, 1000) <= i->chance
					&& ((GetObjMIW(obj_rnum) == ObjData::UNLIMITED_GLOBAL_MAXIMUM)
						|| (obj_rnum >= 0
							&& obj_proto.actual_count(obj_rnum) < GetObjMIW(obj_rnum)))) {
					act("&GГде-то высоко-высоко раздался мелодичный звон бубенчиков.&n", false, mob, 0, 0, kToRoom);
					mudlog(fmt::format("Фридроп: упал предмет {} VNUM {} с моба {} VNUM {} ({} lvl)",
									   obj_proto[obj_rnum]->get_short_description(),
									   obj_proto[obj_rnum]->get_vnum(),
									   GET_NAME(mob),
									   GET_MOB_VNUM(mob), GetRealLevel(mob)),
						   CMP, kLvlGreatGod, SYSLOG, true);
					obj_to_corpse(corpse, mob, obj_rnum, false);
				}
				i->mobs = 0;
//				return true; пусть после фридропа дроп вещей продолжается
			}
		}
	}
	return false;
}

} // namespace GlobalDrop

void make_arena_corpse(CharData *ch, CharData *killer) {
	auto corpse = world_objects.create_blank();
	corpse->set_sex(EGender::kPoly);

	const std::string owner = GET_PAD(ch, 1);
	const std::string nominative = fmt::format("останки {}", owner);

	corpse->set_description(fmt::format("Останки {} лежат на земле.", owner));
	corpse->set_short_description(nominative);
	corpse->set_PName(grammar::ECase::kNom, nominative);
	corpse->set_aliases(nominative);
	corpse->set_PName(grammar::ECase::kGen, fmt::format("останков {}", owner));
	corpse->set_PName(grammar::ECase::kDat, fmt::format("останкам {}", owner));
	corpse->set_PName(grammar::ECase::kAcc, nominative);
	corpse->set_PName(grammar::ECase::kIns, fmt::format("останками {}", owner));
	corpse->set_PName(grammar::ECase::kPre, fmt::format("останках {}", owner));

	corpse->set_type(EObjType::kContainer);
	corpse->set_wear_flag(EWearFlag::kTake);
	corpse->set_extra_flag(EObjFlag::kNodonate);
	corpse->set_extra_flag(EObjFlag::kNosell);
	// You can't store stuff in a corpse: it carries no CARRY_WEIGHT.
	corpse->SetValue(ObjVal::EValueKey::kCorpse, ObjData::CORPSE_INDICATOR);
	corpse->SetValue(ObjVal::EValueKey::kCorpseMobVnum, ch->IsNpc() ? GET_MOB_VNUM(ch) : -1);
	corpse->set_weight(GET_WEIGHT(ch));
	corpse->set_rent_off(100000);
	if (ch->IsNpc() && !IsCharmice(ch)) {
		corpse->set_timer(5);
	} else {
		corpse->set_timer(0);
	}
	ExtraDescription exdesc;
	exdesc.keyword = corpse->get_PName(grammar::ECase::kNom);    // косметика
	exdesc.description = killer    // косметика
					   ? fmt::format("Убит{} на арене {}.\r\n", grammar::SexEnding((ch)->get_sex(), 6), GET_PAD(killer, 4))
					   : fmt::format("Умер{} на арене.\r\n", grammar::SexEnding((ch)->get_sex(), 4));
	corpse->ex_descriptions().push_back(std::move(exdesc));
	PlaceObjToRoom(corpse.get(), ch->in_room);
}

// Смерть игрока: каждая валюта теряет drop процентов того, что на руках (банк не трогается).
// Потерянное ложится в труп предметом-деньгами, только если валюте разрешено быть предметом (obj);
// иначе оно просто пропадает. Куны от сотни, как и раньше, кладутся в кошелёк. Слава не теряется
// никогда (зашито).
static void DropCurrenciesOnDeath(CharData *ch, ObjData *corpse) {
	for (const auto &[id, amounts] : currencies::HeldByChar(*ch)) {
		const auto &cur = MUD::Currencies().FindAvailableItem(id);
		if (cur.GetId() < 0 || currencies::IsGlory(cur.GetId()) || amounts.hand <= 0) {
			continue;
		}
		const long lost = amounts.hand * cur.GetDropOnDeath() / 100;
		if (lost <= 0) {
			continue;
		}
		currencies::RemoveHand(*ch, id, lost);
		if (!cur.IsObjectable()) {
			continue;
		}
		if (cur.GetId() != currencies::kGoldVnum) {
			if (const auto money = CreateCurrencyObj(lost, cur.GetId())) {
				PlaceObjIntoObj(money.get(), corpse);
			}
			continue;
		}
		const auto money = CreateCurrencyObj(lost);
		ObjData *purse = lost >= 100 ? system_obj::create_purse(ch, lost) : nullptr;
		if (purse) {
			PlaceObjIntoObj(money.get(), purse);
			PlaceObjIntoObj(purse, corpse);
		} else {
			PlaceObjIntoObj(money.get(), corpse);
		}
	}
}

ObjData *make_corpse(CharData *ch, CharData *killer) {
	ObjData *obj, *next_obj;
	int i;

	if (ch->IsNpc() && ch->IsFlagged(EMobFlag::kCorpse))
		return nullptr;
	auto corpse = world_objects.create_blank();
	const std::string owner = GET_PAD(ch, 1);
	const std::string nominative = fmt::format("труп {}", owner);

	corpse->set_aliases(nominative);
	corpse->set_sex(EGender::kMale);
	corpse->set_description(fmt::format("Труп {} лежит здесь.", owner));
	corpse->set_short_description(nominative);
	corpse->set_PName(grammar::ECase::kNom, nominative);
	corpse->set_PName(grammar::ECase::kGen, fmt::format("трупа {}", owner));
	corpse->set_PName(grammar::ECase::kDat, fmt::format("трупу {}", owner));
	corpse->set_PName(grammar::ECase::kAcc, nominative);
	corpse->set_PName(grammar::ECase::kIns, fmt::format("трупом {}", owner));
	corpse->set_PName(grammar::ECase::kPre, fmt::format("трупе {}", owner));

	corpse->set_type(EObjType::kContainer);
	corpse->set_wear_flag(EWearFlag::kTake);
	corpse->set_extra_flag(EObjFlag::kNodonate);
	corpse->set_extra_flag(EObjFlag::kNosell);
	corpse->set_extra_flag(EObjFlag::kNorent);
	// You can't store stuff in a corpse: it carries no CARRY_WEIGHT.
	corpse->SetValue(ObjVal::EValueKey::kCorpse, ObjData::CORPSE_INDICATOR);
	corpse->SetValue(ObjVal::EValueKey::kCorpseMobVnum, ch->IsNpc() ? GET_MOB_VNUM(ch) : -1);
	corpse->set_rent_off(100000);

	if (ch->IsNpc() && !IsCharmice(ch)) {
		corpse->set_timer(max_npc_corpse_time * 2);
		corpse->set_destroyer(max_npc_corpse_time * 2);
	} else {
		corpse->set_destroyer(max_pc_corpse_time * 2);
		corpse->set_timer(max_pc_corpse_time * 2);
	}
	// выбросим трупы
	for (obj = ch->carrying; obj; obj = next_obj) {
		next_obj = obj->get_next_content();
		if (IS_CORPSE(obj)) {
			RemoveObjFromChar(obj);
			PlaceObjToRoom(obj, ch->in_room);
		}
	}
	// transfer character's equipment to the corpse
	for (i = 0; i < EEquipPos::kNumEquipPos; i++) {
		if (GET_EQ(ch, i)) {
			remove_otrigger(GET_EQ(ch, i), ch);
			PlaceObjToInventory(UnequipChar(ch, i, CharEquipFlags()), ch);
		}
	}
	// Считаем вес шмоток после того как разденем чара
	corpse->set_weight(GET_WEIGHT(ch) + ch->GetCarryingWeight());
	// transfer character's inventory to the corpse
	corpse->set_contains(ch->carrying);
	for (obj = corpse->get_contains(); obj != nullptr; obj = obj->get_next_content()) {
		obj->set_in_obj(corpse.get());
	}
	object_list_new_owner(corpse.get(), nullptr);

	// transfer gold
	// following 'if' clause added to fix gold duplication loophole
	if (!ch->IsNpc()) {
		DropCurrenciesOnDeath(ch, corpse.get());
	} else if (currencies::GetHand(*ch, currencies::kGold) > 0) {
		const auto money = CreateCurrencyObj(currencies::GetHand(*ch, currencies::kGold));
		PlaceObjIntoObj(money.get(), corpse.get());
		currencies::SetHand(*ch, currencies::kGold, 0);
	}

	ch->carrying = nullptr;
	IS_CARRYING_N(ch) = 0;
	IS_CARRYING_W(ch) = 0;

	if (ch->IsNpc() && GET_RACE(ch) > ENpcRace::kBasic && !NPC_FLAGGED(ch, ENpcFlag::kNoIngrDrop)
		&& !ROOM_FLAGGED(ch->in_room, ERoomFlag::kHouse)) {
		ObjData *ingr = try_make_ingr(ch, 1000);
		if (ingr) {
			PlaceObjIntoObj(ingr, corpse.get());
		}
	}

	// если чармис убит палачом или на арене(и владелец не в бд) то труп попадает не в клетку а в инвентарь к владельцу чармиса
	if (IsCharmice(ch) && !ch->IsFlagged(EMobFlag::kCorpse)
		&& ((killer && killer->IsFlagged(EPrf::kExecutor)) || (ROOM_FLAGGED(ch->in_room, ERoomFlag::kArena) && !NORENTABLE(ch->get_master())))) {
		if (ch->has_master()) {
			PlaceObjToInventory(corpse.get(), ch->get_master());
		}
		return nullptr;
	} else {
		RoomRnum corpse_room = ch->in_room;

		if (corpse_room == kStrangeRoom
			&& ch->get_was_in_room() != kNowhere) {
			corpse_room = ch->get_was_in_room();
		}
		PlaceObjToRoom(corpse.get(), corpse_room);
		return corpse.get();
	}
}

int get_virtual_race(CharData *mob) {
	if (mob->get_role(RoleBit(EMobClass::kBoss))) {
		return kNpcBoss;
	}
	std::map<int, int>::iterator it;
	std::map<int, int> unique_mobs = SetsDrop::get_unique_mob();
	for (it = unique_mobs.begin(); it != unique_mobs.end(); it++) {
		if (GET_MOB_VNUM(mob) == it->first)
			return kNpcUnique;
	}
	return -1;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
