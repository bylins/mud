/* ************************************************************************
*   File: stuff.cpp                                     Part of Bylins    *
*  Usage: stuff load table handling                                       *
*                                                                         *
*  $Author$                                                          *
*  $Date$                                           *
*  $Revision$                                                       *
************************************************************************ */

#include "engine/network/msdp/msdp_loot.h"
#include "stuff.h"

#include <cmath>
#include <algorithm>
#include <fmt/format.h>

#include "engine/db/world_objects.h"
#include "engine/entities/obj_values_layout.h"
#include "engine/db/obj_prototypes.h"
#include "engine/core/char_equip_flags.h"
#include "engine/core/obj_handler.h"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/equipment.h"
#include "corpse.h"
#include "engine/ui/color.h"
#include "sets_drop.h"
#include "engine/db/global_objects.h"


class RandomObj {
 public:
  // внум объекта
  int vnum;
  // массив, в котором показывается, кому шмотка недоступна + шанс, что эта "недоступность" при выпадении предмета будет на нем
  std::map<std::string, int> not_wear;
  // минимальный и максимальный вес
  int min_weight;
  int max_weight;
  // минимальная и максимальная цена за предмет
  int min_price;
  int max_price;
  // прочность
  int min_stability;
  int max_stability;
  // value0, value1, value2, value3
  int value0_min, value1_min, value2_min, value3_min;
  int value0_max, value1_max, value2_max, value3_max;
  // список аффектов и их шанс упасть на шмотку
  std::map<std::string, int> affects;
  // список экстраффектов и их шанс упасть на шмотку
  std::vector<ExtraAffects> extraffect;
};

std::vector<RandomObj> random_objs;
extern void set_obj_eff(ObjData *itemobj, const EApply type, int mod);
extern void set_obj_aff(ObjData *itemobj, const EAffect bitv);
extern int planebit(const char *str, int *plane, int *bit);

void LoadRandomObj(ObjData *obj) {
	// костыли, привет
	int plane, bit;
	for (auto robj : random_objs) {
		if (robj.vnum == GET_OBJ_VNUM(obj)) {
			obj->set_weight(number(robj.min_weight, robj.max_weight));
			obj->set_cost(number(robj.min_price, robj.max_price));
			obj->set_maximum_durability(number(robj.min_stability, robj.max_stability));
			// issue #4489: the ranges are given as the old val0..val3 of the object's type.
			const obj_values::OldSlots slots = {number(robj.value0_min, robj.value0_max),
				number(robj.value1_min, robj.value1_max), number(robj.value2_min, robj.value2_max),
				number(robj.value3_min, robj.value3_max)};
			for (const auto &dropped : obj_values::ConvertOldSlots(*obj, slots, nullptr).dropped) {
				log("SYSERR: random object #%d: val%zu=%d means nothing for its type and is dropped.",
					GET_OBJ_VNUM(obj), dropped.slot, dropped.value);
			}
			for (auto nw : robj.not_wear) {
				if (nw.second < number(0, 1000)) {
					int numb = planebit(nw.first.c_str(), &plane, &bit);
					if (numb <= 0)
						return;
					obj->toggle_no_flag(plane, 1 << bit);
				}
			}
			for (auto aff : robj.affects) {
				if (aff.second < number(0, 1000)) {
					int numb = planebit(aff.first.c_str(), &plane, &bit);
					if (numb <= 0)
						return;
					obj->toggle_affect_flag(plane, 1 << bit);
				}
			}
			for (auto aff : robj.extraffect) {
				if (aff.chance < number(0, 1000)) {
					obj->set_affected_location(aff.number,
											   static_cast<EApply>(number(aff.min_val, aff.max_val)));
				}
			}
		}
	}
}

void oload_class::init() {
	std::string cppstr;
	std::istringstream isstream;
	bool in_block = false;
	ObjVnum ovnum;
	ObjRnum orn = -1;
	MobVnum mvnum;
	int oqty, lprob;

	clear();

	std::ifstream fp(LIB_WORLDDATA "stuff.lst");

	if (!fp) {
		cppstr = "oload_class:: Unable open input file !!!";
		mudlog(cppstr.c_str(), LGH, kLvlImmortal, SYSLOG, true);
		return;
	}

	while (!fp.eof()) {
		getline(fp, cppstr);

		if (cppstr.empty() || cppstr[0] == ';')
			continue;
		if (cppstr[0] == '#') {
			cppstr.erase(cppstr.begin());

			if (cppstr.empty()) {
				cppstr = "oload_class:: Error in line '#' expected '#<RIGHT_obj_vnum>' !!!";
				mudlog(cppstr.c_str(), LGH, kLvlImmortal, SYSLOG, true);
				in_block = false;
				continue;
			}

			isstream.str(cppstr);
			isstream >> std::noskipws >> ovnum;

			orn = GetObjRnum(ovnum);
			if (!isstream.eof() || orn < 0) {
				isstream.clear();
				cppstr = "oload_class:: Error in line '#" + cppstr + "' expected '#<RIGHT_obj_vnum>' !!!";
				mudlog(cppstr.c_str(), LGH, kLvlImmortal, SYSLOG, true);
				in_block = false;
				continue;
			}

			isstream.clear();

			in_block = true;
		} else if (in_block) {
			oqty = lprob = -1;

			isstream.str(cppstr);
			isstream >> std::skipws >> mvnum >> oqty >> lprob;

			if (lprob < 0 || lprob > MAX_LOAD_PROB || oqty < 0 || GetMobRnum(mvnum) < 0 || !isstream.eof()) {
				isstream.clear();
				cppstr = "oload_class:: Error in line '" + cppstr + "'";
				mudlog(cppstr.c_str(), LGH, kLvlImmortal, SYSLOG, true);
				cppstr =
					"oload_class:: \texpected '<RIGHT_mob_vnum>\t<0 <= obj_qty>\t<0 <= load_prob <= MAX_LOAD_PROB>' !!!";
				mudlog(cppstr.c_str(), LGH, kLvlImmortal, SYSLOG, true);
				continue;
			}

			isstream.clear();

			add_elem(mvnum, orn, obj_load_info(oqty, lprob));
		} else {
			cppstr = "oload_class:: Error in line '" + cppstr + "' expected '#<RIGHT_obj_vnum>' !!!";
			mudlog(cppstr.c_str(), LGH, kLvlImmortal, SYSLOG, true);
		}
	}
}

oload_class oload_table;

ObjRnum ornum_by_info(const std::pair<ObjVnum, obj_load_info> &it) {
	ObjRnum i = it.first;
	ObjRnum resutl_obj = number(1, MAX_LOAD_PROB) <= it.second.load_prob
						  ? (it.first >= 0 && i >= 0
							 ? (obj_proto.actual_count(i) < it.second.obj_qty
								? i
								: kNothing)
							 : kNothing)
						  : kNothing;
	if (resutl_obj != kNothing) {
		log("Current load_prob: %d/%d, obj #%d (setload)", it.second.load_prob, MAX_LOAD_PROB, it.first);
	}
	return resutl_obj;
}

int get_stat_mod(int stat) {
	int mod = 0;
	switch (stat) {
		case EApply::kStr:
		case EApply::kDex:
		case EApply::kInt:
		case EApply::kWis:
		case EApply::kCon:
		case EApply::kCha: mod = 1;
			break;
		case EApply::kAc: mod = -10;
			break;
		case EApply::kHitroll: mod = 2;
			break;
		case EApply::kDamroll: mod = 3;
			break;
		case EApply::kSavingWill:
		case EApply::kSavingCritical:
		case EApply::kSavingStability:
		case EApply::kSavingReflex: mod = -10;
			break;
		case EApply::kHpRegen:
		case EApply::kManaRegen: mod = 10;
			break;
		case EApply::kLuck:
		case EApply::kInitiative: mod = 3;
			break;
		case EApply::kAbsorbe:
		case EApply::kResistMind:
		case EApply::kCastSuccess: mod = 5;
			break;
		case EApply::kAffectResist:
		case EApply::kMagicResist: mod = 1;
			break;
	}
	return mod;
}

void generate_book_upgrd(ObjData *obj) {
	const auto skill_list = make_array<ESkill>(
		ESkill::kBackstab, ESkill::kPunctual, ESkill::kBash, ESkill::kHammer,
		ESkill::kOverwhelm, ESkill::kAddshot, ESkill::kAwake, ESkill::kNoParryHit,
		ESkill::kWarcry, ESkill::kIronwind, ESkill::kStrangle);

	auto skill_id = skill_list[number(0, static_cast<int>(skill_list.size()) - 1)];
	std::string book_name = MUD::Skill(skill_id).name;

	obj->SetValue(ObjVal::EValueKey::kBookContent, to_underlying(skill_id));
	obj->set_aliases("книга секретов умения: " + book_name);
	obj->set_short_description("книга секретов умения: " + book_name);
	obj->set_description("Книга секретов умения: " + book_name + " лежит здесь.");

	obj->set_PName(grammar::ECase::kNom, "книга секретов умения: " + book_name);
	obj->set_PName(grammar::ECase::kGen, "книги секретов умения: " + book_name);
	obj->set_PName(grammar::ECase::kDat, "книге секретов умения: " + book_name);
	obj->set_PName(grammar::ECase::kAcc, "книгу секретов умения: " + book_name);
	obj->set_PName(grammar::ECase::kIns, "книгой секретов умения: " + book_name);
	obj->set_PName(grammar::ECase::kPre, "книге секретов умения: " + book_name);
}

void generate_warrior_enchant(ObjData *obj) {
	const auto main_list = make_array<EApply>(
		EApply::kStr, EApply::kDex, EApply::kCon, EApply::kAc, EApply::kDamroll);

	const auto second_list = make_array<EApply>(
		EApply::kHitroll, EApply::kSavingWill, EApply::kSavingCritical,
		EApply::kSavingStability, EApply::kHpRegen, EApply::kSavingReflex,
		EApply::kLuck, EApply::kInitiative, EApply::kAbsorbe, EApply::kAffectResist, EApply::kMagicResist);

	switch (GET_OBJ_VNUM(obj)) {
		case GlobalDrop::WARR1_ENCHANT_VNUM: {
			auto stat = main_list[number(0, static_cast<int>(main_list.size()) - 1)];
			set_obj_eff(obj, stat, get_stat_mod(stat));
			break;
		}
		case GlobalDrop::WARR2_ENCHANT_VNUM: {
			auto stat = main_list[number(0, static_cast<int>(main_list.size()) - 1)];
			set_obj_eff(obj, stat, get_stat_mod(stat));

			stat = second_list[number(0, static_cast<int>(second_list.size()) - 1)];
			set_obj_eff(obj, stat, get_stat_mod(stat));
			break;
		}
		case GlobalDrop::WARR3_ENCHANT_VNUM: {
			auto stat = main_list[number(0, static_cast<int>(main_list.size()) - 1)];
			set_obj_eff(obj, stat, get_stat_mod(stat) * 2);        //Double effect from main_stat

			stat = second_list[number(0, static_cast<int>(second_list.size()) - 1)];
			set_obj_eff(obj, stat, get_stat_mod(stat));
			break;
		}
		default: mudlog(fmt::format("SYSERR: Unknown vnum warrior enchant object: {}", GET_OBJ_VNUM(obj)),
						BRF, kLvlImmortal, SYSLOG, true);
			break;
	}
}

void generate_magic_enchant(ObjData *obj) {
	const auto main_list = make_array<EApply>(
		EApply::kStr, EApply::kDex, EApply::kCon, EApply::kInt, EApply::kWis,
		EApply::kCha, EApply::kAc, EApply::kDamroll, EApply::kAffectResist, EApply::kMagicResist);

	const auto second_list = make_array<EApply>(
		EApply::kHitroll, EApply::kSavingWill, EApply::kSavingCritical,
		EApply::kSavingStability, EApply::kHpRegen, EApply::kSavingReflex,
		EApply::kLuck, EApply::kInitiative, EApply::kAbsorbe, EApply::kAffectResist, EApply::kMagicResist,
		EApply::kManaRegen, EApply::kCastSuccess, EApply::kResistMind, EApply::kDamroll);

	switch (GET_OBJ_VNUM(obj)) {
		case GlobalDrop::MAGIC1_ENCHANT_VNUM: {
			EApply effect = main_list[number(0, static_cast<int>(main_list.size()) - 1)];
			set_obj_eff(obj, effect, get_stat_mod(effect));
			break;
		}
		case GlobalDrop::MAGIC2_ENCHANT_VNUM: {
			auto effect = main_list[number(0, static_cast<int>(main_list.size()) - 1)];
			set_obj_eff(obj, effect, get_stat_mod(effect) * 2);

			effect = second_list[number(0, static_cast<int>(second_list.size()) - 1)];
			set_obj_eff(obj, effect, get_stat_mod(effect));
			break;
		}
		case GlobalDrop::MAGIC3_ENCHANT_VNUM: {
			auto stat = main_list[number(0, static_cast<int>(main_list.size()) - 1)];
			set_obj_eff(obj, stat, get_stat_mod(stat) * 2);

			stat = second_list[number(0, static_cast<int>(second_list.size()) - 1)];
			set_obj_eff(obj, stat, get_stat_mod(stat));

			if (number(0, 1) == 0) {
				stat = main_list[number(0, static_cast<int>(main_list.size()) - 1)];
				set_obj_eff(obj, stat, get_stat_mod(stat) * 2);
			} else {
				stat = second_list[number(0, static_cast<int>(second_list.size()) - 1)];
				set_obj_eff(obj, stat, get_stat_mod(stat));
			}
			break;
		}
		default: mudlog(fmt::format("SYSERR: Unknown vnum magic enchant object: {}", GET_OBJ_VNUM(obj)),
						BRF, kLvlImmortal, SYSLOG, true);
			break;
	}
}

/**
 * \param setload = true - лоад через систему дропа сетов
 *        setload = false - лоад через глобал дроп
 */
void obj_to_corpse(ObjData *corpse, CharData *ch, int rnum, bool setload) {
	const auto o = world_objects.create_from_prototype_by_rnum(rnum);
	if (!o) {
		log("SYSERROR: null from read_object rnum=%d (%s:%d)", rnum, __FILE__, __LINE__);
		return;
	}

	log("Load obj #%d by %s in room #%d (%s)",
		o->get_vnum(), GET_NAME(ch), GET_ROOM_VNUM(ch->in_room),
		setload ? "setload" : "globaldrop");

	if (!setload) {
		switch (o->get_vnum()) {
			case GlobalDrop::kSkillUpgradeBookVnum: generate_book_upgrd(o.get());
				break;

			case GlobalDrop::WARR1_ENCHANT_VNUM:
			case GlobalDrop::WARR2_ENCHANT_VNUM:
			case GlobalDrop::WARR3_ENCHANT_VNUM: generate_warrior_enchant(o.get());
				break;

			case GlobalDrop::MAGIC1_ENCHANT_VNUM:
			case GlobalDrop::MAGIC2_ENCHANT_VNUM:
			case GlobalDrop::MAGIC3_ENCHANT_VNUM: generate_magic_enchant(o.get());
				break;
		}
	} else {
		for (const auto tch : world[ch->in_room]->people) {
			SendMsgToChar(tch, "%sДиво дивное, чудо чудное!%s\r\n", kColorGrn, kColorNrm);
		}
	}
	o->set_vnum_zone_from(99999);
	if (ch->IsFlagged(EMobFlag::kCorpse)) {
		PlaceObjToRoom(o.get(), ch->in_room);
	} else {
		PlaceObjIntoObj(o.get(), corpse);
	}

	if (!CheckObjDecay(o.get())) {
		if (o->get_in_room() != kNowhere) {
			act("На земле остал$U лежать $o.", false, ch, o.get(), 0, kToRoom);
			msdp::MarkGroundLoot(ch, o.get());
		}
		load_otrigger(o.get());
	}
}

void obj_load_on_death(ObjData *corpse, CharData *ch) {
	if (ch == nullptr
		|| !ch->IsNpc()
		|| (!ch->IsFlagged(EMobFlag::kCorpse)
			&& corpse == nullptr)) {
		return;
	}

	const int rnum = SetsDrop::check_mob(ch->get_rnum());
	if (rnum > 0) {
		obj_to_corpse(corpse, ch, rnum, true);
	}

	if (GlobalDrop::check_mob(corpse, ch)) {
		return;
	}

	oload_class::const_iterator p = oload_table.find(GET_MOB_VNUM(ch));

	if (p == oload_table.end()) {
		return;
	}

	std::vector<ObjRnum> v(p->second.size());
	std::transform(p->second.begin(), p->second.end(), v.begin(), ornum_by_info);

	for (size_t i = 0; i < v.size(); i++) {
		if (v[i] >= 0) {
			obj_to_corpse(corpse, ch, v[i], false);
		}
	}
}

void create_charmice_stuff(CharData *ch, const ESkill skill_id, int diff) {
	const auto obj = world_objects.create_blank();
	int position = 0;
	obj->set_aliases("острые когти");
	const std::string descr = std::string("острые когти ") + ch->get_pad(1);
	obj->set_short_description(descr);
	obj->set_description("Острые когти лежат здесь.");
	obj->set_ex_description(descr, "Острые когти лежат здесь.");
	obj->set_PName(grammar::ECase::kNom, "острые когти");
	obj->set_PName(grammar::ECase::kGen, "острых когтей");
	obj->set_PName(grammar::ECase::kDat, "острым когтям");
	obj->set_PName(grammar::ECase::kAcc, "острые когти");
	obj->set_PName(grammar::ECase::kIns, "острыми когтями");
	obj->set_PName(grammar::ECase::kPre, "острых когтях");
	obj->set_sex(EGender::kPoly);
//	obj->set_type(EObjType::kWeapon);
	// Дайсы оружия ставятся после switch, когда тип уже известен.
	obj->set_cost(1);
	obj->set_rent_off(1);
	obj->set_rent_on(1);
	obj->set_timer(1);
	//ставим флаги на шмотки
	obj->set_wear_flags(to_underlying(EWearFlag::kTake));
//	obj->set_wear_flags(to_underlying(EWearFlag::kUndefined)); // в теории никак не взять одежку
	// obj->set_no_flag(ENoFlag::ITEM_NO_MONO); // пресекаем всяких абузеров
	// obj->set_no_flag(ENoFlag::ITEM_NO_POLY); // 
	obj->set_extra_flag(EObjFlag::kNosell);
	obj->set_extra_flag(EObjFlag::kNolocate);
	obj->set_extra_flag(EObjFlag::kDecay);
	obj->set_extra_flag(EObjFlag::kNorent);
	obj->set_extra_flag(EObjFlag::kNodisarm);
	obj->set_extra_flag(EObjFlag::kBless);
//	obj->set_extra_flag(EObjFlag::kNodrop);

	obj->set_maximum_durability(5000);
	obj->set_current_durability(5000);
	obj->set_material(EObjMaterial::kCrystal);

	int weight = std::min(70, int(floorf(diff/9.0)));
	obj->set_weight(weight);

	switch (skill_id) {
	case ESkill::kClubs: // дубины
		obj->set_type(EObjType::kWeapon);
		obj->SetValue(ObjVal::EValueKey::kAttackType, 12);
		obj->set_spec_param(141);
		obj->set_extra_flag(EObjFlag::kThrowing);
		obj->set_affected(0, EApply::kSavingStability, -floorf(diff/4.0));
		create_charmice_stuff(ch, ESkill::kUndefined, diff);
		position = 16;
		break;
	case ESkill::kSpades: // копья
		obj->set_type(EObjType::kWeapon);
		obj->SetValue(ObjVal::EValueKey::kAttackType, 11);
		obj->set_spec_param(148);
		obj->set_extra_flag(EObjFlag::kThrowing);
		create_charmice_stuff(ch, ESkill::kShieldBlock, diff);
		create_charmice_stuff(ch, ESkill::kUndefined, diff);
		position = 16;
		break;
	case ESkill::kPicks: // стабер
		obj->set_type(EObjType::kWeapon);
		obj->SetValue(ObjVal::EValueKey::kAttackType, 11);
		obj->set_spec_param(147);
		create_charmice_stuff(ch, ESkill::kUndefined, diff);
		position = 16;
		break;
	case ESkill::kAxes: // секиры
		obj->set_type(EObjType::kWeapon);
		obj->SetValue(ObjVal::EValueKey::kAttackType, 8);
		obj->set_spec_param(142);
		obj->set_affected(0, EApply::kDamroll, floorf(diff/10.0));
		obj->set_affected(1, EApply::kHp, 5*(diff));
		create_charmice_stuff(ch, ESkill::kShieldBlock, diff);
		create_charmice_stuff(ch, ESkill::kUndefined, diff);
		position = 16;
		break;
	case ESkill::kBows: // луки
		obj->set_type(EObjType::kWeapon);
		obj->SetValue(ObjVal::EValueKey::kAttackType, 2);
		obj->set_spec_param(154);
		create_charmice_stuff(ch, ESkill::kUndefined, diff);
		position = 18;
		break;
	case ESkill::kTwohands: // двуруч
		obj->set_type(EObjType::kWeapon);
		obj->SetValue(ObjVal::EValueKey::kAttackType, 1);
		obj->set_spec_param(146);
		obj->set_weight(std::min(70, int(floorf(diff/4.0)))); // 50 вес при 200% скила
		obj->set_affected(0, EApply::kDamroll, floorf(diff/13.0));
		create_charmice_stuff(ch, ESkill::kUndefined, diff);
		position = 18;
		break;
	case ESkill::kPunch: // кулачка
		obj->set_type(EObjType::kArmor);
		obj->SetValue(ObjVal::EValueKey::kArmour, floorf(diff/18.0));
		obj->set_affected(0, EApply::kDamroll, floorf(diff/10.0));
		create_charmice_stuff(ch, ESkill::kUndefined, diff);
		position = 9;
		break;
	case ESkill::kLongBlades: // длинные
		obj->set_type(EObjType::kWeapon);
		obj->SetValue(ObjVal::EValueKey::kAttackType, 10);
		obj->set_spec_param(143);
		obj->set_affected(0, EApply::kSavingReflex, -floorf(diff/3.5));
		create_charmice_stuff(ch, ESkill::kUndefined, -1); // так изощренно создаем обувку(-1), итак кэйсов наплодил
		create_charmice_stuff(ch, ESkill::kUndefined, diff);
		position = 16;
		break;
	case ESkill::kShieldBlock: // блок щитом ? делаем щит
		obj->set_type(EObjType::kArmor);
		obj->set_description("Роговые пластины лежат здесь.");
		obj->set_ex_description(descr, "Роговые пластины лежат здесь.");
		obj->set_aliases("роговые пластины");
		obj->set_short_description("роговые пластины");
		obj->set_PName(grammar::ECase::kNom, "роговые пластины");
		obj->set_PName(grammar::ECase::kGen, "роговых пластин");
		obj->set_PName(grammar::ECase::kDat, "роговым пластинам");
		obj->set_PName(grammar::ECase::kAcc, "роговые пластины");
		obj->set_PName(grammar::ECase::kIns, "роговыми пластинами");
		obj->set_PName(grammar::ECase::kPre, "роговых пластинах");
		// Здесь писались и val2 = diff/8, как дайсы оружия, но у брони этот слот ничего не значит.
		obj->SetValue(ObjVal::EValueKey::kArmour, floorf(diff/13.0));
		obj->set_affected(0, EApply::kSavingStability, -floorf(diff/3.0));
		obj->set_affected(1, EApply::kSavingCritical, -floorf(diff/3.5));
		obj->set_affected(2, EApply::kSavingReflex, -floorf(diff/3.0));
		obj->set_affected(3, EApply::kSavingWill, -floorf(diff/3.5));
		position = 11; // слот щит
		break;		
	default: //ESkill::kUndefined / тут шкура(армор)
		if (diff == -1) { // тут делаем сапоги 
			obj->set_sex(EGender::kPoly);
			obj->set_weight(50);
			obj->set_description("Оторванная лапа зверя лежит здесь.");
			obj->set_ex_description(descr, "Оторванная лапа зверя лежит здесь.");
			obj->set_aliases("огромные лапы");
			obj->set_short_description("огромные лапы");
			obj->set_PName(grammar::ECase::kNom, "огромные лапы");
			obj->set_PName(grammar::ECase::kGen, "огромных лап");
			obj->set_PName(grammar::ECase::kDat, "огромным лапам");
			obj->set_PName(grammar::ECase::kAcc, "огромные лапы");
			obj->set_PName(grammar::ECase::kIns, "огромными лапами");
			obj->set_PName(grammar::ECase::kPre, "огромных лапах");
			position = 8; // слот ступни
			break;
		}
		obj->set_type(EObjType::kArmor);
		obj->set_sex(EGender::kFemale);
		obj->set_description("Прочная шкура лежит здесь.");
		obj->set_ex_description(descr, "Прочная шкура лежит здесь.");
		obj->set_aliases("прочная шкура");
		obj->set_short_description("прочная шкура");
		obj->set_PName(grammar::ECase::kNom, "прочная шкура");
		obj->set_PName(grammar::ECase::kGen, "прочной шкурой");
		obj->set_PName(grammar::ECase::kDat, "прочной шкуре");
		obj->set_PName(grammar::ECase::kAcc, "прочную шкуру");
		obj->set_PName(grammar::ECase::kIns, "прочной шкурой");
		obj->set_PName(grammar::ECase::kPre, "прочной шкуре");
		// Здесь писались и val2 = diff/7, как дайсы оружия, но у брони этот слот ничего не значит.
		obj->SetValue(ObjVal::EValueKey::kArmour, floorf(diff/11.0));
		obj->set_affected(0, EApply::kSavingStability, -floorf(diff*0.7));
		obj->set_affected(1, EApply::kSavingCritical, -floorf(diff*0.7));
		obj->set_affected(2, EApply::kSavingReflex, -floorf(diff*0.7));
		obj->set_affected(3, EApply::kSavingWill, -floorf(diff*0.6));
		position = 5; // слот тело
		break;
	}
	if (obj->get_type() == EObjType::kWeapon) {
		// среднее оружки: при 100 скила 5d4, итого 12,5; при 200 скила 11d7, итого 44
		obj->SetValue(ObjVal::EValueKey::kDiceCount, floorf(diff/18.0));
		obj->SetValue(ObjVal::EValueKey::kDiceSides, floorf(diff/27.0));
	}
	// Повторный каст подчинения на своего же маг-зверя снова приходит сюда, а свое снаряжение
	// маг-зверь не снимает: слот уже занят вещью с прошлого раза. EquipObj тогда только пишет
	// "Char is already equipped", а новая вещь остается в мире без места до перезагрузки.
	// Оставляем прежнюю, лишнюю сразу убираем.
	if (GET_EQ(ch, position)) {
		ExtractObjFromWorld(obj.get(), false);
		return;
	}
	// одеваем шмотки
	EquipObj(ch, obj.get(), position, CharEquipFlags());
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
