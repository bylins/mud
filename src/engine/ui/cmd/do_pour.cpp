/**
\file do_pour.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 28.10.2025.
\brief Brief description.
\detail Detail description.
*/

#include <fmt/format.h>

#include "do_pour.h"
#include "engine/core/target_resolver.h"

#include "engine/entities/obj_data.h"
#include "engine/entities/char_data.h"
#include "engine/db/world_objects.h"
#include "engine/core/utils_char_obj.inl"
#include "gameplay/mechanics/liquid.h"
#include <algorithm>

void do_pour(CharData *ch, char *argument, int/* cmd*/, int subcmd) {
	char arg1[kMaxInputLength];
	char arg2[kMaxInputLength];
	ObjData *from_obj = nullptr, *to_obj = nullptr;
	int amount;

	two_arguments(argument, arg1, arg2);

	if (subcmd == kScmdPour) {
		if (!*arg1)    // No arguments //
		{
			SendMsgToChar("Откуда переливаем?\r\n", ch);
			return;
		}
		if (!(from_obj = get_obj_in_list_vis(ch, arg1, ch->carrying))) {
			SendMsgToChar("У вас нет этого!\r\n", ch);
			return;
		}
		if (from_obj->get_type() != EObjType::kLiquidContainer
			&& from_obj->get_type() != EObjType::kPotion) {
			SendMsgToChar("Вы не можете из этого переливать!\r\n", ch);
			return;
		}
	}
	if (subcmd == kScmdFill) {
		if (!*arg1)    // no arguments //
		{
			SendMsgToChar("Что и из чего вы хотели бы наполнить?\r\n", ch);
			return;
		}
		if (!(to_obj = get_obj_in_list_vis(ch, arg1, ch->carrying))) {
			SendMsgToChar("У вас этого нет!\r\n", ch);
			return;
		}
		if (to_obj->get_type() != EObjType::kLiquidContainer) {
			act("Вы не можете наполнить $o3!", false, ch, to_obj, 0, kToChar);
			return;
		}
		if (!*arg2)    // no 2nd argument //
		{
			act("Из чего вы планируете наполнить $o3?", false, ch, to_obj, 0, kToChar);
			return;
		}
		if (!(from_obj = get_obj_in_list_vis(ch, arg2, world[ch->in_room]->contents))) {
			SendMsgToChar(fmt::format("Вы не видите здесь '{}'.\r\n", arg2), ch);
			return;
		}
		if (from_obj->get_type() != EObjType::kFountain) {
			act("Вы не сможете ничего наполнить из $o1.", false, ch, from_obj, 0, kToChar);
			return;
		}
	}
	// issue.magic-items: у зелья заклинание переехало в extra_values, сырой val[1] теперь 0, поэтому
	// им нельзя мерить "пустоту" -- зелье это одна единица, полная пока существует. Пустоту проверяем
	// только для сосудов/колодцев.
	if (from_obj->get_type() != EObjType::kPotion && from_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) == 0) {
		act("Пусто.", false, ch, from_obj, 0, kToChar);
		return;
	}
	if (subcmd == kScmdPour)    // pour //
	{
		if (!*arg2) {
			SendMsgToChar("Куда вы хотите лить? На землю или во что-то?\r\n", ch);
			return;
		}
		if (!str_cmp(arg2, "out") || !str_cmp(arg2, "земля")) {
			act("$n опустошил$g $o3.", true, ch, from_obj, 0, kToRoom);
			act("Вы опустошили $o3.", false, ch, from_obj, 0, kToChar);

			// Зелье -- одна единица, выливается целиком: уничтожаем, а не обнуляем (иначе оставался
			// бы пустой "отвар" без заклинания). Опустошение val ниже -- для сосудов/колодцев.
			if (from_obj->get_type() == EObjType::kPotion) {
				ExtractObjFromWorld(from_obj);
				return;
			}

			weight_change_object(from_obj, -from_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent));    // Empty //

			from_obj->SetValue(ObjVal::EValueKey::kLiquidCurrent, 0);
			from_obj->SetValue(ObjVal::EValueKey::kLiquidType, 0);
			from_obj->set_spec_param(0);
			name_from_drinkcon(from_obj);
			drinkcon::reset_potion_values(from_obj);

			return;
		}
		if (!(to_obj = get_obj_in_list_vis(ch, arg2, ch->carrying))) {
			SendMsgToChar("Вы не можете этого найти!\r\n", ch);
			return;
		}
		if (to_obj->get_type() != EObjType::kLiquidContainer
			&& to_obj->get_type() != EObjType::kFountain) {
			SendMsgToChar("Вы не сможете в это налить.\r\n", ch);
			return;
		}
	}
	if (to_obj == from_obj) {
		SendMsgToChar("Более тупого действа вы придумать, конечно, не могли.\r\n", ch);
		return;
	}

	if (to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) != 0
		&& from_obj->get_type() != EObjType::kPotion
		&& to_obj->GetValue(ObjVal::EValueKey::kLiquidType) != from_obj->GetValue(ObjVal::EValueKey::kLiquidType)) {
		SendMsgToChar("Вы станете неплохим Химиком, но не в нашей игре.\r\n", ch);
		return;
	}
	if (to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) >= to_obj->GetValue(ObjVal::EValueKey::kLiquidCapacity)) {
		SendMsgToChar("Там нет места.\r\n", ch);
		return;
	}
	if (from_obj->has_flag(EObjFlag::kNopour)) {
		SendMsgToChar(ch, "Вы перевернули %s, потрусили, но ничего перелить не удалось.\r\n",
					  from_obj->get_PName(grammar::ECase::kAcc).c_str());
		return;
	}

	//Переливает из бутылки с зельем в емкость
	if (from_obj->get_type() == EObjType::kPotion) {
		int result = drinkcon::check_equal_potions(from_obj, to_obj);
		if (to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) == 0 || result > 0) {
			SendMsgToChar(ch, "Вы занялись переливанием зелья в %s.\r\n", OBJN(to_obj, ch, grammar::ECase::kAcc));
			// issue.potion-hotfix: a potion bottle is ONE unit, and its spoilage timer is its own
			// object timer (get_timer). The container's CONTENTS freshness lives in kLiquidTimer (never
			// val[3], which is now purely the poison slot). Blend the freshness weighted by quantity.
			int n1 = 1;
			int n2 = to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent);
			int t1 = from_obj->get_timer();
			int t2 = std::max(0, to_obj->GetPotionValueKey(ObjVal::EValueKey::kLiquidTimer));
			const int blended_timer = (n1 * t1 + n2 * t2) / (n1 + n2);
//				SendMsgToChar(ch, "n1 == %d, n2 == %d, t1 == %d, t2== %d, результат %d\r\n", n1, n2, t1, t2, GET_OBJ_VAL(to_obj, 3));
//				sprintf(buf, "Игрок %s наполняет емкость. Первая емкость: %s (%d) Вторая емкость %s (%d). SCMD %d",
//						GET_NAME(ch), from_obj->get_PName(ECase::kGen).c_str(), GET_OBJ_VNUM(from_obj), to_obj->get_PName(ECase::kGen).c_str(),  GET_OBJ_VNUM(to_obj), subcmd);
//				mudlog(buf, CMP, kLvlImmortal, SYSLOG, true);
//				sprintf(buf, "кол1 == %d, кол2 == %d, time1 == %d, time2== %d, результат %d\r\n", n1, n2, t1, t2, GET_OBJ_VAL(to_obj, 3));
//				mudlog(buf, CMP, kLvlImmortal, SYSLOG, true);
			if (to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) == 0) {
				drinkcon::copy_potion_values(from_obj, to_obj);
				// определение названия зелья по содержащемуся заклинанию //
				drinkcon::generate_drinkcon_name(to_obj, static_cast<ESpell>(from_obj->GetSpellItemSpellNum(1)));
			} else {
				// issue.potion-hotfix: mixing into a non-empty container blends the maker skill/stat by
				// quantity (n2 units already there + this one poured-in unit).
				drinkcon::mix_potion_values(to_obj, from_obj, n2, n1);
			}
			// set AFTER copy_potion_values (which resets the potion/liquid keys) so freshness survives.
			to_obj->SetPotionValueKey(ObjVal::EValueKey::kLiquidTimer, blended_timer);
			weight_change_object(to_obj, 1);
			to_obj->SetValue(ObjVal::EValueKey::kLiquidCurrent, to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) + 1);
			// issue.potion-hotfix: the container now holds spoiling potion -- track its contents' freshness.
			world_objects.decay_manager().register_perishable(to_obj);
			ExtractObjFromWorld(from_obj);
			return;
		} else if (result < 0) {
			SendMsgToChar("Не пытайтесь подмешать более слабое зелье!\r\n", ch);
			return;
		} else {
			SendMsgToChar(
				"Смешивать разные зелья?! Да вы, батенька, гурман!\r\n", ch);
			return;
		}
	}

	//Переливает из емкости или колодца с зельем куда-то
	if ((from_obj->get_type() == EObjType::kLiquidContainer
		|| from_obj->get_type() == EObjType::kFountain)
		&& is_potion(from_obj)) {
		if (to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) == 0) {
			drinkcon::spells_to_drinkcon(from_obj, to_obj);
		} else {
			const int result = drinkcon::check_equal_drinkcon(from_obj, to_obj);
			if (result < 0) {
				SendMsgToChar("Не пытайтесь подмешать более слабое зелье!\r\n", ch);
				return;
			} else if (!result) {
				SendMsgToChar(
					"Смешивать разные зелья?! Да вы, батенька, гурман!\r\n", ch);
				return;
			}
		}
	}

	if (subcmd == kScmdPour) {
		SendMsgToChar(ch, "Вы занялись переливанием %s в %s.\r\n",
					  drinks[from_obj->GetValue(ObjVal::EValueKey::kLiquidType)], OBJN(to_obj, ch, grammar::ECase::kAcc));
	}
	if (subcmd == kScmdFill) {
		act("Вы наполнили $o3 из $O1.", false, ch, to_obj, from_obj, kToChar);
		act("$n наполнил$g $o3 из $O1.", true, ch, to_obj, from_obj, kToRoom);
	}

	// копируем тип жидкости //
	to_obj->SetValue(ObjVal::EValueKey::kLiquidType, from_obj->GetValue(ObjVal::EValueKey::kLiquidType));

	// issue #3727: сколько переливаем -- не больше свободного места в приемнике и не больше того,
	// что реально есть в источнике. Раньше приемник заливали "под горлышко", а недолив правили тем,
	// что val[1] источника уходил в минус. После переезда ликвид-ядра в ObjVal так делать нельзя:
	// ObjVal::set удаляет запись при отрицательном значении, get_val на пропавшем ключе молча
	// откатывается на сырой val[] (после миграции он нулевой), и коррекция получала 0 вместо
	// недостачи -- приемник оставался полным, а жидкость бралась из воздуха: 144 глотка самогона
	// превращались в 500. Бездонный фонтан (val[1] == 999) по-прежнему наливает сколько влезет.
	const bool endless_source = (from_obj->get_type() == EObjType::kFountain
			&& from_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) == 999);
	const int free_space = to_obj->GetValue(ObjVal::EValueKey::kLiquidCapacity) - to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent);
	amount = endless_source ? free_space : std::min(free_space, from_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent));

	const int n1 = amount;                      // сколько долили
	const int n2 = to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent);      // сколько уже было
	const int t1 = std::max(0, from_obj->GetPotionValueKey(ObjVal::EValueKey::kLiquidTimer));
	const int t2 = std::max(0, to_obj->GetPotionValueKey(ObjVal::EValueKey::kLiquidTimer));
	// issue.potion-hotfix: blend the two containers' CONTENTS freshness (kLiquidTimer) by fill amount.
	// issue #3727: вес первого слагаемого -- перелитый объем, а не все содержимое источника.
	if (n1 + n2 > 0) {
		to_obj->SetPotionValueKey(ObjVal::EValueKey::kLiquidTimer, (n1 * t1 + n2 * t2) / (n1 + n2));
	}
//	sprintf(buf, "Игрок %s переливает жижку. Первая емкость: %s (%d) Вторая емкость %s (%d). SCMD %d",
//		GET_NAME(ch), from_obj->get_PName(ECase::kGen).c_str(), GET_OBJ_VNUM(from_obj), to_obj->get_PName(ECase::kGen).c_str(),  GET_OBJ_VNUM(to_obj), subcmd);
//	mudlog(buf, CMP, kLvlImmortal, SYSLOG, true);
//	sprintf(buf, "кол1 == %d, кол2 == %d, time1 == %d, time2== %d, результат %d\r\n", n1, n2, t1, t2, GET_OBJ_VAL(to_obj, 3));
//	mudlog(buf, CMP, kLvlImmortal, SYSLOG, true);

	// New alias //
	if (to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) == 0) {
		name_to_drinkcon(to_obj, from_obj->GetValue(ObjVal::EValueKey::kLiquidType));
	}
	// issue.potion-hotfix: mixing a potion into a non-empty container blends the maker skill/stat by
	// quantity -- the n2 units already there plus the `amount` poured in. Spells match (checked above).
	if (n2 > 0 && is_potion(from_obj)) {
		drinkcon::mix_potion_values(to_obj, from_obj, n2, amount);
	}
	if (!endless_source) {
		from_obj->SetValue(ObjVal::EValueKey::kLiquidCurrent, from_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) - amount);
	}
	to_obj->SetValue(ObjVal::EValueKey::kLiquidCurrent, to_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) + amount);
	// issue.potion-hotfix: a freshly filled liquid container's contents spoil over time -- track it.
	world_objects.decay_manager().register_perishable(to_obj);

	// Then the poison boogie //


	if (!endless_source && from_obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) <= 0)    // Источник опустел //
	{
		from_obj->SetValue(ObjVal::EValueKey::kLiquidCurrent, 0);
		from_obj->SetValue(ObjVal::EValueKey::kLiquidType, 0);
		name_from_drinkcon(from_obj);
		drinkcon::reset_potion_values(from_obj);
	}

	// And the weight boogie //
	if (from_obj->get_type() != EObjType::kFountain) {
		weight_change_object(from_obj, -amount);
	}
	weight_change_object(to_obj, amount);    // Add weight //
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
