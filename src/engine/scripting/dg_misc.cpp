/**************************************************************************
*  File: dg_misc.cpp                                      Part of Bylins  *
*  Usage: contains general functions for script usage.                    *
*                                                                         *
*                                                                         *
*  $Author$                                                         *
*  $Date$                                           *
*  $Revision$                                                   *
************************************************************************ */

#include "dg_scripts.h"
#include "gameplay/affects/affect_messages.h"
#include "engine/core/char_handler.h"
#include "engine/entities/char_data.h"
#include "engine/core/target_resolver.h"
#include "dg_event.h"
#include "gameplay/magic/magic.h"
#include "engine/db/global_objects.h"
#include "gameplay/affects/affect_data.h"
#include "dg_affect_args.h"

#include <optional>

extern const char *what_sky_type[];
extern int what_sky;
extern const char *what_weapon[];

// Заклинание, целью которого бывает только предмет: труп, оружие в руках, вещь на себе.
// Таких в spells.xml пять, и ни одно из них персонажа целью не берет -- пересечения между
// предметными и персонажными целями в конфиге нет. Для них ненайденная цель -- обычное дело,
// а UID вместо имени не написать: UID-ветка do_dg_cast ищет только персонажа (get_char).
//
// Поиск предмета по миру (kTarObjWorld, "найти предмет") сюда намеренно не входит:
// find_dg_cast_target его не делает (issue #4163), и промах там стоит отметить в логе.
bool IsObjectSpell(ESpell spell_id) {
	return MUD::Spell(spell_id).AllowTarget(kTarObjRoom)
		|| MUD::Spell(spell_id).AllowTarget(kTarObjInv)
		|| MUD::Spell(spell_id).AllowTarget(kTarObjEquip);
}

/*
 * Функция осуществляет поиск цели для DG_CAST
 * Облегченная версия FindCastTarget
 */
int find_dg_cast_target(ESpell spell_id, const char *t, CharData *ch, CharData **tch, ObjData **tobj, RoomData **troom) {
	*tch = nullptr;
	*tobj = nullptr;
	//если чар есть но он по каким-то причинам в kNowhere крешает как минимум в mag_masses так как указатель на комнату nullptr
	if (ch->in_room == kNowhere) {
		return false;
	}
	*troom = world[ch->in_room];

	if (spell_id == ESpell::kControlWeather) {
		if ((what_sky = search_block(t, what_sky_type, false)) < 0) {
			script_log("dg_cast (Не указан тип погоды)");
			return false;
		} else
			what_sky >>= 1;
	}
	if (spell_id == ESpell::kCreateWeapon) {
		if ((what_sky = search_block(t, what_weapon, false)) < 0) {
			script_log("dg_cast (Не указан тип оружия)");
			return false;
		} else
			what_sky = 5 + (what_sky >> 1);
	}
	if (MUD::Spell(spell_id).IsFlagged(kMagMasses))
		return true;
	if (MUD::Spell(spell_id).AllowTarget(kTarIgnore))
		return true;
	if (MUD::Spell(spell_id).AllowTarget(kTarRoomThis))
		return true;
	if (*t) {
		if (MUD::Spell(spell_id).AllowTarget(kTarCharRoom)) {
			*tch = target_resolver::FindCharInRoom(ch, t);
			if ((*tch != nullptr)) {
				return true;
			}
		}
		// issue #4163: мир из триггерного каста исключен намеренно. Цель, переданную UID'ом,
		// do_dg_cast в другой клетке брать отказывается ("в разных клетках комнат"), а цель по
		// тексту уходила искать по всему миру -- то есть текст был разрешен шире, чем UID, хотя
		// должно быть наоборот, и опечатка билдера в имени уводила заклинание в другую зону.
		// Дотянуться до мира могли только "призвать", "портал" и "переместить"; ни одного такого
		// каста в триггерах мира нет, так что запрет ничего не ломает.

		if (MUD::Spell(spell_id).AllowTarget(kTarObjInv)) {
			if ((*tobj = get_obj_in_list_vis(ch, t, ch->carrying)) != nullptr) {
				return true;
			}
		}

		if (MUD::Spell(spell_id).AllowTarget(kTarObjEquip)) {
			int i;
			for (i = 0; i < EEquipPos::kNumEquipPos; i++) {
				if (GET_EQ(ch, i) && isname(t, GET_EQ(ch, i)->get_aliases())) {
					*tobj = GET_EQ(ch, i);
					return true;
				}
			}
		}

		if (MUD::Spell(spell_id).AllowTarget(kTarObjRoom))
			if ((*tobj = get_obj_in_list_vis(ch, t, world[ch->in_room]->contents)) != nullptr)
				return true;

		// Та же причина, что и для персонажа выше: по миру предмет из триггера не ищем. Этот шаг
		// разрешало одно "найти предмет", в триггерах мира оно не кастуется. Предмет остается
		// искать в руках, на себе и в клетке -- шаги выше.
	} else {
		if (MUD::Spell(spell_id).AllowTarget(kTarFightSelf))
			if (ch->GetEnemy() != nullptr) {
				*tch = ch;
				return true;
			}
		if (MUD::Spell(spell_id).AllowTarget(kTarFightVict))
			if (ch->GetEnemy() != nullptr) {
				*tch = ch->GetEnemy();
				return true;
			}
		if (MUD::Spell(spell_id).AllowTarget(kTarCharRoom) && !MUD::Spell(spell_id).IsViolent()) {
			*tch = ch;
			return true;
		}
	}

	return false;
}

// cast a spell; can be called by mobiles, objects and rooms, and no
// level check is required. Note that mobs should generally use the
// normal 'cast' command (which must be patched to allow mobs to cast
// spells) as the spell system is designed to have a character caster,
// and this cast routine may overlook certain issues.
// LIMITATION: a target MUST exist for the spell unless the spell is
// set to TAR_IGNORE. Also, group spells are not permitted
// code borrowed from do_cast()
void do_dg_cast(void *go, Trigger *trig, int type, std::string cmd) {
	CharData *caster = nullptr;
	RoomData *caster_room = nullptr;
	int target = 0;
	bool dummy_mob = false;
	std::string argument = cmd;

	// need to get the caster or the room of the temporary caster
	switch (type) {
		case MOB_TRIGGER: caster = (CharData *) go;
			break;
		case WLD_TRIGGER: caster_room = (RoomData *) go;
			break;
		case OBJ_TRIGGER:
			caster_room = dg_room_of_obj((ObjData *) go);
			caster = dg_caster_owner_obj((ObjData *) go);
			if (!caster_room) {
				trig_log(trig, "dg_do_cast: unknown room for object-caster!");
				return;
			}
			break;
		default: trig_log(trig, "dg_do_cast: unknown trigger type!");
			return;
	}
	// parse: "DgCast 'spell name' target"
	auto quote1 = cmd.find_first_of("'!");
	if (quote1 == std::string::npos) {
		trig_log(trig, "dg_cast: needs spell name.");
		return;
	}
	auto quote2 = cmd.find_first_of("'!", quote1 + 1);
	if (quote2 == std::string::npos) {
		trig_log(trig, "dg_cast: needs spell name in `'s.");
		return;
	}
	std::string spell_name = cmd.substr(quote1 + 1, quote2 - quote1 - 1);
	std::string target_name;
	if (quote2 + 1 < cmd.size()) {
		target_name = cmd.substr(quote2 + 1);
		utils::TrimLeft(target_name);
	}

	auto spell_id = FixNameAndFindSpellId(spell_name.data());
	if (spell_id == ESpell::kUndefined) {
		trig_log(trig, fmt::format("dg_cast: invalid spell name, аргумент: ({})", argument.c_str()));
		return;
	}

	if (!caster) {
		caster = ReadMobile(kDgCasterProxy, kVirtual);
		if (!caster) {
			trig_log(trig, "dg_cast: Cannot load the caster mob!");
			return;
		}
		// set the caster's name to that of the object, or the gods....
		// take select pieces from char_to_room();
		dummy_mob = true;
		if (type == OBJ_TRIGGER) {
			// Имя духа во всех падежах строится от родительного падежа предмета
			const std::string &obj_gen = ((ObjData *) go)->get_PName(grammar::ECase::kGen);
			caster->set_npc_name(fmt::format("дух {}", obj_gen));
			caster->player_data.PNames[grammar::ECase::kNom] = fmt::format("дух {}", obj_gen);
			caster->player_data.PNames[grammar::ECase::kGen] = fmt::format("духа {}", obj_gen);
			caster->player_data.PNames[grammar::ECase::kDat] = fmt::format("духу {}", obj_gen);
			caster->player_data.PNames[grammar::ECase::kAcc] = fmt::format("духа {}", obj_gen);
			caster->player_data.PNames[grammar::ECase::kIns] = fmt::format("духом {}", obj_gen);
			caster->player_data.PNames[grammar::ECase::kPre] = fmt::format("духе {}", obj_gen);
		} else if (type == WLD_TRIGGER) {
			caster->set_npc_name("Боги");
			caster->player_data.PNames[grammar::ECase::kNom] = "Боги";
			caster->player_data.PNames[grammar::ECase::kGen] = "Богов";
			caster->player_data.PNames[grammar::ECase::kDat] = "Богам";
			caster->player_data.PNames[grammar::ECase::kAcc] = "Богов";
			caster->player_data.PNames[grammar::ECase::kIns] = "Богами";
			caster->player_data.PNames[grammar::ECase::kPre] = "Богах";
		}
		caster_room->people.push_front(caster);
		caster->in_room = GetRoomRnum(caster_room->vnum);
	}

	// в find_dg_cast_target можем и не попасть для инита нулями и в CallMagic пойдет мусор
	CharData *tch = nullptr;
	ObjData *tobj = nullptr;
	RoomData *troom = nullptr;

	// Причину неудачи ниже пишем один раз: раньше к разобранной причине ("victim not found",
	// "в разных клетках комнат") добавлялась ещё и общая строка "target not found", и в логе
	// на одну неудачу приходилось два сообщения.
	bool reason_logged = false;

	if (!target_name.empty() && target_name[0] == UID_CHAR) {
		tch = get_char(target_name.c_str());
		if (tch == nullptr) {
			trig_log(trig, fmt::format("dg_cast: victim ({}) not found, аргумент: {}", target_name.c_str() + 1, argument.c_str()));
			reason_logged = true;
		} else if (kNowhere == caster->in_room) {
			trig_log(trig, fmt::format("dg_cast: caster ({}) in kNowhere", caster->get_name().c_str()));
			reason_logged = true;
		} else if (kNowhere == tch->in_room) {
			// Цель успела умереть между "set target" и "dgcast": из комнаты её убирают сразу,
			// а из character_list -- только на следующем пульсе, поэтому get_char её ещё находит.
			// Без этой ветки такая цель попадала в "в разных клетках комнат" и уводила разбор
			// не в ту сторону (issue #3779).
			trig_log(trig, fmt::format("dg_cast: цель ({}) уже мертва, аргумент: {}", tch->get_name().c_str(), argument.c_str()));
			reason_logged = true;
		} else if (tch->in_room != caster->in_room) {
			trig_log(trig, fmt::format("dg_cast: caster ({}) and victim ({}) в разных клетках комнат", caster->get_name().c_str(), tch->get_name().c_str()));
			reason_logged = true;
		} else {
			target = 1;
			troom = world[caster->in_room];
		}
	} else {
		target = find_dg_cast_target(spell_id, target_name.c_str(), caster, &tch, &tobj, &troom);
		// Замечание зовет перевести цель на UID, поэтому оно уместно только там, где UID
		// вообще можно написать -- то есть у заклинаний, бьющих по персонажу в комнате.
		// Спрашиваем об этом само заклинание, а не результат поиска: одного "!tobj" мало,
		// tobj непустой только когда предмет нашелся. Если трупа в комнате уже нет,
		// "dgcast 'поднять труп' труп" получал замечание "цель задана текстом" -- хотя
		// UID-ветка do_dg_cast ищет только персонажа (get_char) и труп ей не назвать.
		//
		// Заодно отсюда уходят касты, которым цель не нужна вовсе: у kTarIgnore и kMagMasses
		// (массовые "гнев богов", "ледяной шторм") написанное имя движок не читает, менять
		// его на UID незачем.
		if (!tobj && MUD::Spell(spell_id).AllowTarget(kTarCharRoom)
			&& !target_name.empty() && target_name[0] != UID_CHAR && target_name[0] != UID_CHAR_ALL) {
			script_log_text_target(trig, "dgcast", target_name);
		}
	}
	if (target) {
		CallMagic(caster, tch, tobj, troom, spell_id, GetRealLevel(caster));
	} else if (!reason_logged && !IsObjectSpell(spell_id)) {
		// Цели не передали вовсе -- обычно %random.pc% в комнате, где живых игроков не осталось.
		// Прежнее "target not found" читалось как "цель была, но движок её не нашёл".
		//
		// У заклинания по предмету ненайденная цель -- обычное дело (труп сгнил, оружие сняли),
		// а не огрех триггера. Раньше здесь были поименно перечислены kResurrection и
		// kAnimateDead; kAnimateSkeleton в список не попал и сорил в лог наравне с ними, а
		// каждое новое предметное заклинание пришлось бы дописывать руками.
		trig_log(trig, target_name.empty()
					   ? fmt::format("dg_cast: цель не указана, аргумент: {}", argument)
					   : fmt::format("dg_cast: target not found, аргумент: {}", argument));
	}
	if (dummy_mob)
		ExtractCharFromWorld(caster, false);
}

// dgaffect <цель> <свойство> <значение> <длительность> [флаги] -- наложить аффект или снять его.
//
// Свойство (dg_affect::FindProperty) -- apply (аффект kWitchery с этой location, значение -- прибавка)
// или именной аффект (значение не используется, но писать его надо). Длительность: > 0 -- наложить,
// 0 -- снять, < 0 -- ошибка. Флаги (#3675): не указаны -- все из affects.xml; указаны (имена через |
// или число) -- задают тиканье, снятие и природу аффекта, остальное всё равно из affects.xml. Явный
// 0 -- "без этих флагов", так награда из триггера перестаёт сниматься магией.
void do_dg_affect(void * /*go*/, Script * /*sc*/, Trigger *trig, int/* script_type*/, std::string cmd) {
	std::string remains = cmd;
	utils::ExtractFirstArgument(remains, remains);                          // "dgaffect"
	std::string charname = utils::ExtractFirstArgument(remains, remains);   // target
	std::string property = utils::ExtractFirstArgument(remains, remains);   // property
	std::string value_p = utils::ExtractFirstArgument(remains, remains);    // value
	std::string duration_p = utils::ExtractFirstArgument(remains, remains); // duration
	std::string flags_p = remains;                                           // flags (optional)
	utils::Trim(flags_p);

	if (charname.empty() || property.empty() || value_p.empty() || duration_p.empty()) {
		trig_log(trig, "dg affect usage: <target> <property> <value> <duration> *<flags>");
		return;
	}

	const int value = atoi(value_p.c_str());
	const int duration = atoi(duration_p.c_str());
	if (duration < 0) {
		trig_log(trig, "dg_affect: need positive duration!");
		return;
	}

	const auto found = dg_affect::FindProperty(property);
	if (!found) {
		trig_log(trig, fmt::format("dg_affect: unknown property '{}'!", property));
		return;
	}
	const bool is_apply = found->kind == dg_affect::Property::EKind::kApply;

	std::optional<AffectFlags> explicit_flags;
	if (!flags_p.empty()) {
		std::string error;
		explicit_flags = dg_affect::ParseFlags(flags_p, error);
		if (!explicit_flags) {
			trig_log(trig, fmt::format("dg_affect: {} in '{}'!", error, flags_p));
			return;
		}
	}

	CharData *ch = get_char(charname.c_str());
	if (!ch) {
		trig_log(trig, "dg_affect: cannot locate target!");
		return;
	}

	if (duration == 0) {
		if (is_apply) {
			dg_affect::RemoveApply(ch, found->location);   // только эту прибавку, не все "чары"
		} else {
			RemoveAffectFromCharAndRecalculate(ch, found->affect);
		}
		return;
	}

	Affect<EApply> af;
	if (is_apply) {
		af.location = found->location;
		af.modifier = value;
		// issue.affect-migration: apply из триггера -- общая личность "чары" (kWitchery).
		af.affect_type = EAffect::kWitchery;
	} else {
		af.location = EApply::kNone;
		af.modifier = 0;
		af.affect_type = found->affect;
	}

	const AffectFlags config = affects::AffectFlagsByType(af.affect_type);
	AffectFlags flags = config;
	if (explicit_flags) {
		AffectFlags ignored;
		flags = dg_affect::ComposeFlags(config, *explicit_flags, ignored);
		if (ignored.any()) {
			trig_log(trig, fmt::format("dg_affect: flags '{}' are not set by a trigger and come from affects.xml",
									   flags_p));
		}
	}

	// Пульсы -- если аффект на самом деле тикает пульсами (флаг kAfPulsedec в итоговых флагах).
	// Раньше смотрели на число 4 в параметре, а флаг из параметра аффекту не доставался вовсе.
	if (flags.get(kAfPulsedec) && flags.get(kAfBattledec)) {
		// Боевой аффект: число из триггера -- раунды. В бою battle_affect_update снимает у моба
		// единицу за раунд, а у игрока -- час в его тиках (kSecsPerMudHour / kSecsPerPlayerAffect),
		// поэтому игроку срок переводим в тики, иначе он сгорал за первый же раунд.
		af.duration = CalcDuration(ch, ch, ESkill::kUndefined, duration, 0, 0, 0);
	} else if (flags.get(kAfPulsedec)) {
		af.duration = duration;
	} else {
		af.duration = CalcDuration(ch, ch, ESkill::kUndefined, duration * 2, 0, 0, 0);
	}

	if (explicit_flags) {
		af.battleflag = flags;
		ImposeAffectWithOwnFlags(ch, af);
	} else {
		ImposeAffect(ch, af);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
