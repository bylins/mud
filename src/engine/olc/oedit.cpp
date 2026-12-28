/************************************************************************
 * OasisOLC - oedit.c						v1.5	*
 * Copyright 1996 Harvey Gilpin.					*
 * Original author: Levork						*
* 									  *
*  $Author$                                                        *
*  $Date$                                           *
*  $Revision$                                                      *
 ************************************************************************/

#include "engine/db/world_objects.h"
#include "utils/russian_keys.h"
#include "utils/native_text.h"
#include "gameplay/fight/fight_messages.h"
#include "engine/db/obj_prototypes.h"
#include "engine/core/conf.h"
#include "engine/core/sysdep.h"
#include "engine/structs/structs.h"
#include "engine/core/comm.h"
#include "gameplay/magic/spells.h"
#include "utils/logger.h"
#include "utils/utils.h"
#include "utils/id_converter.h"
#include "engine/db/db.h"
#include "engine/db/world_data_source_manager.h"
#include "olc.h"
#include "engine/boot/legacy_files.h"
#include "engine/scripting/dg_olc.h"
#include "engine/scripting/dg_db_scripts.h"
#include "engine/scripting/dg_scripts.h"
#include "gameplay/crafting/im.h"
#include "gameplay/mechanics/depot.h"
#include "engine/entities/char_data.h"
#include "gameplay/clans/house.h"
#include "gameplay/skills/skills.h"
#include "gameplay/communication/parcel.h"
#include "gameplay/mechanics/liquid.h"
#include "gameplay/mechanics/corpse.h"
#include "gameplay/economics/shop_ext.h"
#include "gameplay/core/constants.h"
#include "gameplay/mechanics/sets_drop.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/zone.h"
#include "gameplay/skills/skills_info.h"
#include "gameplay/magic/spells_info.h"
#include "engine/db/global_objects.h"
#include "gameplay/mechanics/dungeons.h"
#include <sys/stat.h>
#include <fmt/format.h>

#include <array>
#include <vector>
#include <stack>

// * External variable declarations.
/*extern const char *item_types[];
extern const char *wear_bits[];
extern const char *extra_bits[];
extern const char *drinks[];
extern const char *apply_types[];
extern const char *container_bits[];
extern const char *anti_bits[];
extern const char *no_bits[];
extern const char *equipment_affects[];
extern const char *material_name[];
extern const char *ingradient_bits[];
extern const char *magic_container_bits[];*/
extern DescriptorData *descriptor_list;
extern int top_imrecipes;

void oedit_setup(DescriptorData *d, int real_num);
void oedit_object_copy(ObjData *dst, CObjectPrototype *src);
void oedit_save_internally(DescriptorData *d);
void oedit_parse(DescriptorData *d, char *arg);
void oedit_disp_spells_menu(DescriptorData *d);
void oedit_liquid_type(DescriptorData *d);
void oedit_disp_container_flags_menu(DescriptorData *d);
void oedit_disp_extradesc_menu(DescriptorData *d);
void oedit_disp_weapon_menu(DescriptorData *d);
void oedit_disp_val1_menu(DescriptorData *d);
void spellitem_values_menu(DescriptorData *d);   // issue.magic-items
void oedit_disp_val2_menu(DescriptorData *d);
void oedit_disp_val3_menu(DescriptorData *d);
void oedit_disp_val4_menu(DescriptorData *d);
void oedit_disp_type_menu(DescriptorData *d);
void oedit_disp_extra_menu(DescriptorData *d);
void oedit_disp_wear_menu(DescriptorData *d);
void oedit_disp_menu(DescriptorData *d);
void oedit_disp_skills_menu(DescriptorData *d);
void oedit_disp_receipts_menu(DescriptorData *d);
void oedit_disp_feats_menu(DescriptorData *d);
void oedit_disp_skills_mod_menu(DescriptorData *d);

// ------------------------------------------------------------------------
//  Utility and exported functions
// ------------------------------------------------------------------------
//***********************************************************************

void oedit_setup(DescriptorData *d, int real_num)
/*++
   Подготовка данных для редактирования объекта.
      d        - OLC дескриптор
      real_num - RNUM исходного объекта, новый -1
--*/
{
	ObjData *obj;
	const auto vnum = OLC_NUM(d);

	NEWCREATE(obj, vnum);

	if (real_num == -1) {
		obj->set_aliases("новый предмет");
		obj->set_description("что-то новое лежит здесь");
		obj->set_short_description("новый предмет");
		obj->set_PName(grammar::ECase::kNom, "это что");
		obj->set_PName(grammar::ECase::kGen, "нету чего");
		obj->set_PName(grammar::ECase::kDat, "привязать к чему");
		obj->set_PName(grammar::ECase::kAcc, "взять что");
		obj->set_PName(grammar::ECase::kIns, "вооружиться чем");
		obj->set_PName(grammar::ECase::kPre, "говорить о чем");
		obj->set_wear_flags(to_underlying(EWearFlag::kTake));
	} else {
		obj->clone_olc_object_from_prototype(vnum);
		obj->set_rnum(real_num);
		if (obj->get_type() == EObjType::kLiquidContainer) {
//			if (obj->get_val(1) > 0) {
				name_from_drinkcon(obj);
//			}
		}
	}

	OLC_OBJ(d) = obj;
	OLC_ITEM_TYPE(d) = OBJ_TRIGGER;
	oedit_disp_menu(d);
	OLC_VAL(d) = 0;
}

// * Обновление данных у конкретной шмотки
namespace {

// Привести триггеры экземпляра к новому списку прототипа: снять убранные из прототипа, навесить
// добавленные. Оставшиеся не трогаем (их переменные и ожидания живут дальше), навешенные руками
// (attach) тоже.
void SyncProtoTriggers(ObjData *obj, const ObjData::triggers_list_t &old_list,
					   const ObjData::triggers_list_t &new_list) {
	const auto has = [](const ObjData::triggers_list_t &list, const ObjVnum vnum) {
		return std::find(list.begin(), list.end(), vnum) != list.end();
	};
	for (const auto vnum : old_list) {
		if (!has(new_list, vnum)) {
			while (obj->get_script()->remove_trigger(vnum)) {
			}
		}
	}
	for (const auto vnum : new_list) {
		if (!has(old_list, vnum)) {
			AttachProtoTriggerToObj(obj, vnum);
		}
	}
}

} // namespace

void olc_update_object(int robj_num, ObjData *obj, ObjData *olc_obj) {
	// Итак, нашел объект
	// Внимание! Таймер объекта, его состояние и т.д. обновятся!

	// Удаляю его строки и т.д.
	// прототип скрипта не удалится, т.к. его у экземпляра нету
	// скрипт не удалится, т.к. его не удаляю

	bool fullUpdate = true; //флажок если дальше делать выборочные шаги
	/*if (obj->get_crafter_uid()) //Если шмотка крафченная
		fullUpdate = false;*/

	// Предмет из строящейся зоны помечен kTransformed при загрузке, но кодом не менялся: билдер
	// правит прототип и должен сразу видеть правку на загруженном предмете.
	const bool test_object = IsTestZoneObject(robj_num);

	//если объект изменен кодом
	if (obj->has_flag(EObjFlag::kTransformed) && !test_object)
		fullUpdate = false;

	if (!fullUpdate) {
		//тут можно вставить изменение объекта ограниченное
		//в obj лежит объект, в olc_proto лежит прототип
		return;
	}


	// Сохраняю текущую игровую информацию
	ObjData tmp(*obj);
	// Прототип в obj_proto еще прежний: новый кладется туда после обновления экземпляров.
	const ObjData::triggers_list_t old_triggers = obj_proto.proto_script(robj_num);

	// Копируем все поля из отредактированного нами объекта OLC_OBJ
	*obj = *olc_obj;

	//Восстанавливаем падежи если объект поренеймлен
	if (tmp.get_is_rename()) {
		obj->copy_name_from(&tmp);
		obj->set_is_rename(true);
	}
	// меняем на значения из шмоток в текущем мире
	obj->clear_proto_script();
	obj->set_unique_id(tmp.get_unique_id());
	obj->set_uid(tmp.get_uid()); // аук работает не по рнум а по id объекта, поэтому вернем и его
	obj->set_in_room(tmp.get_in_room());
	obj->set_rnum(robj_num);
	obj->set_owner(tmp.get_owner());
	obj->set_crafter_uid(tmp.get_crafter_uid());
	obj->set_carried_by(tmp.get_carried_by());
	obj->set_worn_by(tmp.get_worn_by());
	obj->set_worn_on(tmp.get_worn_on());
	obj->set_in_obj(tmp.get_in_obj());
	obj->set_contains(tmp.get_contains());
	obj->set_next_content(tmp.get_next_content());
	obj->set_next(tmp.get_next());
	obj->set_script(tmp.get_script());
	SyncProtoTriggers(obj, old_triggers, olc_obj->get_proto_script());
	if (test_object) {
		SetTestZoneObjectFlags(obj);
	}
	// для name_list
	obj->set_serial_num(tmp.get_serial_num());
	obj->set_current_durability((&tmp)->get_current_durability());
//	если таймер шмота в текущем мире меньше чем установленный, восстанавливаем его.
	if (tmp.get_timer() < olc_obj->get_timer()) {
		obj->set_timer(tmp.get_timer());
	}
	// емкостям сохраняем жидкость и кол-во глотков, во избежание жалоб
	if (tmp.get_type() == EObjType::kLiquidContainer
		&& obj->get_type() == EObjType::kLiquidContainer) {
		obj->set_val(1, GET_OBJ_VAL(&tmp, 1)); //кол-во глотков
		if (is_potion(&tmp)) {
			obj->set_val(2, GET_OBJ_VAL(&tmp, 2)); //описание жидкости
		}
		// сохранение в случае перелитых заклов
		// пока там ничего кроме заклов и нет - копируем весь values
		if (tmp.GetPotionValueKey(ObjVal::EValueKey::kPotionProtoVnum) > 0) {
			obj->SetPotionValues(tmp.get_all_values());
		}
	}
	if (tmp.has_flag(EObjFlag::kTicktimer))//если у старого объекта запущен таймер
	{
		obj->set_extra_flag(EObjFlag::kTicktimer);//ставим флаг таймер запущен
	}
	if (tmp.has_flag(EObjFlag::kNamed))//если у старого объекта стоит флаг именной предмет
	{
		obj->set_extra_flag(EObjFlag::kNamed);//ставим флаг именной предмет
	}
	//восстанавливаем метки, если они были
	if (tmp.get_custom_label()) {
		// custom_label is now a value-type with deep copy (issue #3568)
		obj->set_custom_label(std::make_shared<custom_label>(*tmp.get_custom_label()));
	}
	// восстановим значения ингра. У магкомпонента (сердце и пр.) per-instance данные лежат в
	// values: val[3] (IM_INDEX_SLOT) -- vnum моба-источника, из него при загрузке проставляется
	// имя ("сердце @p1" -> "сердце дракона"). Полное обновление выше (*obj = *olc_obj) затирает
	// values прототипными; val[3] раньше НЕ восстанавливали, из-за чего у держащихся сердец
	// слетал моб (val[3] становился прототипной 1). Имя восстанавливает ветка is_rename выше --
	// im_assign_power ставит этот флаг при выпадении, а короткий формат его теперь сохраняет.
	if (tmp.get_type() == EObjType::kMagicComponent) {
		obj->set_val(0, tmp.get_val(0));
		obj->set_val(1, tmp.get_val(1));
		obj->set_val(2, tmp.get_val(2));
		obj->set_val(3, tmp.get_val(3));
	}
	// Пересчитываем deadline в ObjDecayManager на основании актуальных полей:
	// *obj = *olc_obj выше затирает extra_flags значениями из прототипа
	// (в частности kTicktimer, снятый при загрузке прототипа), и deadline в
	// decay_manager становится рассогласованным с m_timer. Без этого вызова
	// get_timer() у живого экземпляра начинает возвращать UNLIMITED_TIMER
	// (2147483647), см. issue #3186.
	world_objects.decay_manager().on_timer_changed(obj);
}

// * Обновление полей объектов при изменении их прототипа через олц.
void olc_update_objects(int robj_num, ObjData *olc_obj) {
	world_objects.foreach_with_rnum(robj_num, [&](const ObjData::shared_ptr &object) {
		olc_update_object(robj_num, object.get(), olc_obj);
		// Сменились триггеры (случайные) или флаг именного предмета.
		world_objects.update_obj_indices(object.get());
	});
	Depot::olc_update_from_proto(robj_num, olc_obj);
	Parcel::olc_update_from_proto(robj_num, olc_obj);
}

//------------------------------------------------------------------------

void oedit_save_internally(DescriptorData *d) {
	int robj_num;

	robj_num = OLC_OBJ(d)->get_rnum();
	ObjSystem::init_ilvl(OLC_OBJ(d));
	// * Write object to internal tables.
	if (robj_num >= 0) {    /*
		 * We need to run through each and every object currently in the
		 * game to see which ones are pointing to this prototype.
		 * if object is pointing to this prototype, then we need to replace it
		 * with the new one.
		 */
		log("[OEdit] Save object to mem %d", GET_OBJ_VNUM(OLC_OBJ(d)));
		olc_update_objects(robj_num, OLC_OBJ(d));

		// Все существующие в мире объекты обновлены согласно новому прототипу
		// Строки в этих объектах как ссылки на данные прототипа

		// Копирую новый прототип в массив
		// Использовать функцию oedit_object_copy() нельзя,
		// т.к. будут изменены указатели на данные прототипа
		obj_proto.set_rnum(robj_num, OLC_OBJ(d));    // old prototype will be deleted automatically
		// OLC_OBJ(d) удалять не нужно, т.к. он перенесен в массив
		// прототипов
	} else {
		// It's a new object, we must build new tables to contain it.
		log("[OEdit] Save mem an disk new %d(%zd/%zd)", OLC_NUM(d), 1 + obj_proto.size(), sizeof(ObjData));
		const size_t index = obj_proto.add(OLC_OBJ(d), OLC_NUM(d));
		const ZoneRnum zrn = get_zone_rnum_by_obj_vnum(OLC_NUM(d));
		obj_proto.zone(index, zrn);
	}

//	olc_add_to_save_list(zone_table[OLC_ZNUM(d)].vnum, OLC_SAVE_OBJ);
	// Save only this specific object (vnum = OLC_NUM(d))
	auto* data_source = world_loader::WorldDataSourceManager::Instance().GetDataSource();
	data_source->SaveObjects(OLC_ZNUM(d), OLC_NUM(d));
}

//------------------------------------------------------------------------

void oedit_save_to_disk(ZoneRnum zone_num, const LegacyFiles &files) {
	int counter, counter2, realcounter;
	FILE *fp;

	if (zone_table[zone_num].vnum >= dungeons::kZoneStartDungeons) {
			mudlog(fmt::format("Отказ сохранения зоны {} на диск.", zone_table[zone_num].vnum),
				   CMP, kLvlGreatGod, SYSLOG, true);
			return;
	}
	// Локальные буферы: запись legacy-файла шла через глобальные buf/buf1/buf2 (#3814).
	const std::string tmp_path = files.TempFile(DB_BOOT_OBJ, zone_table[zone_num].vnum).string();
	char flags[kMaxStringLength];   // приёмник tascii, ему нужен char *
	if (!(fp = fopen(tmp_path.c_str(), "w+"))) {
		mudlog("SYSERR: OLC: Cannot open objects file!", BRF, kLvlBuilder, SYSLOG, true);
		return;
	}
	// * Start running through all objects in this zone.
	for (counter = zone_table[zone_num].vnum * 100; counter <= zone_table[zone_num].top; counter++) {
		if ((realcounter = GetObjRnum(counter)) >= 0) {
			const auto &obj = obj_proto[realcounter];
			const std::string action_desc = strip_string(obj->get_action_description());
			*flags = '\0';
			obj->get_affect_flags().tascii(kFlagPlanes, flags, sizeof(flags));
			obj->get_anti_flags().tascii(kFlagPlanes, flags, sizeof(flags));
			obj->get_no_flags().tascii(kFlagPlanes, flags, sizeof(flags));
			size_t flags_len = strlen(flags);
			snprintf(flags + flags_len, sizeof(flags) - flags_len, "\n%d ", obj->get_type());
			obj->get_extra_flags().tascii(kFlagPlanes, flags, sizeof(flags));
			const auto wear_flags = obj->get_wear_flags();
			tascii(&wear_flags, 1, flags, sizeof(flags));
			strncat(flags, "\n", sizeof(flags) - strlen(flags) - 1);

			fprintf(fp, "#%d\n"
						"%s~\n"
						"%s~\n"
						"%s~\n"
						"%s~\n"
						"%s~\n"
						"%s~\n"
						"%s~\n"
						"%s~\n"
						"%s~\n"
						"%d %d %d %d\n"
						"%d %d %d %d\n"
						"%s"
						"%d %d %d %d\n"
						"%d %d %d %d\n",
					obj->get_vnum(),
					!obj->get_aliases().empty() ? obj->get_aliases().c_str() : "undefined",
					!obj->get_PName(grammar::ECase::kNom).empty() ? obj->get_PName(grammar::ECase::kNom).c_str() : "что-то",
					!obj->get_PName(grammar::ECase::kGen).empty() ? obj->get_PName(grammar::ECase::kGen).c_str() : "чего-то",
					!obj->get_PName(grammar::ECase::kDat).empty() ? obj->get_PName(grammar::ECase::kDat).c_str() : "чему-то",
					!obj->get_PName(grammar::ECase::kAcc).empty() ? obj->get_PName(grammar::ECase::kAcc).c_str() : "что-то",
					!obj->get_PName(grammar::ECase::kIns).empty() ? obj->get_PName(grammar::ECase::kIns).c_str() : "чем-то",
					!obj->get_PName(grammar::ECase::kPre).empty() ? obj->get_PName(grammar::ECase::kPre).c_str() : "о чем-то",
					// Пустое описание -- предмет не виден в списке комнаты; подставлять сюда
					// "undefined" нельзя, это делает его видимым.
					obj->get_description().c_str(),
					action_desc.c_str(),
					obj->get_spec_param(), obj->get_maximum_durability(), obj->get_current_durability(),
					obj->get_material(), to_underlying(GET_OBJ_SEX(obj)),
					obj->get_timer(), to_underlying(obj->get_spell()),
					obj->get_level(), flags, GET_OBJ_VAL(obj, 0),
					GET_OBJ_VAL(obj, 1), GET_OBJ_VAL(obj, 2),
					GET_OBJ_VAL(obj, 3), obj->get_weight(),
					obj->get_cost(), obj->get_rent_off(), obj->get_rent_on());

			script_save_to_disk(fp, obj.get(), OBJ_TRIGGER);

			// 0 -- "в мир не загружается", его тоже пишем: без строки M при загрузке
			// встанет значение по умолчанию (без ограничения).
			if (obj->get_max_in_world() != ObjData::DEFAULT_MAX_IN_WORLD) {
				fprintf(fp, "M %d\n", obj->get_max_in_world());
			}

			if (obj->get_minimum_remorts() != 0) {
				fprintf(fp, "R %d\n", obj->get_minimum_remorts());
			}

			// * Do we have extra descriptions?
			for (const auto &ex_desc : obj->get_ex_description()) {
				// * Sanity check to prevent nasty protection faults.
				if (ex_desc.keyword.empty()
					|| ex_desc.description.empty()) {
					mudlog("SYSERR: OLC: oedit_save_to_disk: Corrupt ex_desc!",
						   BRF, kLvlBuilder, SYSLOG, true);
					continue;
				}
				fprintf(fp, "E\n" "%s~\n" "%s~\n", ex_desc.keyword.c_str(),
						strip_string(ex_desc.description).c_str());
			}
			// * Do we have affects?
			for (counter2 = 0; counter2 < kMaxObjAffect; counter2++) {
				if (obj->get_affected(counter2).location
					&& obj->get_affected(counter2).modifier) {
					fprintf(fp, "A\n%d %d\n",
							obj->get_affected(counter2).location,
							obj->get_affected(counter2).modifier);
				}
			}

			if (obj->has_skills()) {
				CObjectPrototype::skills_t skills;
				obj->get_skills(skills);
				for (const auto &it : skills) {
					fprintf(fp, "S\n%d %d\n", to_underlying(it.first), it.second);
				}
			}

			// ObjVal
			const auto values = obj->get_all_values().print_to_zone();
			if (!values.empty()) {
				fprintf(fp, "%s", values.c_str());
			}
		}
	}

	// * Write the final line, close the file.
	fprintf(fp, "$\n$\n");
	fclose(fp);
	files.CommitZoneFile(DB_BOOT_OBJ, zone_table[zone_num].vnum);
	olc_remove_from_save_list(zone_table[zone_num].vnum, OLC_SAVE_OBJ);
}

// **************************************************************************
// * Menu functions                                                         *
// **************************************************************************

// * For container flags.
void oedit_disp_container_flags_menu(DescriptorData *d) {

#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	SendMsgToChar(fmt::format("{}1{}) Закрываем\r\n"
			 "{}2{}) Нельзя взломать\r\n"
			 "{}3{}) Закрыт\r\n"
			 "{}4{}) Заперт\r\n"
			 "Флаги контейнера: {}{}{}\r\n"
			 "Выберите флаг, 0 - выход : ", grn, nrm, grn, nrm, grn, nrm, grn, nrm, cyn,
			 sprintbit(GET_OBJ_VAL(OLC_OBJ(d), 1), container_bits), nrm), d->character.get());
}

// * For extra descriptions.
void oedit_disp_extradesc_menu(DescriptorData *d) {
	auto &descs = OLC_OBJ(d)->ex_descriptions();
	const int idx = OLC_DESC(d);
	const ExtraDescription &extra_desc = descs[idx];
	const bool has_next = (idx + 1 < static_cast<int>(descs.size()));
	const char *next_desc = !has_next ? "<Not set>\r\n" : "Set.";
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	SendMsgToChar(fmt::format("Меню экстрадескрипторов\r\n"
			 "{}1{}) Ключ: {}{}\r\n"
			 "{}2{}) Описание:\r\n{}{}\r\n"
			 "{}3{}) Следующий дескриптор: {}\r\n"
			 "{}0{}) Выход\r\n"
			 "Ваш выбор : ", grn, nrm, yel, !extra_desc.keyword.empty() ? extra_desc.keyword : "<NONE>", grn, nrm, yel, !extra_desc.description.empty() ? extra_desc.description : "<NONE>", grn, nrm, next_desc, grn, nrm), d->character.get());
	OLC_MODE(d) = OEDIT_EXTRADESC_MENU;
}

// * Ask for *which* apply to edit.
void oedit_disp_prompt_apply_menu(DescriptorData *d) {
	int counter;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (counter = 0; counter < kMaxObjAffect; counter++) {
		if (OLC_OBJ(d)->get_affected(counter).modifier) {
			std::string apply_line =
				fmt::format(" {}{}{}) {:+} to {}", grn, counter + 1, nrm,
							OLC_OBJ(d)->get_affected(counter).modifier,
							GetTypeName(OLC_OBJ(d)->get_affected(counter).location, apply_types));
			if (IsNegativeApply(OLC_OBJ(d)->get_affected(counter).location)) {
				apply_line += "   &g(в + ухудшает)&n";
			}
			SendMsgToChar(apply_line, d->character.get());
			SendMsgToChar("\r\n", d->character.get());
		} else {
			SendMsgToChar(fmt::format("{}{}{}) Ничего.\r\n", grn, counter + 1, nrm), d->character.get());
		}
	}
	SendMsgToChar("\r\nВыберите изменяемый аффект (0 - выход) : ", d->character.get());
	OLC_MODE(d) = OEDIT_PROMPT_APPLY;
}

// * Ask for liquid type.
void oedit_liquid_type(DescriptorData *d) {
	int counter, columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (counter = 0; counter < NUM_LIQ_TYPES; counter++) {
		SendMsgToChar(fmt::format(" {}{:2d}{}) {}{:<20.20} {}",
									  grn, counter, nrm, yel, drinks[counter], !(++columns % 2) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar(fmt::format("\r\n{}Выберите тип жидкости : ", nrm), d->character.get());
	OLC_MODE(d) = OEDIT_VALUE_3;
}

void show_apply_olc(DescriptorData *d) {
	int counter, columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (counter = 0; counter < EApply::kNumberApplies; counter++) {
		SendMsgToChar(fmt::format("{}{:2d}{}) {:<40.40} {}",
									  grn, counter, nrm, apply_types[counter], !(++columns % 3) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar("\r\nЧто добавляем (0 - выход) : ", d->character.get());
}

// * The actual apply to set.
void oedit_disp_apply_menu(DescriptorData *d) {
	show_apply_olc(d);
	OLC_MODE(d) = OEDIT_APPLY;
}

// * Weapon type.
void oedit_disp_weapon_menu(DescriptorData *d) {
	int counter, columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (counter = 0; counter < NUM_ATTACK_TYPES; counter++) {
		SendMsgToChar(fmt::format("{}{:2d}{}) {:<20.20} {}",
									  grn, counter, nrm, fight::GetAttackTypeDescription(counter).c_str(), !(++columns % 2) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar("\r\nВыберите тип удара (0 - выход): ", d->character.get());
}

// * Spell type.
void oedit_disp_spells_menu(DescriptorData *d) {
	int columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
		if (MUD::Spell(spell_id).IsInvalid()) {
			continue;
		}
		SendMsgToChar(fmt::format("{}{:2d}{}) {}{:<30.30} {}",
									  grn, to_underlying(spell_id), nrm, yel, MUD::Spell(spell_id).GetCName(), !(++columns % 4) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar(fmt::format("\r\n{}Выберите магию (0 - выход) : ", nrm), d->character.get());
}

void oedit_disp_skills2_menu(DescriptorData *d) {
	int columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (auto skill_id = ESkill::kFirst; skill_id <= ESkill::kLast; ++skill_id) {
		if (MUD::Skills().IsInvalid(skill_id)) {
			continue;
		}

		SendMsgToChar(fmt::format("{}{:2d}{}) {}{:<20.20} {}",
									  grn, to_underlying(skill_id), nrm, yel, MUD::Skill(skill_id).GetName(), !(++columns % 3) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar(fmt::format("\r\n{}Выберите умение (0 - выход) : ", nrm), d->character.get());
}

void oedit_disp_receipts_menu(DescriptorData *d) {
	int columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (int counter = 0; counter <= top_imrecipes; counter++) {
		SendMsgToChar(fmt::format("{}{:2d}{}) {}{:<20.20} {}",
									  grn, counter, nrm, yel, imrecipes[counter].name, !(++columns % 3) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar(fmt::format("\r\n{}Выберите рецепт : ", nrm), d->character.get());
}

void oedit_disp_feats_menu(DescriptorData *d) {
	int columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (const auto &feat : MUD::Feats()) {
		if (feat.IsInvalid()) {
			continue;
		}

		SendMsgToChar(fmt::format("{}{:2d}{}) {}{:<20.20} {}",
									  grn, to_underlying(feat.GetId()), nrm, yel, feat.GetCName(), !(++columns % 3) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar(fmt::format("\r\n{}Выберите способность (0 - выход) : ", nrm), d->character.get());
}

void oedit_disp_skills_mod_menu(DescriptorData *d) {
	int columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	int percent;
	std::string percent_str;
	for (auto skill_id = ESkill::kFirst; skill_id <= ESkill::kLast; ++skill_id) {
		if (MUD::Skills().IsInvalid(skill_id)) {
			continue;
		}

		percent = OLC_OBJ(d)->get_skill(skill_id);
		if (percent != 0) {
			percent_str = fmt::format("{}[{:3}]{}", cyn, percent, nrm);
		} else {
			percent_str = "     ";
		}
		SendMsgToChar(fmt::format("{}{:3d}{}) {:>25}{}{}",
									  grn, to_underlying(skill_id), nrm, MUD::Skill(skill_id).GetName(), percent_str, !(++columns % 2) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar("\r\nУкажите номер и уровень владения умением (0 - конец) : ", d->character.get());
}

// * Object value #1
void oedit_disp_val1_menu(DescriptorData *d) {
	OLC_MODE(d) = OEDIT_VALUE_1;
	switch (OLC_OBJ(d)->get_type()) {
		case EObjType::kLightSource:
			// * values 0 and 1 are unused.. jump to 2
			oedit_disp_val3_menu(d);
			break;

		case EObjType::kScroll:
		case EObjType::kWand:
		case EObjType::kStaff:
		case EObjType::kPotion: SendMsgToChar("Уровень заклинания : ", d->character.get());
			break;

		case EObjType::kWeapon:
			// val[0] у оружия в бою не читается (см. fight_hit.cpp), так что и спрашивать
			// его незачем -- сразу к кубикам урона, как это сделано для источников света.
			oedit_disp_val2_menu(d);
			break;

		case EObjType::kArmor:
		case EObjType::kLightArmor:
		case EObjType::kMediumArmor:
		case EObjType::kHeavyArmor: SendMsgToChar("Изменяет АС на : ", d->character.get());
			break;

		case EObjType::kContainer: SendMsgToChar("Максимально вместимый вес : ", d->character.get());
			break;

		case EObjType::kLiquidContainer:
		case EObjType::kFountain: SendMsgToChar("Количество глотков : ", d->character.get());
			break;

		case EObjType::kFood: SendMsgToChar("На сколько часов насыщает : ", d->character.get());
			break;

		case EObjType::kMoney: SendMsgToChar("Сумма : ", d->character.get());
			break;

		case EObjType::kNote:
			// * This is supposed to be language, but it's unused.
			break;

		case EObjType::kBook: {
			// названия типов книг -- из единого источника GetBookTypeName (enum EBook)
			std::string menu;
			for (int bt = EBook::kSpell; bt <= EBook::kFeat; ++bt) {
				menu += fmt::format("{}{}{}) {}{}\r\n", grn, bt, nrm, yel, GetBookTypeName(static_cast<EBook>(bt)));
			}
			menu += fmt::format("{}Выберите тип книги : ", nrm);
			SendMsgToChar(menu, d->character.get());
			break;
		}

		case EObjType::kMagicIngredient:
			SendMsgToChar("Первый байт - лаг после применения в сек, 6 бит - уровень : ",
						 d->character.get());
			break;

		case EObjType::kMagicComponent: oedit_disp_val4_menu(d);
			break;

		case EObjType::kCraftMaterial: SendMsgToChar("Уровень игрока для использования + морт * 2: ", d->character.get());
			break;

		case EObjType::kBandage: SendMsgToChar("Хитов в секунду: ", d->character.get());
			break;

		case EObjType::kEnchant: SendMsgToChar("Изменяет вес: ", d->character.get());
			break;
		case EObjType::kMagicContaner:
		case EObjType::kMagicArrow: oedit_disp_spells_menu(d);
			break;

		default: oedit_disp_menu(d);
	}
}

// * Object value #2
void oedit_disp_val2_menu(DescriptorData *d) {
	OLC_MODE(d) = OEDIT_VALUE_2;
	switch (OLC_OBJ(d)->get_type()) {
		case EObjType::kScroll:
		case EObjType::kPotion: oedit_disp_spells_menu(d);
			break;

		case EObjType::kWand:
		case EObjType::kStaff: SendMsgToChar("Количество зарядов : ", d->character.get());
			break;

		case EObjType::kWeapon: SendMsgToChar("Количество бросков кубика : ", d->character.get());
			break;

		case EObjType::kArmor:
		case EObjType::kLightArmor:
		case EObjType::kMediumArmor:
		case EObjType::kHeavyArmor: SendMsgToChar("Изменяет броню на : ", d->character.get());
			break;

		case EObjType::kFood:
			// * Values 2 and 3 are unused, jump to 4...Odd.
			oedit_disp_val4_menu(d);
			break;

		case EObjType::kMoney: {
			// В предмет пишется внум валюты из cfg/economics/currencies.xml, поэтому и список
			// строится по нему, с внумами в качестве номеров. Раньше здесь были зашитые позиции
			// 0-3, а под номером 3 в конфиге не снежинки, а бронзовые гривны (#4296).
			std::string menu;
			for (const auto &currency : MUD::Currencies()) {
				if (currencies::CanBeMoneyObject(currency)) {
					menu += fmt::format("{}{:>2}{}) {}{}\r\n", grn, currency.GetId(), nrm, yel, currency.GetName());
				}
			}
			SendMsgToChar(menu + fmt::format("{}Выберите валюту : ", nrm), d->character.get());
			break;
		}

		case EObjType::kContainer:
			// * These are flags, needs a bit of special handling.
			oedit_disp_container_flags_menu(d);
			break;

		case EObjType::kLiquidContainer:
		case EObjType::kFountain: SendMsgToChar("Начальное количество глотков : ", d->character.get());
			break;

		case EObjType::kBook:
			switch (GET_OBJ_VAL(OLC_OBJ(d), 0)) {
				case EBook::kSpell: oedit_disp_spells_menu(d);
					break;

				case EBook::kSkill:
				case EBook::kSkillUpgrade: oedit_disp_skills2_menu(d);
					break;

				case EBook::kReceipt: oedit_disp_receipts_menu(d);
					break;

				case EBook::kFeat: oedit_disp_feats_menu(d);
					break;

				default: oedit_disp_val4_menu(d);
			}
			break;

		case EObjType::kMagicIngredient: SendMsgToChar("Виртуальный номер прототипа  : ", d->character.get());
			break;

		case EObjType::kCraftMaterial: SendMsgToChar("Введите VNUM прототипа: ", d->character.get());
			break;

		case EObjType::kMagicContaner: SendMsgToChar("Объем колчана: ", d->character.get());
			break;

		case EObjType::kMagicArrow: SendMsgToChar("Размер пучка: ", d->character.get());
			break;

		default: oedit_disp_menu(d);
	}
}

// * Object value #3
void oedit_disp_val3_menu(DescriptorData *d) {
	OLC_MODE(d) = OEDIT_VALUE_3;
	switch (OLC_OBJ(d)->get_type()) {
		case EObjType::kLightSource:
			SendMsgToChar("Длительность горения (0 = погасла, -1 - вечный свет) : ",
						 d->character.get());
			break;

		case EObjType::kScroll:
		case EObjType::kPotion: oedit_disp_spells_menu(d);
			break;

		case EObjType::kWand:
		case EObjType::kStaff: SendMsgToChar("Осталось зарядов : ", d->character.get());
			break;

		case EObjType::kWeapon: SendMsgToChar("Количество граней кубика : ", d->character.get());
			break;

		case EObjType::kContainer:
			SendMsgToChar("Vnum ключа для контейнера (-1 - нет ключа) : ",
						 d->character.get());
			break;

		case EObjType::kLiquidContainer:
		case EObjType::kFountain: oedit_liquid_type(d);
			break;

		case EObjType::kBook:
//		SendMsgToChar("Уровень изучения (+ к умению если тип = 2 ) : ", d->character);
			switch (GET_OBJ_VAL(OLC_OBJ(d), 0)) {
				case EBook::kSkill: SendMsgToChar("Введите уровень изучения : ", d->character.get());
					break;
				case EBook::kSkillUpgrade: SendMsgToChar("На сколько увеличится умение : ", d->character.get());
					break;
				default: oedit_disp_val4_menu(d);
			}
			break;

		case EObjType::kMagicIngredient: SendMsgToChar("Сколько раз можно использовать : ", d->character.get());
			break;

		case EObjType::kCraftMaterial: SendMsgToChar("Введите силу ингридиента: ", d->character.get());
			break;

		case EObjType::kMagicContaner:
		case EObjType::kMagicArrow: SendMsgToChar("Количество стрел: ", d->character.get());
			break;

		default: oedit_disp_menu(d);
	}
}

// * Object value #4
void oedit_disp_val4_menu(DescriptorData *d) {
	OLC_MODE(d) = OEDIT_VALUE_4;
	switch (OLC_OBJ(d)->get_type()) {
		case EObjType::kScroll:
		case EObjType::kWand:
		case EObjType::kStaff: oedit_disp_spells_menu(d);
			break;

		// issue.potion-potency: для зелья последнее значение (val3) -- это зашитая
		// сила заклинания (potency), а не третье заклинание. Дизайнер задаёт либо число,
		// либо "roll" -- бросок силы по формуле первого заклинания зелья.
		case EObjType::kPotion:
			SendMsgToChar("Сила зелья (potency) -- ей зелье кастует заклинания, не завися от статов выпившего.\r\n"
						 "Введите число, либо \"roll\" -- бросить силу по формуле 1-го заклинания зелья (0 - без силы): ",
						 d->character.get());
			break;

		case EObjType::kWeapon: oedit_disp_weapon_menu(d);
			break;

		case EObjType::kLiquidContainer:
		case EObjType::kFountain:
		case EObjType::kFood:
			SendMsgToChar("Отравлено (0 - не отравлено, 1 - отравлено, >1 - таймер) : ",
						 d->character.get());
			break;

		case EObjType::kBook:
			switch (GET_OBJ_VAL(OLC_OBJ(d), 0)) {
				case EBook::kSkillUpgrade:
					SendMsgToChar("Максимальный % умения :\r\n"
								 "Если <= 0, то учитывается только макс. возможный навык игрока на данном реморте.\r\n"
								 "Если > 0, то учитывается только данное значение без учета макс. навыка игрока.\r\n",
								 d->character.get());
					break;

				default: OLC_VAL(d) = 1;
					oedit_disp_menu(d);
			}
			break;

		case EObjType::kMagicComponent:
			// названия классов -- из единого источника GetIngredientClassName
			SendMsgToChar(fmt::format("Класс ингредиента (0-{}, 1-{}, 2-{}): ",
										  GetIngredientClassName(EIngredientClass::kRosl), GetIngredientClassName(EIngredientClass::kJiv), GetIngredientClassName(EIngredientClass::kTverd)),
						  d->character.get());
			break;

		case EObjType::kCraftMaterial: SendMsgToChar("Введите условный уровень: ", d->character.get());
			break;

		case EObjType::kContainer: SendMsgToChar("Введите сложность замка (0-1000): ", d->character.get());
			break;

		default: oedit_disp_menu(d);
	}
}

// * Object type.
void oedit_disp_type_menu(DescriptorData *d) {
	int counter, columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (counter = 0; counter < NUM_ITEM_TYPES; counter++) {
		SendMsgToChar(fmt::format("{}{:2d}{}) {:<20.20} {}",
									  grn, counter, nrm, item_types[counter], !(++columns % 2) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar("\r\nВыберите тип предмета : ", d->character.get());
}

// * Object extra flags.
void oedit_disp_extra_menu(DescriptorData *d) {
	disp_planes_values(d, extra_bits, 2);
	const std::string flags_line = OLC_OBJ(d)->get_extra_flags().sprintbits(extra_bits, ",", 5);
	SendMsgToChar(fmt::format("\r\nЭкстрафлаги: {}{}{}\r\n" "Выберите экстрафлаг: (помеченное '*' пользоваться вдумчиво. 0 - выход) : ", cyn, flags_line, nrm), d->character.get());
}

void oedit_disp_anti_menu(DescriptorData *d) {
	disp_planes_values(d, anti_bits, 2);
	const std::string flags_line = OLC_OBJ(d)->get_anti_flags().sprintbits(anti_bits, ",", 5);
	SendMsgToChar(fmt::format("\r\nПредмет запрещен для : {}{}{}\r\n" "Выберите флаг запрета (0 - выход) : ", cyn, flags_line, nrm), d->character.get());
}

void oedit_disp_no_menu(DescriptorData *d) {
	disp_planes_values(d, no_bits, 2);
	const std::string flags_line = OLC_OBJ(d)->get_no_flags().sprintbits(no_bits, ",", 5);
	SendMsgToChar(fmt::format("\r\nПредмет неудобен для : {}{}{}\r\n" "Выберите флаг неудобств (0 - выход) : ", cyn, flags_line, nrm), d->character.get());
}

void show_equipment_affects_olc(DescriptorData *d, const BitsetFlags<EEquipmentAffect> &flags) {
	disp_planes_values(d, equipment_affects, 2);
	const std::string flags_line = flags.sprintbits(equipment_affects, ",", 5);
	SendMsgToChar(fmt::format("\r\nНакладываемые аффекты : {}{}{}\r\n"
									 "Выберите аффект (0 - выход) : ", cyn, flags_line, nrm), d->character.get());
}

void oedit_disp_affects_menu(DescriptorData *d) {
	show_equipment_affects_olc(d, OLC_OBJ(d)->get_affect_flags());
}

// * Object wear flags.
void oedit_disp_wear_menu(DescriptorData *d) {
	int counter, columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (counter = 0; counter < NUM_ITEM_WEARS; counter++) {
		SendMsgToChar(fmt::format("{}{:2d}{}) {:<20.20} {}",
									  grn, counter + 1, nrm, wear_bits[counter], !(++columns % 2) ? "\r\n" : ""),
					  d->character.get());
	}
	const std::string flags_line = sprintbit(OLC_OBJ(d)->get_wear_flags(), wear_bits);
	SendMsgToChar(fmt::format("\r\nМожет быть одет : {}{}{}\r\n" "Выберите позицию (0 - выход) : ", cyn, flags_line, nrm), d->character.get());
}

void oedit_disp_mater_menu(DescriptorData *d) {
	int counter, columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (counter = 0; counter < 32 && *material_name[counter] != '\n'; counter++) {
		SendMsgToChar(fmt::format("{}{:2d}{}) {:<20.20} {}",
									  grn, counter + 1, nrm, material_name[counter], !(++columns % 2) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar(fmt::format("\r\nСделан из : {}{}{}\r\n"
				 "Выберите материал (0 - выход) : ", cyn, material_name[OLC_OBJ(d)->get_material()], nrm), d->character.get());
}

void oedit_disp_ingradient_menu(DescriptorData *d) {
	int counter, columns = 0;
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	for (counter = 0; counter < 32 && *ingradient_bits[counter] != '\n'; counter++) {
		SendMsgToChar(fmt::format("{}{:2d}{}) {:<20.20} {}",
									  grn, counter + 1, nrm, ingradient_bits[counter], !(++columns % 2) ? "\r\n" : ""),
					  d->character.get());
	}
	const std::string flags_line = sprintbit(OLC_OBJ(d)->get_spec_param(), ingradient_bits);
	SendMsgToChar(fmt::format("\r\nТип ингредиента : {}{}{}\r\n" "Дополните тип (0 - выход) : ", cyn, flags_line, nrm), d->character.get());
}

void oedit_disp_magic_container_menu(DescriptorData *d) {
	int counter, columns = 0;
	for (counter = 0; counter < 32 && *magic_container_bits[counter] != '\n'; counter++) {
		SendMsgToChar(fmt::format("{}{:2d}{}) {:<20.20} {}",
									  grn, counter + 1, nrm, magic_container_bits[counter], !(++columns % 2) ? "\r\n" : ""),
					  d->character.get());
	}
	const std::string flags_line = sprintbit(OLC_OBJ(d)->get_spec_param(), magic_container_bits);
	SendMsgToChar(fmt::format("\r\nТип контейнера : {}{}{}\r\n" "Дополните тип (0 - выход) : ", cyn, flags_line, nrm), d->character.get());
}

std::string print_spell_value(ObjData *obj, const ObjVal::EValueKey key1,
							  [[maybe_unused]] const ObjVal::EValueKey key2) {
	if (obj->GetPotionValueKey(key1) < 0) {
		return "нет";
	}
	// issue.potion-hotfix: per-spell level (key2) is retired -- show only the spell. A potion's power
	// is its maker-derived potency, not an authored level.
	return MUD::Spell(static_cast<ESpell>(obj->GetPotionValueKey(key1))).GetCName();
}

// A potion payload (spells + maker skill/stat) can live on a potion OR on a
// drink container / fountain that holds a magic liquid -- all three share the
// kPotion* ObjVal keys (see obj_values::FindLayout).
static bool obj_has_potion_payload(EObjType t) {
	return t == EObjType::kPotion
		|| t == EObjType::kLiquidContainer
		|| t == EObjType::kFountain;
}

// issue.magic-items: object types whose payload lives in the extended ObjVal (extra_values) map,
// not val[0..3] -- their legacy "O) Values" line is meaningless and their "N)" summary is the
// maker skill/stat, not spec_param.
static bool obj_uses_extended_values(EObjType t) {
	return obj_has_potion_payload(t)
		|| t == EObjType::kScroll || t == EObjType::kWand || t == EObjType::kStaff;
}

void drinkcon_values_menu(DescriptorData *d) {
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif

	char buf_[1024];
	snprintf(buf_, sizeof(buf_),
			 "%s1%s) Заклинание1 : %s%s\r\n"
			 "%s2%s) Заклинание2 : %s%s\r\n"
			 "%s3%s) Заклинание3 : %s%s\r\n"
			 "%s",
			 grn, nrm, cyn,
			 print_spell_value(OLC_OBJ(d),
							   ObjVal::EValueKey::kSpell1Num,
							   ObjVal::EValueKey::kPotionSpell1Lvl).c_str(),
			 grn, nrm, cyn,
			 print_spell_value(OLC_OBJ(d),
							   ObjVal::EValueKey::kSpell2Num,
							   ObjVal::EValueKey::kPotionSpell2Lvl).c_str(),
			 grn, nrm, cyn,
			 print_spell_value(OLC_OBJ(d),
							   ObjVal::EValueKey::kSpell3Num,
							   ObjVal::EValueKey::kPotionSpell3Lvl).c_str(),
			 nrm);

	SendMsgToChar(buf_, d->character.get());
	if (obj_has_potion_payload(OLC_OBJ(d)->get_type())) {
		const int sk = OLC_OBJ(d)->GetPotionValueKey(ObjVal::EValueKey::kMakerSkill);
		const int st = OLC_OBJ(d)->GetPotionValueKey(ObjVal::EValueKey::kMakerStat);
		char pbuf[512], sk_s[32], st_s[32];
		if (sk < 0) snprintf(sk_s, sizeof(sk_s), "деф."); else snprintf(sk_s, sizeof(sk_s), "%d", sk);
		if (st < 0) snprintf(st_s, sizeof(st_s), "деф."); else snprintf(st_s, sizeof(st_s), "%d", st);
		snprintf(pbuf, sizeof(pbuf),
			"%s4%s) навык мастера     : %s%s%s\r\n"
			"%s5%s) ключевая хар-ка   : %s%s%s\r\n",
			grn, nrm, cyn, sk_s, nrm,
			grn, nrm, cyn, st_s, nrm);
		SendMsgToChar(pbuf, d->character.get());
	}
	// issue.magic-items-hotfix: the liquid core (capacity/amount/type) is edited here in the extended
	// menu, not via the legacy val editor.
	if (OLC_OBJ(d)->get_type() == EObjType::kLiquidContainer
		|| OLC_OBJ(d)->get_type() == EObjType::kFountain) {
		const int lt = GET_OBJ_VAL(OLC_OBJ(d), 2);
		const char *lname = (lt >= 0 && lt < NUM_LIQ_TYPES) ? drinks[lt] : "?";
		char lbuf[512];
		snprintf(lbuf, sizeof(lbuf),
			"%s6%s) Ёмкость       : %s%d%s\r\n"
			"%s7%s) Налито        : %s%d%s\r\n"
			"%s8%s) Жидкость      : %s%d (%s)%s\r\n",
			grn, nrm, cyn, GET_OBJ_VAL(OLC_OBJ(d), 0), nrm,
			grn, nrm, cyn, GET_OBJ_VAL(OLC_OBJ(d), 1), nrm,
			grn, nrm, cyn, lt, lname, nrm);
		SendMsgToChar(lbuf, d->character.get());
	}
	SendMsgToChar("Ваш выбор (0 - выход) :", d->character.get());
	return;
}

// issue.magic-items: extended-value editor for scrolls/wands/staves (kSpellItem* keys), the analog of
// drinkcon_values_menu. Scroll: 3 spells + maker skill/stat. Wand/staff: 1 spell + skill/stat + charges.
void spellitem_values_menu(DescriptorData *d) {
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	ObjData *obj = OLC_OBJ(d);
	const int sk = obj->GetPotionValueKey(ObjVal::EValueKey::kMakerSkill);
	const int st = obj->GetPotionValueKey(ObjVal::EValueKey::kMakerStat);
	char sk_s[32], st_s[32];
	if (sk < 0) snprintf(sk_s, sizeof(sk_s), "авт."); else snprintf(sk_s, sizeof(sk_s), "%d", sk);
	if (st < 0) snprintf(st_s, sizeof(st_s), "авт."); else snprintf(st_s, sizeof(st_s), "%d", st);
	char b[2048];
	if (obj->get_type() == EObjType::kScroll) {
		snprintf(b, sizeof(b),
			"%s1%s) Заклинание 1     : %s%s%s\r\n"
			"%s2%s) Заклинание 2     : %s%s%s\r\n"
			"%s3%s) Заклинание 3     : %s%s%s\r\n"
			"%s4%s) Навык мастера    : %s%s%s\r\n"
			"%s5%s) Ключевой стат    : %s%s%s\r\n"
			"Ваш выбор (0 - выход) :",
			grn,nrm,cyn, print_spell_value(obj, ObjVal::EValueKey::kSpell1Num, ObjVal::EValueKey::kSpell1Num).c_str(), nrm,
			grn,nrm,cyn, print_spell_value(obj, ObjVal::EValueKey::kSpell2Num, ObjVal::EValueKey::kSpell2Num).c_str(), nrm,
			grn,nrm,cyn, print_spell_value(obj, ObjVal::EValueKey::kSpell3Num, ObjVal::EValueKey::kSpell3Num).c_str(), nrm,
			grn,nrm,cyn, sk_s, nrm,
			grn,nrm,cyn, st_s, nrm);
	} else {
		const int mx = obj->GetPotionValueKey(ObjVal::EValueKey::kMaxCharges);
		const int cur = obj->GetPotionValueKey(ObjVal::EValueKey::kCurCharges);
		char mx_s[32], cur_s[32];
		snprintf(mx_s, sizeof(mx_s), "%d", mx < 0 ? 0 : mx);
		snprintf(cur_s, sizeof(cur_s), "%d", cur < 0 ? 0 : cur);
		snprintf(b, sizeof(b),
			"%s1%s) Заклинание       : %s%s%s\r\n"
			"%s2%s) Навык мастера    : %s%s%s\r\n"
			"%s3%s) Ключевой стат    : %s%s%s\r\n"
			"%s4%s) Максимум зарядов : %s%s%s\r\n"
			"%s5%s) Текущие заряды   : %s%s%s\r\n"
			"Ваш выбор (0 - выход) :",
			grn,nrm,cyn, print_spell_value(obj, ObjVal::EValueKey::kSpell1Num, ObjVal::EValueKey::kSpell1Num).c_str(), nrm,
			grn,nrm,cyn, sk_s, nrm,
			grn,nrm,cyn, st_s, nrm,
			grn,nrm,cyn, mx_s, nrm,
			grn,nrm,cyn, cur_s, nrm);
	}
	SendMsgToChar(b, d->character.get());
}

// issue.magic-items: set a scroll/wand/staff spell from OLC input and return to the spell-item menu.
bool parse_val_spellitem_num(DescriptorData *d, const ObjVal::EValueKey key, int val) {
	auto spell_id = static_cast<ESpell>(val);
	if (spell_id < ESpell::kFirst || spell_id >= ESpell::kLast) {
		if (val != 0) {
			SendMsgToChar("Неверный спелл.\r\n", d->character.get());
		}
		OLC_OBJ(d)->SetPotionValueKey(key, -1);
		OLC_MODE(d) = OEDIT_SPELLITEM_VALUES;
		spellitem_values_menu(d);
		return false;
	}
	OLC_OBJ(d)->SetPotionValueKey(key, val);
	SendMsgToChar(d->character.get(), "Установлено заклинание: %s\r\n", MUD::Spell(spell_id).GetCName());
	OLC_MODE(d) = OEDIT_SPELLITEM_VALUES;
	spellitem_values_menu(d);
	return true;
}

std::array<const char *, 9> wskill_bits =
	{{
		 "палицы и дубины(141)",
		 "секиры(142)",
		 "длинные лезвия(143)",
		 "короткие лезвия(144)",
		 "иное(145)",
		 "двуручники(146)",
		 "проникающее(147)",
		 "копья и рогатины(148)",
		 "луки(154)"
	 }};

void oedit_disp_skills_menu(DescriptorData *d) {
	if (OLC_OBJ(d)->get_type() == EObjType::kMagicIngredient) {
		oedit_disp_ingradient_menu(d);
		return;
	}
#if defined(CLEAR_SCREEN)
	SendMsgToChar("[H[J", d->character);
#endif
	int columns = 0;
	for (size_t counter = 0; counter < wskill_bits.size(); counter++) {
		SendMsgToChar(fmt::format("{}{:2d}{}) {:<20.20} {}",
									  grn, static_cast<int>(counter + 1), nrm, wskill_bits[counter], !(++columns % 2) ? "\r\n" : ""),
					  d->character.get());
	}
	SendMsgToChar(fmt::format("{}Тренируемое умение : {}{}{}\r\n"
			"Выберите умение (0 - выход) : ", (columns % 2 == 1 ? "\r\n" : ""), cyn, OLC_OBJ(d)->get_spec_param(), nrm), d->character.get());
}

std::string print_values2_menu(ObjData *obj) {
	const auto type = obj->get_type();
	if (!obj_uses_extended_values(type)) {
		return "Спец. параметры: " + std::to_string(obj->get_spec_param());
	}
	// issue.magic-items-hotfix: full decoded parameter list for a migrated item, all on the N) line.
	const auto k = [obj](ObjVal::EValueKey key) { return obj->GetPotionValueKey(key); };
	const auto spell = [](int num) -> std::string {
		const auto sp = static_cast<ESpell>(num);
		return MUD::Spell(sp).IsValid() ? MUD::Spell(sp).GetName() : std::to_string(num);
	};
	std::string s = "Спец. параметры:";
	if (type == EObjType::kLiquidContainer || type == EObjType::kFountain) {
		s += " ёмкость=" + std::to_string(GET_OBJ_VAL(obj, 0));
		s += " налито=" + std::to_string(GET_OBJ_VAL(obj, 1));
		const int lt = GET_OBJ_VAL(obj, 2);
		s += " жидкость=";
		s += (lt >= 0 && lt < NUM_LIQ_TYPES) ? std::string(drinks[lt]) : std::to_string(lt);
		if (k(ObjVal::EValueKey::kLiquidPoison) > 0) { s += " (ядовитая)"; }
	}
	const std::pair<ObjVal::EValueKey, const char *> spells[] = {
		{ObjVal::EValueKey::kSpell1Num, "закл1"},
		{ObjVal::EValueKey::kSpell2Num, "закл2"},
		{ObjVal::EValueKey::kSpell3Num, "закл3"},
	};
	for (const auto &[key, label] : spells) {
		const int v = k(key);
		if (v > 0) { s += " "; s += label; s += "="; s += spell(v); }
	}
	const bool spellcaster = type == EObjType::kScroll || type == EObjType::kWand
		|| type == EObjType::kStaff || type == EObjType::kPotion;
	const int sk = k(ObjVal::EValueKey::kMakerSkill);
	const int st = k(ObjVal::EValueKey::kMakerStat);
	if (spellcaster || sk >= 0 || st >= 0) {
		s += " навык=" + (sk < 0 ? std::string("деф.") : std::to_string(sk));
		s += " стат=" + (st < 0 ? std::string("деф.") : std::to_string(st));
	}
	if (type == EObjType::kWand || type == EObjType::kStaff) {
		s += " заряды=" + std::to_string(k(ObjVal::EValueKey::kCurCharges))
			+ "/" + std::to_string(k(ObjVal::EValueKey::kMaxCharges));
	}
	return s;
}

// * Display main menu.
// The "O) Values" summary: the raw val[0..3] for legacy types, or nothing for extended-value types.
static std::string print_obj_values_line(ObjData *obj) {
	// issue.magic-items-hotfix: migrated types show their payload on the N) line, so drop their legacy
	// O) val[0..3] line entirely; legacy types still get a full "O) Values" line.
	if (obj_uses_extended_values(obj->get_type())) {
		return "";
	}
	char b[128];
	snprintf(b, sizeof(b), "%sO%s) Values      : %s%d %d %d %d\r\n",
			grn, nrm, cyn, GET_OBJ_VAL(obj, 0), GET_OBJ_VAL(obj, 1), GET_OBJ_VAL(obj, 2), GET_OBJ_VAL(obj, 3));
	return b;
}

void oedit_disp_menu(DescriptorData *d) {
	ObjData *obj;

	obj = OLC_OBJ(d);

	SendMsgToChar(fmt::format(
#if defined(CLEAR_SCREEN)
		"[H[J"
#endif
			 "-- Предмет : [{}{}{}]\r\n"
			 "{}1{}) Синонимы : {}&S{}&s\r\n"
			 "{}2&n) Именительный (это ЧТО)             : {}&e\r\n"
			 "{}3&n) Родительный  (нету ЧЕГО)           : {}&e\r\n"
			 "{}4&n) Дательный    (прикрепить к ЧЕМУ)   : {}&e\r\n"
			 "{}5&n) Винительный  (держать ЧТО)         : {}&e\r\n"
			 "{}6&n) Творительный (вооружиться ЧЕМ)     : {}&e\r\n"
			 "{}7&n) Предложный   (писать на ЧЕМ)       : {}&e\r\n"
			 "{}8&n) Краткое описание  :-\r\n&Y&q{}&e&Q\r\n"
			 "{}9&n) Опис.при действии :-\r\n{}{}\r\n"
			 "{}A{}) Тип предмета      :-\r\n{}{}\r\n"
			 "{}B{}) Экстрафлаги       :-\r\n{}{}\r\n",
			 cyn, OLC_NUM(d), nrm,
			 grn, nrm, yel, not_empty(obj->get_aliases()),
			 grn, not_empty(obj->get_PName(grammar::ECase::kNom)),
			 grn, not_empty(obj->get_PName(grammar::ECase::kGen)),
			 grn, not_empty(obj->get_PName(grammar::ECase::kDat)),
			 grn, not_empty(obj->get_PName(grammar::ECase::kAcc)),
			 grn, not_empty(obj->get_PName(grammar::ECase::kIns)),
			 grn, not_empty(obj->get_PName(grammar::ECase::kPre)),
			 grn, not_empty(obj->get_description()),
			 grn, yel, not_empty(obj->get_action_description(), "<not set>\r\n"),
			 grn, nrm, cyn, GetTypeName(obj->get_type(), item_types),
			 grn, nrm, cyn, obj->get_extra_flags().sprintbits(extra_bits, ",", 4)), d->character.get());

	SendMsgToChar(fmt::format("{}C{}) Одевается  : {}{}\r\n"
							  "{}D{}) Неудобен    : {}{}\r\n",
							  grn, nrm, cyn, sprintbit(obj->get_wear_flags(), wear_bits),
							  grn, nrm, cyn, obj->get_no_flags().sprintbits(no_bits, ",")), d->character.get());

	const std::string anti = obj->get_anti_flags().sprintbits(anti_bits, ",", 4);
	const std::string affects = obj->get_affect_flags().sprintbits(equipment_affects, ",", 4);
	const size_t gender = static_cast<size_t>(to_underlying(GET_OBJ_SEX(obj)));
	SendMsgToChar(fmt::format("{}E{}) Запрещен    : {}{}\r\n"
			 "{}F{}) Вес         : {}{:8}   {}G{}) Цена        : {}{}\r\n"
			 "{}H{}) Рента(снято): {}{:8}   {}I{}) Рента(одето): {}{}\r\n"
			 "{}J{}) Макс.проч.  : {}{:8}   {}K{}) Тек.проч    : {}{}\r\n"
			 "{}L{}) Материал    : {}{}\r\n"
			 "{}M{}) Таймер      : {}{:8}\r\n"
			 "{}N{}) {}\r\n"
			 "{}"
			 "{}P{}) Аффекты     : {}{}\r\n"
			 "{}R{}) Меню наводимых аффектов\r\n"
			 "{}T{}) Меню экстраописаний\r\n"
			 "{}S{}) Скрипт      : {}{}\r\n"
			 "{}U{}) Пол         : {}{}\r\n"
			 "{}V{}) Макс.в мире : {}{}\r\n"
			 "{}W{}) Меню умений\r\n"
			 "{}X{}) Требует перевоплощений: {}{}\r\n"
			 "{}Z{}) Клонирование\r\n"
			 "{}Q{}) Quit\r\n"
			 "Ваш выбор : ", grn, nrm, cyn, anti, grn, nrm, cyn, obj->get_weight(), grn, nrm, cyn, obj->get_cost(), grn, nrm, cyn, obj->get_rent_off(), grn, nrm, cyn, obj->get_rent_on(), grn, nrm, cyn, obj->get_maximum_durability(), grn, nrm, cyn, obj->get_current_durability(), grn, nrm, cyn, material_name[obj->get_material()], grn, nrm, cyn, obj->get_timer(), grn, nrm, print_values2_menu(obj), print_obj_values_line(obj), grn, nrm, grn, affects, grn, nrm, grn, nrm, grn, nrm, cyn, !obj->get_proto_script().empty() ? "Присутствуют" : "Отсутствуют", grn, nrm, cyn, genders[gender], grn, nrm, cyn, obj->get_max_in_world(), grn, nrm, grn, nrm, cyn, obj->get_minimum_remorts(), grn, nrm, grn, nrm), d->character.get());

	OLC_MODE(d) = OEDIT_MAIN_MENU;
}

// ***************************************************************************
// * main loop (of sorts).. basically interpreter throws all input to here   *
// ***************************************************************************
int planebit(const char *str, int *plane, int *bit) {
	if (!str || !*str)
		return (-1);
	if (*str == '0')
		return (0);
	if (*str >= 'a' && *str <= 'z')
		*bit = (*(str) - 'a');
	else if (*str >= 'A' && *str <= 'D')
		*bit = (*(str) - 'A' + 26);
	else
		return (-1);

	if (*(str + 1) >= '0' && *(str + 1) <= '3')
		*plane = (*(str + 1) - '0');
	else
		return (-1);
	return (1);
}

void check_potion_proto(ObjData *obj) {
	if (obj->GetPotionValueKey(ObjVal::EValueKey::kSpell1Num) > 0
		|| obj->GetPotionValueKey(ObjVal::EValueKey::kSpell2Num) > 0
		|| obj->GetPotionValueKey(ObjVal::EValueKey::kSpell3Num) > 0) {
		obj->SetPotionValueKey(ObjVal::EValueKey::kPotionProtoVnum, 0);
	} else {
		obj->SetPotionValueKey(ObjVal::EValueKey::kPotionProtoVnum, -1);
	}
}

bool parse_val_spell_num(DescriptorData *d, const ObjVal::EValueKey key, int val) {
	auto spell_id = static_cast<ESpell>(val);
	if (spell_id < ESpell::kFirst || spell_id >= ESpell::kLast) {
		if (val != 0) {
			SendMsgToChar("Неверный выбор.\r\n", d->character.get());
		}
		OLC_OBJ(d)->SetPotionValueKey(key, -1);
		check_potion_proto(OLC_OBJ(d));
		OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
		drinkcon_values_menu(d);
		return false;
	}
	OLC_OBJ(d)->SetPotionValueKey(key, val);
	// issue.potion-hotfix: per-spell level is retired (a potion's power is its maker-derived potency),
	// so setting the spell finishes the step -- return to the potion menu instead of asking for a level.
	check_potion_proto(OLC_OBJ(d));
	SendMsgToChar(d->character.get(), "Установлено заклинание: %s\r\n", MUD::Spell(spell_id).GetCName());
	OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
	drinkcon_values_menu(d);
	return true;
}

void parse_val_spell_lvl(DescriptorData *d, const ObjVal::EValueKey key, int val) {
	if (val <= 0 || val > 50) {
		if (val != 0) {
			SendMsgToChar("Некорректный уровень заклинания.\r\n", d->character.get());
		}

		switch (key) {
			case ObjVal::EValueKey::kPotionSpell1Lvl: OLC_OBJ(d)->SetPotionValueKey(ObjVal::EValueKey::kSpell1Num, -1);
				break;

			case ObjVal::EValueKey::kPotionSpell2Lvl: OLC_OBJ(d)->SetPotionValueKey(ObjVal::EValueKey::kSpell2Num, -1);
				break;

			case ObjVal::EValueKey::kPotionSpell3Lvl: OLC_OBJ(d)->SetPotionValueKey(ObjVal::EValueKey::kSpell3Num, -1);
				break;

			default: break;
		}

		check_potion_proto(OLC_OBJ(d));
		OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
		drinkcon_values_menu(d);

		return;
	}
	OLC_OBJ(d)->SetPotionValueKey(key, val);
	check_potion_proto(OLC_OBJ(d));
	OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
	drinkcon_values_menu(d);
}

void oedit_disp_clone_menu(DescriptorData *d) {
	SendMsgToChar(fmt::format(
#if defined(CLEAR_SCREEN)
		"[H[J"
#endif
			"{}1{}) Заменить триггеры\r\n"
			"{}2{}) Не заменять триггеры\r\n"
			"{}3{}) Quit\r\n"
			"Ваш выбор : ",
			grn, nrm,
			grn, nrm,
			grn, nrm), d->character.get());
}

void oedit_parse(DescriptorData *d, char *arg) {
	int number{};
	int max_val, min_val, plane, bit;
	bool need_break = false;
	ESkill skill_id{};

	switch (OLC_MODE(d)) {
		case OEDIT_CONFIRM_SAVESTRING:
			switch (native_text::first_char_code(arg)) {
				case 'y':
				case 'Y':
				case rus::kDe:
				case rus::kDeUpper: SendMsgToChar("Объект сохранен.\r\n", d->character.get());
					OLC_OBJ(d)->remove_incorrect_values_keys(OLC_OBJ(d)->get_type());
					oedit_save_internally(d);
										olc_log("%s edit obj %d", GET_NAME(d->character), OLC_NUM(d));
					mudlog(fmt::format("OLC: {} edits obj {}", GET_NAME(d->character), OLC_NUM(d)),
						   NRM, std::max(kLvlBuilder, GET_INVIS_LEV(d->character)), SYSLOG, true);
					cleanup_olc(d, CLEANUP_STRUCTS);
					break;

				case 'n':
				case 'N':
				case rus::kEn:
				case rus::kEnUpper: cleanup_olc(d, CLEANUP_ALL);
					break;

				default: SendMsgToChar("Неверный выбор!\r\n", d->character.get());
					SendMsgToChar("Вы желаете сохранить этот предмет?\r\n", d->character.get());
					break;
			}
			return;

		case OEDIT_MAIN_MENU:
			// * Throw us out to whichever edit mode based on user input.
			switch (*arg) {
				case 'q':
				case 'Q':
					if (OLC_VAL(d))    // Something has been modified.
					{
						SendMsgToChar("Вы желаете сохранить этот предмет? : ", d->character.get());
						OLC_MODE(d) = OEDIT_CONFIRM_SAVESTRING;
					} else {
						cleanup_olc(d, CLEANUP_ALL);
					}
					return;

				case '1': SendMsgToChar("Введите синонимы : ", d->character.get());
					OLC_MODE(d) = OEDIT_EDIT_NAMELIST;
					break;

				case '2':
					SendMsgToChar(d->character.get(),
								  "&S%s&s\r\nИменительный падеж [это ЧТО] : ",
								  OLC_OBJ(d)->get_PName(grammar::ECase::kNom).c_str());
					OLC_MODE(d) = OEDIT_PAD0;
					break;

				case '3':
					SendMsgToChar(d->character.get(),
								  "&S%s&s\r\nРодительный падеж [нет ЧЕГО] : ",
								  OLC_OBJ(d)->get_PName(grammar::ECase::kGen).c_str());
					OLC_MODE(d) = OEDIT_PAD1;
					break;

				case '4':
					SendMsgToChar(d->character.get(),
								  "&S%s&s\r\nДательный падеж [прикрепить к ЧЕМУ] : ",
								  OLC_OBJ(d)->get_PName(grammar::ECase::kDat).c_str());
					OLC_MODE(d) = OEDIT_PAD2;
					break;

				case '5':
					SendMsgToChar(d->character.get(),
								  "&S%s&s\r\nВинительный падеж [держать ЧТО] : ",
								  OLC_OBJ(d)->get_PName(grammar::ECase::kAcc).c_str());
					OLC_MODE(d) = OEDIT_PAD3;
					break;

				case '6':
					SendMsgToChar(d->character.get(),
								  "&S%s&s\r\nТворительный падеж [вооружиться ЧЕМ] : ",
								  OLC_OBJ(d)->get_PName(grammar::ECase::kIns).c_str());
					OLC_MODE(d) = OEDIT_PAD4;
					break;
				case '7':
					SendMsgToChar(d->character.get(),
								  "&S%s&s\r\nПредложный падеж [писать на ЧЕМ] : ",
								  OLC_OBJ(d)->get_PName(grammar::ECase::kPre).c_str());
					OLC_MODE(d) = OEDIT_PAD5;
					break;

				case '8':
					SendMsgToChar(d->character.get(),
								  "&S%s&s\r\nВведите длинное описание :-\r\n| ",
								  OLC_OBJ(d)->get_description().c_str());
					OLC_MODE(d) = OEDIT_LONGDESC;
					break;

				case '9': OLC_MODE(d) = OEDIT_ACTDESC;
					iosystem::write_to_output("Введите описание при применении: (/s сохранить /h помощь)\r\n\r\n", d);
					d->backstr = nullptr;
					if (!OLC_OBJ(d)->get_action_description().empty()) {
					iosystem::write_to_output(OLC_OBJ(d)->get_action_description().c_str(), d);
						d->backstr = str_dup(OLC_OBJ(d)->get_action_description().c_str());
					}
					d->writer.reset(new CActionDescriptionWriter(*OLC_OBJ(d)));
					d->max_str = 4096;
					d->mail_to = 0;
					OLC_VAL(d) = 1;
					break;

				case 'a':
				case 'A': oedit_disp_type_menu(d);
					OLC_MODE(d) = OEDIT_TYPE;
					break;

				case 'b':
				case 'B': oedit_disp_extra_menu(d);
					OLC_MODE(d) = OEDIT_EXTRAS;
					break;

				case 'c':
				case 'C': oedit_disp_wear_menu(d);
					OLC_MODE(d) = OEDIT_WEAR;
					break;

				case 'd':
				case 'D': oedit_disp_no_menu(d);
					OLC_MODE(d) = OEDIT_NO;
					break;

				case 'e':
				case 'E': oedit_disp_anti_menu(d);
					OLC_MODE(d) = OEDIT_ANTI;
					break;

				case 'f':
				case 'F': SendMsgToChar("Вес предмета : ", d->character.get());
					OLC_MODE(d) = OEDIT_WEIGHT;
					break;

				case 'g':
				case 'G': SendMsgToChar("Цена предмета : ", d->character.get());
					OLC_MODE(d) = OEDIT_COST;
					break;

				case 'h':
				case 'H': SendMsgToChar("Рента предмета (в инвентаре) : ", d->character.get());
					OLC_MODE(d) = OEDIT_COSTPERDAY;
					break;

				case 'i':
				case 'I': SendMsgToChar("Рента предмета (в экипировке) : ", d->character.get());
					OLC_MODE(d) = OEDIT_COSTPERDAYEQ;
					break;

				case 'j':
				case 'J': SendMsgToChar("Максимальная прочность : ", d->character.get());
					OLC_MODE(d) = OEDIT_MAXVALUE;
					break;

				case 'k':
				case 'K': SendMsgToChar("Текущая прочность : ", d->character.get());
					OLC_MODE(d) = OEDIT_CURVALUE;
					break;

				case 'l':
				case 'L': oedit_disp_mater_menu(d);
					OLC_MODE(d) = OEDIT_MATER;
					break;

				case 'm':
				case 'M': SendMsgToChar("Таймер (в минутах РЛ) : ", d->character.get());
					OLC_MODE(d) = OEDIT_TIMER;
					break;

				case 'n':
				case 'N':
					if (OLC_OBJ(d)->get_type() == EObjType::kWeapon
						|| OLC_OBJ(d)->get_type() == EObjType::kMagicIngredient) {
						oedit_disp_skills_menu(d);
						OLC_MODE(d) = OEDIT_SKILL;
					} else if (OLC_OBJ(d)->get_type() == EObjType::kLiquidContainer
						|| OLC_OBJ(d)->get_type() == EObjType::kFountain
						|| OLC_OBJ(d)->get_type() == EObjType::kPotion) {
						drinkcon_values_menu(d);
						OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
					} else if (OLC_OBJ(d)->get_type() == EObjType::kScroll
						|| OLC_OBJ(d)->get_type() == EObjType::kWand
						|| OLC_OBJ(d)->get_type() == EObjType::kStaff) {
						spellitem_values_menu(d);
						OLC_MODE(d) = OEDIT_SPELLITEM_VALUES;
					} else {
						oedit_disp_menu(d);
					}
					break;

				case 'o':
				case 'O':
					// issue.potion-olc-values: potions keep their data in the extended ObjVal
					// map, not val[0..3]; route 'O' to the same extended editor as 'N'. Other
					// (not yet migrated) item types keep the legacy val editor untouched.
					if (OLC_OBJ(d)->get_type() == EObjType::kPotion
						|| OLC_OBJ(d)->get_type() == EObjType::kLiquidContainer
						|| OLC_OBJ(d)->get_type() == EObjType::kFountain) {
						drinkcon_values_menu(d);
						OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
						break;
					}
					// issue.magic-items: scroll/wand/staff keep their data in the kSpellItem* ObjVal keys.
					if (OLC_OBJ(d)->get_type() == EObjType::kScroll
						|| OLC_OBJ(d)->get_type() == EObjType::kWand
						|| OLC_OBJ(d)->get_type() == EObjType::kStaff) {
						spellitem_values_menu(d);
						OLC_MODE(d) = OEDIT_SPELLITEM_VALUES;
						break;
					}
					// * Clear any old values
					OLC_OBJ(d)->set_val(0, 0);
					OLC_OBJ(d)->set_val(1, 0);
					OLC_OBJ(d)->set_val(2, 0);
					OLC_OBJ(d)->set_val(3, 0);
					oedit_disp_val1_menu(d);
					break;

				case 'p':
				case 'P': oedit_disp_affects_menu(d);
					OLC_MODE(d) = OEDIT_AFFECTS;
					break;

				case 'r':
				case 'R': oedit_disp_prompt_apply_menu(d);
					break;

				case 't':
				case 'T':
					// * If extra descriptions don't exist.
					if (OLC_OBJ(d)->get_ex_description().empty()) {
						OLC_OBJ(d)->ex_descriptions().emplace_back();
					}
					OLC_DESC(d) = 0;
					oedit_disp_extradesc_menu(d);
					break;

				case 's':
				case 'S': dg_olc_script_copy(d);
					OLC_SCRIPT_EDIT_MODE(d) = SCRIPT_MAIN_MENU;
					dg_script_menu(d);
					return;

				case 'u':
				case 'U': SendMsgToChar("Пол (0-3) : ", d->character.get());
					OLC_MODE(d) = OEDIT_SEXVALUE;
					break;

				case 'v':
				case 'V': SendMsgToChar("Максимальное число в мире : ", d->character.get());
					OLC_MODE(d) = OEDIT_MIWVALUE;
					break;

				case 'w':
				case 'W': oedit_disp_skills_mod_menu(d);
					OLC_MODE(d) = OEDIT_SKILLS;
					break;

				case 'x':
				case 'X':
					SendMsgToChar(
						"Требует перевоплощений (-1 выключено, 0 автопростановка, в - до какого морта, в + после какого): ",
						d->character.get());
					OLC_MODE(d) = OEDIT_MORT_REQ;
					break;

				case 'z':
				case 'Z': OLC_MODE(d) = OEDIT_CLONE;
					oedit_disp_clone_menu(d);
					break;

				default: oedit_disp_menu(d);
					break;
			}
			olc_log("%s command %s", GET_NAME(d->character),
					std::string(arg, native_text::char_bytes(arg)).c_str());
			return;
			// * end of OEDIT_MAIN_MENU

		case OLC_SCRIPT_EDIT:
			if (dg_script_edit_parse(d, arg)) {
				return;
			}
			break;

		case OEDIT_EDIT_NAMELIST: OLC_OBJ(d)->set_aliases((arg && *arg) ? arg : "undefined");
			break;

		case OEDIT_PAD0: OLC_OBJ(d)->set_short_description((arg && *arg) ? arg : "что-то");
			OLC_OBJ(d)->set_PName(grammar::ECase::kNom, (arg && *arg) ? arg : "что-то");
			break;

		case OEDIT_PAD1: OLC_OBJ(d)->set_PName(grammar::ECase::kGen, (arg && *arg) ? arg : "-чего-то");
			break;

		case OEDIT_PAD2: OLC_OBJ(d)->set_PName(grammar::ECase::kDat, (arg && *arg) ? arg : "-чему-то");
			break;

		case OEDIT_PAD3: OLC_OBJ(d)->set_PName(grammar::ECase::kAcc, (arg && *arg) ? arg : "-что-то");
			break;

		case OEDIT_PAD4: OLC_OBJ(d)->set_PName(grammar::ECase::kIns, (arg && *arg) ? arg : "-чем-то");
			break;

		case OEDIT_PAD5: OLC_OBJ(d)->set_PName(grammar::ECase::kPre, (arg && *arg) ? arg : "-чем-то");
			break;

		case OEDIT_LONGDESC: OLC_OBJ(d)->set_description((arg && *arg) ? arg : "неопределено");
			break;

		case OEDIT_TYPE: number = atoi(arg);
			if ((number < 1) || (number >= NUM_ITEM_TYPES)) {
				SendMsgToChar("Invalid choice, try again : ", d->character.get());
				return;
			} else {
				OLC_OBJ(d)->set_type(static_cast<EObjType>(number));
								mudlog(fmt::format("{}  меняет тип предмета для {}!!!", GET_NAME(d->character), OLC_NUM(d)),
					   BRF, kLvlGod, SYSLOG, true);
				if (number != EObjType::kWeapon && number != EObjType::kMagicIngredient) {
					OLC_OBJ(d)->set_spec_param(0);
				}
			}
			break;

		case OEDIT_EXTRAS: number = planebit(arg, &plane, &bit);
			if (number < 0) {
				oedit_disp_extra_menu(d);
				return;
			} else if (number == 0) {
				break;
			} else {
				OLC_OBJ(d)->toggle_extra_flag(plane, 1 << bit);
				oedit_disp_extra_menu(d);
				return;
			}

		case OEDIT_WEAR: number = atoi(arg);
			if ((number < 0) || (number > NUM_ITEM_WEARS)) {
				SendMsgToChar("Неверный выбор!\r\n", d->character.get());
				oedit_disp_wear_menu(d);
				return;
			} else if (number == 0)    // Quit.
			{
				break;
			} else {
				OLC_OBJ(d)->toggle_wear_flag(1 << (number - 1));
				oedit_disp_wear_menu(d);
				return;
			}

		case OEDIT_NO: number = planebit(arg, &plane, &bit);
			if (number < 0) {
				oedit_disp_no_menu(d);
				return;
			} else if (number == 0) {
				break;
			} else {
				OLC_OBJ(d)->toggle_no_flag(plane, 1 << bit);
				oedit_disp_no_menu(d);
				return;
			}

		case OEDIT_ANTI: number = planebit(arg, &plane, &bit);
			if (number < 0) {
				oedit_disp_anti_menu(d);
				return;
			} else if (number == 0) {
				break;
			} else {
				OLC_OBJ(d)->toggle_anti_flag(plane, 1 << bit);
				oedit_disp_anti_menu(d);
				return;
			}

		case OEDIT_WEIGHT: OLC_OBJ(d)->set_weight(atoi(arg));
			break;

		case OEDIT_COST: OLC_OBJ(d)->set_cost(atoi(arg));
			break;

		case OEDIT_COSTPERDAY: OLC_OBJ(d)->set_rent_off(atoi(arg));
			break;

		case OEDIT_MAXVALUE: OLC_OBJ(d)->set_maximum_durability(atoi(arg));
			break;

		case OEDIT_CURVALUE: OLC_OBJ(d)->set_current_durability(MIN(OLC_OBJ(d)->get_maximum_durability(), atoi(arg)));
			break;

		case OEDIT_SEXVALUE:
			if ((number = atoi(arg)) >= 0
				&& number < static_cast<int>(EGender::kLast)) {
				OLC_OBJ(d)->set_sex(static_cast<EGender>(number));
			} else {
				SendMsgToChar("Пол (0-3) : ", d->character.get());
				return;
			}
			break;

		case OEDIT_MIWVALUE:
			if ((number = atoi(arg)) >= -1 && number <= 10000 && number != 0) {
				OLC_OBJ(d)->set_max_in_world(number);
			} else {
				SendMsgToChar("Максимальное число предметов в мире (1-100000 или -1) : ", d->character.get());
				return;
			}
			break;

		case OEDIT_MATER: number = atoi(arg);
			if (number < 0 || number > NUM_MATERIALS) {
				oedit_disp_mater_menu(d);
				return;
			} else if (number > 0) {
				OLC_OBJ(d)->set_material(static_cast<EObjMaterial>(number - 1));
			}
			break;

		case OEDIT_COSTPERDAYEQ: OLC_OBJ(d)->set_rent_on(atoi(arg));
			break;

		case OEDIT_TIMER: OLC_OBJ(d)->set_timer(atoi(arg));
			break;

		case OEDIT_SKILL: number = atoi(arg);
			if (number < 0) {
				oedit_disp_skills_menu(d);
				return;
			}
			if (number == 0) {
				break;
			}
			if (OLC_OBJ(d)->get_type() == EObjType::kMagicIngredient) {
				OLC_OBJ(d)->toggle_skill(1 << (number - 1));
				oedit_disp_skills_menu(d);
				return;
			}
			if (OLC_OBJ(d)->get_type() == EObjType::kWeapon)
				switch (number) {
					case 1: number = 141;
						break;
					case 2: number = 142;
						break;
					case 3: number = 143;
						break;
					case 4: number = 144;
						break;
					case 5: number = 145;
						break;
					case 6: number = 146;
						break;
					case 7: number = 147;
						break;
					case 8: number = 148;
						break;
					case 9: number = 154;
						break;
					default: oedit_disp_skills_menu(d);
						return;
				}
			OLC_OBJ(d)->set_spec_param(number);
			oedit_disp_skills_menu(d);
			return;
			break;

		case OEDIT_VALUE_1:
			// * Lucky, I don't need to check any of these for out of range values.
			// * Hmm, I'm not so sure - Rv
			number = atoi(arg);

			if (OLC_OBJ(d)->get_type() == EObjType::kBook
				&& (number < 0
					|| number > 4)) {
				SendMsgToChar("Неправильный тип книги, повторите.\r\n", d->character.get());
				oedit_disp_val1_menu(d);
				return;
			}
			// * proceed to menu 2
			OLC_OBJ(d)->set_val(0, number);
			OLC_VAL(d) = 1;
			oedit_disp_val2_menu(d);
			return;

		case OEDIT_VALUE_2:
			// * Here, I do need to check for out of range values.
			number = atoi(arg);
			switch (OLC_OBJ(d)->get_type()) {
				case EObjType::kScroll:
				case EObjType::kPotion: {
					if (number == 0) {
						need_break = true;
						break;
					}
					auto spell_id = static_cast<ESpell>(number);
					if (spell_id < ESpell::kFirst || spell_id > ESpell::kLast) {
						oedit_disp_val2_menu(d);
					} else {
						OLC_OBJ(d)->set_val(1, number);
						oedit_disp_val3_menu(d);
					}
					return;
				}
				case EObjType::kContainer:
					// Needs some special handling since we are dealing with flag values
					// here.
					if (number < 0
						|| number > 4) {
						oedit_disp_container_flags_menu(d);
					} else if (number != 0) {
						OLC_OBJ(d)->toggle_val_bit(1, 1 << (number - 1));
						OLC_VAL(d) = 1;
						oedit_disp_val2_menu(d);
					} else {
						oedit_disp_val3_menu(d);
					}
					return;

				case EObjType::kBook:
					switch (GET_OBJ_VAL(OLC_OBJ(d), 0)) {
						case EBook::kSpell: {
							if (number == 0) {
								OLC_VAL(d) = 0;
								oedit_disp_menu(d);
								return;
							}
							auto spell_id = static_cast<ESpell>(number);
							if (MUD::Spell(spell_id).IsInvalid()) {
								SendMsgToChar("Неизвестное заклинание, повторите.\r\n", d->character.get());
								oedit_disp_val2_menu(d);
								return;
							}
							break;
						}

						case EBook::kSkill:
						case EBook::kSkillUpgrade:
							if (number == 0) {
								OLC_VAL(d) = 0;
								oedit_disp_menu(d);
								return;
							}
							skill_id = static_cast<ESkill>(number);
							if (skill_id > ESkill::kLast
								|| !MUD::Skill(skill_id).GetName()
								|| *MUD::Skill(skill_id).GetName() == '!') {
								SendMsgToChar("Неизвестное умение, повторите.\r\n", d->character.get());
								oedit_disp_val2_menu(d);
								return;
							}
							break;

						case EBook::kReceipt:
							if (number > top_imrecipes || number < 0 || !imrecipes[number].name) {
								SendMsgToChar("Неизвестный рецепт, повторите.\r\n", d->character.get());
								oedit_disp_val2_menu(d);
								return;
							}
							break;

						case EBook::kFeat:
							if (number == 0) {
								OLC_VAL(d) = 0;
								oedit_disp_menu(d);
								return;
							}
							auto feat_id = static_cast<EFeat>(number);
							if (MUD::Feat(feat_id).IsInvalid()) {
								SendMsgToChar("Неизвестная способность, повторите.\r\n", d->character.get());
								oedit_disp_val2_menu(d);
								return;
							}
							break;
					}
					break;
				case EObjType::kMoney: {
					const auto &currency = MUD::Currency(number);
					if (!currencies::CanBeMoneyObject(currency)) {
						SendMsgToChar("Такой валюты в предмете быть не может, повторите.\r\n", d->character.get());
						oedit_disp_val2_menu(d);
						return;
					}
					// Запрет obj="0" -- про игроков: такую валюту нельзя бросить на землю, чтобы её
					// не передавали другим (праздничные награды и т.п.). Билдеру предмет из неё
					// сделать можно, но пусть знает, что делает.
					if (!currency.IsObjectable()) {
						SendMsgToChar("Эту валюту запрещено бросать на землю. Будьте внимательны, "
									  "надеемся, вы знаете, что делаете.\r\n", d->character.get());
					}
					break;
				}
				default: break;
			}
			if (need_break)
				break;
			OLC_OBJ(d)->set_val(1, number);
			OLC_VAL(d) = 1;
			oedit_disp_val3_menu(d);
			return;

		case OEDIT_VALUE_3: number = atoi(arg);
						// * Quick'n'easy error checking.
			switch (OLC_OBJ(d)->get_type()) {
				case EObjType::kScroll:
				case EObjType::kPotion: 
					if (number == 0) {
						need_break = true;
						break;
					}
					min_val = -1;
					max_val = to_underlying(ESpell::kLast);
					break;

				case EObjType::kWeapon: min_val = 1;
					max_val = 50;
					break;

				case EObjType::kWand:
				case EObjType::kStaff: min_val = 0;
					max_val = 200;
					break;

				case EObjType::kLiquidContainer:
				case EObjType::kFountain: min_val = 0;
					max_val = NUM_LIQ_TYPES - 1;
					break;

				case EObjType::kCraftMaterial: min_val = 0;
					max_val = 1000;
					break;

				default: min_val = -999999;
					max_val = 999999;
			}
			if (need_break)
				break;
			OLC_OBJ(d)->set_val(2, MAX(min_val, MIN(number, max_val)));
			OLC_VAL(d) = 1;
			oedit_disp_val4_menu(d);
			return;

		case OEDIT_VALUE_4:
			number = atoi(arg);
			min_val = -999999;
			max_val = 999999;
			switch (OLC_OBJ(d)->get_type()) {
				case EObjType::kScroll:
					if (number == 0) {
						break;
					}
					min_val = 1;
					max_val = to_underlying(ESpell::kLast);
					break;
				case EObjType::kPotion:
					// issue.potion-potency: val3 -- это зашитая сила каста зелья, а не третье
					// заклинание. Принимаем число, либо "roll" -- бросок силы по формуле первого
					// заклинания зелья (значение 2). 0 -- сила не задана (старый level-каст).
					if (!str_cmp(arg, "roll") || !str_cmp(arg, "ролл")) {
						const auto potion_spell = static_cast<ESpell>(GET_OBJ_VAL(OLC_OBJ(d), 1));
						if (potion_spell < ESpell::kFirst
							|| potion_spell > ESpell::kLast
							|| MUD::Spell(potion_spell).IsInvalid()) {
							SendMsgToChar("Сначала задайте первое заклинание зелья (значение 2), "
										 "затем бросайте силу.\r\n", d->character.get());
							oedit_disp_val4_menu(d);
							return;
						}
						number = 0;  // issue.potency-noise: dice retired (potency is deterministic skill+stat)
						SendMsgToChar(d->character.get(), "Брошена сила: %d.\r\n", number);
					}
					min_val = 0;
					max_val = 1000;
					break;
				case EObjType::kWand:
				case EObjType::kStaff: 
					min_val = 1;
					max_val = to_underlying(ESpell::kLast);
					break;
				case EObjType::kWeapon: 
					min_val = 0;
					max_val = NUM_ATTACK_TYPES - 1;
					break;
				case EObjType::kMagicComponent: 
					min_val = 0;
					max_val = 2;
					break;
				case EObjType::kCraftMaterial: 
					min_val = 0;
					max_val = 100;
					break;
				default:
					break;
			}
			OLC_OBJ(d)->set_val(3, MAX(min_val, MIN(number, max_val)));
			break;

		case OEDIT_AFFECTS: number = planebit(arg, &plane, &bit);
			if (number < 0) {
				oedit_disp_affects_menu(d);
				return;
			} else if (number == 0) {
				break;
			} else {
				OLC_OBJ(d)->toggle_affect_flag(plane, 1 << bit);
				oedit_disp_affects_menu(d);
				return;
			}

		case OEDIT_PROMPT_APPLY:
			if ((number = atoi(arg)) == 0)
				break;
			else if (number < 0 || number > kMaxObjAffect) {
				oedit_disp_prompt_apply_menu(d);
				return;
			}
			OLC_VAL(d) = number - 1;
			OLC_MODE(d) = OEDIT_APPLY;
			oedit_disp_apply_menu(d);
			return;

		case OEDIT_APPLY:
			if ((number = atoi(arg)) == 0) {
				OLC_OBJ(d)->set_affected(OLC_VAL(d), EApply::kNone, 0);
				oedit_disp_prompt_apply_menu(d);
			} else if (number < 0 || number >= EApply::kNumberApplies) {
				oedit_disp_apply_menu(d);
			} else {
				if (apply_types[number][0] == '*') {
					SendMsgToChar("&RЭтот параметр устанавливать запрещено.&n\r\n", d->character.get());
					oedit_disp_apply_menu(d);
					return;
				}
				OLC_OBJ(d)->set_affected_location(OLC_VAL(d), static_cast<EApply>(number));
				SendMsgToChar("Modifier : ", d->character.get());
				OLC_MODE(d) = OEDIT_APPLYMOD;
			}
			return;

		case OEDIT_APPLYMOD: OLC_OBJ(d)->set_affected_modifier(OLC_VAL(d), atoi(arg));
			oedit_disp_prompt_apply_menu(d);
			return;

		case OEDIT_EXTRADESC_KEY:
			// пустой ключ оставляем пустым (<NONE>), а не пишем "undefined":
			// на выходе из меню незаполненное экстра-описание удаляется.
			OLC_OBJ(d)->ex_descriptions()[OLC_DESC(d)].keyword = (arg && *arg) ? arg : "";
			oedit_disp_extradesc_menu(d);
			return;

		case OEDIT_EXTRADESC_MENU:
			switch ((number = atoi(arg))) {
				case 0: {
					auto &descs = OLC_OBJ(d)->ex_descriptions();
					// незавершённое описание (нет ключа или текста) удаляем из вектора
					if (descs[OLC_DESC(d)].keyword.empty() || descs[OLC_DESC(d)].description.empty()) {
						descs.erase(descs.begin() + OLC_DESC(d));
						OLC_DESC(d) = -1;
					}
					break;
				}

				case 1: OLC_MODE(d) = OEDIT_EXTRADESC_KEY;
					SendMsgToChar("Enter keywords, separated by spaces :-\r\n| ", d->character.get());
					return;

				case 2: {
					OLC_MODE(d) = OEDIT_EXTRADESC_DESCRIPTION;
					iosystem::write_to_output("Enter the extra description: (/s saves /h for help)\r\n\r\n", d);
					d->backstr = nullptr;
					auto &cur = OLC_OBJ(d)->ex_descriptions()[OLC_DESC(d)];
					if (!cur.description.empty()) {
						iosystem::write_to_output(cur.description.c_str(), d);
						d->backstr = str_dup(cur.description.c_str());
					}
					d->writer.reset(new utils::DelegatedStdStringWriter(cur.description));
					d->max_str = 4096;
					d->mail_to = 0;
					OLC_VAL(d) = 1;
					return;
				}

				case 3: {
					// * Only go to the next description if this one is finished.
					auto &descs = OLC_OBJ(d)->ex_descriptions();
					const int idx = OLC_DESC(d);
					if (!descs[idx].keyword.empty() && !descs[idx].description.empty()) {
						if (idx + 1 < static_cast<int>(descs.size())) {
							OLC_DESC(d) = idx + 1;
						} else {    // Make new extra description and attach at end.
							descs.emplace_back();
							OLC_DESC(d) = static_cast<int>(descs.size()) - 1;
						}
					}
					// * No break - drop into default case.
					[[fallthrough]];
				}
				default: oedit_disp_extradesc_menu(d);
					return;
			}
			break;

		case OEDIT_SKILLS:
			number = atoi(arg);
			if (number == 0) {
				break;
			}
			skill_id = static_cast<ESkill>(number);
			if (MUD::Skills().IsInvalid(skill_id)) {
				SendMsgToChar("Неизвестное умение.\r\n", d->character.get());
			} else if (OLC_OBJ(d)->get_skill(skill_id) != 0) {
				OLC_OBJ(d)->set_skill(skill_id, 0);
			} else if (sscanf(arg, "%d %d", &plane, &bit) < 2) {
				SendMsgToChar("Не указан уровень владения умением.\r\n", d->character.get());
			} else {
				OLC_OBJ(d)->set_skill(skill_id, std::clamp(bit, -200, 200));
			}
			oedit_disp_skills_mod_menu(d);
			return;

		case OEDIT_MORT_REQ: number = atoi(arg);
			OLC_OBJ(d)->set_minimum_remorts(number);
			break;

		case OEDIT_DRINKCON_VALUES:
			switch (number = atoi(arg)) {
				case 0: break;
				case 1: OLC_MODE(d) = OEDIT_POTION_SPELL1_NUM;
					oedit_disp_spells_menu(d);
					return;
				case 2: OLC_MODE(d) = OEDIT_POTION_SPELL2_NUM;
					oedit_disp_spells_menu(d);
					return;
				case 3: OLC_MODE(d) = OEDIT_POTION_SPELL3_NUM;
					oedit_disp_spells_menu(d);
					return;
				case 4:
				case 5:
					if (obj_has_potion_payload(OLC_OBJ(d)->get_type())) {
						if (number == 4) {
							OLC_MODE(d) = OEDIT_POTION_SKILL;
							SendMsgToChar("Навык мастера (-1 = по умолчанию) : ", d->character.get());
						} else {
							OLC_MODE(d) = OEDIT_POTION_STAT;
							SendMsgToChar("Ключевая характеристика (-1 = по умолчанию) : ", d->character.get());
						}
						return;
					}
					SendMsgToChar("Неверный выбор.\r\n", d->character.get());
					drinkcon_values_menu(d);
					return;
				case 6:
				case 7:
				case 8:
					if (OLC_OBJ(d)->get_type() == EObjType::kLiquidContainer
						|| OLC_OBJ(d)->get_type() == EObjType::kFountain) {
						if (number == 6) {
							OLC_MODE(d) = OEDIT_DRINKCON_CAPACITY;
							SendMsgToChar("Ёмкость (макс. объём) : ", d->character.get());
						} else if (number == 7) {
							OLC_MODE(d) = OEDIT_DRINKCON_CURRENT;
							SendMsgToChar("Налито (текущий объём) : ", d->character.get());
						} else {
							OLC_MODE(d) = OEDIT_DRINKCON_TYPE;
							SendMsgToChar("Тип жидкости (0 - вода) : ", d->character.get());
						}
						return;
					}
					SendMsgToChar("Неверный выбор.\r\n", d->character.get());
					drinkcon_values_menu(d);
					return;
				default: SendMsgToChar("Неверный выбор.\r\n", d->character.get());
					drinkcon_values_menu(d);
					return;
			}
			break;
		// issue.potion-hotfix: the retired per-spell level step (OEDIT_POTION_SPELL*_LVL) is skipped --
		// parse_val_spell_num sets the spell and returns to the potion menu on both success and failure.
		case OEDIT_POTION_SPELL1_NUM: number = atoi(arg);
			parse_val_spell_num(d, ObjVal::EValueKey::kSpell1Num, number);
			return;
		case OEDIT_POTION_SPELL2_NUM: number = atoi(arg);
			parse_val_spell_num(d, ObjVal::EValueKey::kSpell2Num, number);
			return;
		case OEDIT_POTION_SPELL3_NUM: number = atoi(arg);
			parse_val_spell_num(d, ObjVal::EValueKey::kSpell3Num, number);
			return;
		case OEDIT_POTION_SPELL1_LVL: number = atoi(arg);
			parse_val_spell_lvl(d, ObjVal::EValueKey::kPotionSpell1Lvl, number);
			return;
		case OEDIT_POTION_SPELL2_LVL: number = atoi(arg);
			parse_val_spell_lvl(d, ObjVal::EValueKey::kPotionSpell2Lvl, number);
			return;
		case OEDIT_POTION_SPELL3_LVL: number = atoi(arg);
			parse_val_spell_lvl(d, ObjVal::EValueKey::kPotionSpell3Lvl, number);
			return;
		case OEDIT_POTION_SKILL: number = atoi(arg);
			OLC_OBJ(d)->SetPotionValueKey(ObjVal::EValueKey::kMakerSkill,
				// issue.magic-items: the maker skill IS the magic skill -- it can far exceed 200 (skill cap
				// is 80 + 5*remort = 575 at max remort, and higher with skill buffs). Cap generously.
				number < 0 ? -1 : std::clamp(number, 0, 1000));
			OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
			drinkcon_values_menu(d);
			return;
		case OEDIT_POTION_STAT: number = atoi(arg);
			OLC_OBJ(d)->SetPotionValueKey(ObjVal::EValueKey::kMakerStat,
				number < 0 ? -1 : std::clamp(number, 0, 100));
			OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
			drinkcon_values_menu(d);
			return;
			// issue.magic-items-hotfix: drink-container/fountain liquid core (val[0..2]) edited via keys' menu.
			case OEDIT_DRINKCON_CAPACITY: number = atoi(arg);
				OLC_OBJ(d)->set_val(0, std::max(0, number));
				OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
				drinkcon_values_menu(d);
				return;
			case OEDIT_DRINKCON_CURRENT: number = atoi(arg);
				OLC_OBJ(d)->set_val(1, std::clamp(number, 0, std::max(0, GET_OBJ_VAL(OLC_OBJ(d), 0))));
				OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
				drinkcon_values_menu(d);
				return;
			case OEDIT_DRINKCON_TYPE: number = atoi(arg);
				OLC_OBJ(d)->set_val(2, std::clamp(number, 0, NUM_LIQ_TYPES - 1));
				OLC_MODE(d) = OEDIT_DRINKCON_VALUES;
				drinkcon_values_menu(d);
				return;
		// issue.magic-items: scroll/wand/staff extended-value editor.
		case OEDIT_SPELLITEM_VALUES:
			switch (number = atoi(arg)) {
				case 0: break;
				case 1: OLC_MODE(d) = OEDIT_SPELLITEM_SPELL1;
					oedit_disp_spells_menu(d);
					return;
				case 2:
					if (OLC_OBJ(d)->get_type() == EObjType::kScroll) {
						OLC_MODE(d) = OEDIT_SPELLITEM_SPELL2;
						oedit_disp_spells_menu(d);
					} else {
						OLC_MODE(d) = OEDIT_SPELLITEM_SKILL;
						SendMsgToChar("Навык мастера (-1 = авт.) : ", d->character.get());
					}
					return;
				case 3:
					if (OLC_OBJ(d)->get_type() == EObjType::kScroll) {
						OLC_MODE(d) = OEDIT_SPELLITEM_SPELL3;
						oedit_disp_spells_menu(d);
					} else {
						OLC_MODE(d) = OEDIT_SPELLITEM_STAT;
						SendMsgToChar("Ключевой стат (-1 = авт.) : ", d->character.get());
					}
					return;
				case 4:
					if (OLC_OBJ(d)->get_type() == EObjType::kScroll) {
						OLC_MODE(d) = OEDIT_SPELLITEM_SKILL;
						SendMsgToChar("Навык мастера (-1 = авт.) : ", d->character.get());
					} else {
						OLC_MODE(d) = OEDIT_SPELLITEM_MAXCHARGES;
						SendMsgToChar("Максимум зарядов : ", d->character.get());
					}
					return;
				case 5:
					if (OLC_OBJ(d)->get_type() == EObjType::kScroll) {
						OLC_MODE(d) = OEDIT_SPELLITEM_STAT;
						SendMsgToChar("Ключевой стат (-1 = авт.) : ", d->character.get());
					} else {
						OLC_MODE(d) = OEDIT_SPELLITEM_CURCHARGES;
						SendMsgToChar("Текущие заряды : ", d->character.get());
					}
					return;
				default: SendMsgToChar("Неверный выбор.\r\n", d->character.get());
					spellitem_values_menu(d);
					return;
			}
			break;
		case OEDIT_SPELLITEM_SPELL1: parse_val_spellitem_num(d, ObjVal::EValueKey::kSpell1Num, atoi(arg));
			return;
		case OEDIT_SPELLITEM_SPELL2: parse_val_spellitem_num(d, ObjVal::EValueKey::kSpell2Num, atoi(arg));
			return;
		case OEDIT_SPELLITEM_SPELL3: parse_val_spellitem_num(d, ObjVal::EValueKey::kSpell3Num, atoi(arg));
			return;
		case OEDIT_SPELLITEM_SKILL: number = atoi(arg);
			OLC_OBJ(d)->SetPotionValueKey(ObjVal::EValueKey::kMakerSkill,
				// issue.magic-items: the maker skill IS the magic skill -- it can far exceed 200 (skill cap
				// is 80 + 5*remort = 575 at max remort, and higher with skill buffs). Cap generously.
				number < 0 ? -1 : std::clamp(number, 0, 1000));
			OLC_MODE(d) = OEDIT_SPELLITEM_VALUES;
			spellitem_values_menu(d);
			return;
		case OEDIT_SPELLITEM_STAT: number = atoi(arg);
			OLC_OBJ(d)->SetPotionValueKey(ObjVal::EValueKey::kMakerStat,
				number < 0 ? -1 : std::clamp(number, 0, 100));
			OLC_MODE(d) = OEDIT_SPELLITEM_VALUES;
			spellitem_values_menu(d);
			return;
		case OEDIT_SPELLITEM_MAXCHARGES: number = atoi(arg);
			OLC_OBJ(d)->SetPotionValueKey(ObjVal::EValueKey::kMaxCharges, std::clamp(number, 0, 200));
			OLC_MODE(d) = OEDIT_SPELLITEM_VALUES;
			spellitem_values_menu(d);
			return;
		case OEDIT_SPELLITEM_CURCHARGES: number = atoi(arg);
			OLC_OBJ(d)->SetPotionValueKey(ObjVal::EValueKey::kCurCharges, std::clamp(number, 0, 200));
			OLC_MODE(d) = OEDIT_SPELLITEM_VALUES;
			spellitem_values_menu(d);
			return;
		case OEDIT_CLONE:
			switch (*arg) {
				case '1': OLC_MODE(d) = OEDIT_CLONE_WITH_TRIGGERS;
					SendMsgToChar("Введите VNUM объекта для клонирования:", d->character.get());
					return;
				case '2': OLC_MODE(d) = OEDIT_CLONE_WITHOUT_TRIGGERS;
					SendMsgToChar("Введите VNUM объекта для клонирования:", d->character.get());
					return;
				case '3': break;    //to main menu
				default: oedit_disp_clone_menu(d);
					return;
			}
			break;
		case OEDIT_CLONE_WITH_TRIGGERS: {
			number = atoi(arg);
			const int rnum_object = GetObjRnum((OLC_OBJ(d)->get_vnum()));
			if (!OLC_OBJ(d)->clone_olc_object_from_prototype(number)) {
				SendMsgToChar("Нет объекта с таким внумом. Повторите ввод : ", d->character.get());
				return;
			}
			if (rnum_object >= 0)
				OLC_OBJ(d)->set_rnum(rnum_object);
			break;
		}
		case OEDIT_CLONE_WITHOUT_TRIGGERS: {
			number = atoi(arg);

			auto proto_script_old = OLC_OBJ(d)->get_proto_script();
			const int rnum_object = GetObjRnum((OLC_OBJ(d)->get_vnum()));

			if (!OLC_OBJ(d)->clone_olc_object_from_prototype(number)) {
				SendMsgToChar("Нет объекта с таким внумом. Повторите ввод: :", d->character.get());
				return;
			}
			if (rnum_object >= 0)
				OLC_OBJ(d)->set_rnum(rnum_object);
			OLC_OBJ(d)->set_proto_script(proto_script_old);
			break;
		}
		default: mudlog("SYSERR: OLC: Reached default case in oedit_parse()!", BRF, kLvlBuilder, SYSLOG, true);
			SendMsgToChar("Oops...\r\n", d->character.get());
			break;
	}

	// * If we get here, we have changed something.
	OLC_VAL(d) = 1;
	oedit_disp_menu(d);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
