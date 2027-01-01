/**
\file DoDrink.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 28.10.2025.
\brief Brief description.
\detail Detail description.
*/

#include "gameplay/mechanics/auto_bag.h"
#include <fmt/format.h>

#include "engine/core/target_resolver.h"
#include "do_drink.h"
#include "gameplay/mechanics/condition.h"
#include "administration/privilege.h"

#include "engine/entities/obj_data.h"
#include "engine/entities/char_data.h"
#include "gameplay/magic/magic.h"
#include "gameplay/mechanics/liquid.h"
#include "engine/core/utils_char_obj.inl"
#include "gameplay/core/game_limits.h"
#include "gameplay/mechanics/poison.h"
#include "gameplay/core/remort.h"

ObjData *GetDrinkingJar(CharData *ch, char *jar_name);
int CanDrink(CharData *ch, ObjData *jar);
int CalcDrinkAmount(CharData *ch, ObjData *jar, int subcmd);
int IsAbleToDrink(CharData *ch, ObjData *jar, int amount);
void TryDrinkAlcohol(CharData *ch, ObjData *jar, int amount);

void DoDrink(CharData *ch, char *argument, int/* cmd*/, int subcmd) {
	ObjData *jar;
	int amount;
	char name[kMaxInputLength];

	if (ch->IsNpc()) {
		return;
	}

	one_argument(argument, name);

	if (!*name) {
		SendMsgToChar("Пить из чего?\r\n", ch);
		return;
	}

	auto_bag::BagArgument source;
	if (!source.Parse(ch, argument, auto_bag::Direction::kFrom)) {
		return;
	}
	if (source.bag) {
		jar = get_obj_in_list_vis(ch, name, source.bag->get_contains());
		if (!jar) {
			SendMsgToChar("В этой сумке нет такого предмета.\r\n", ch);
			return;
		}
	} else if (!(jar = GetDrinkingJar(ch, name))) {
		return;
	}

	if (!CanDrink(ch, jar)) {
		return;
	}

	if (source.bag) {
		ch->SetFlag(EPlrFlag::kCrashSave);
	}
	if (TryCastSpellsFromLiquid(ch, jar)) {
		return;
	}

	amount = CalcDrinkAmount(ch, jar, subcmd);
	if (!IsAbleToDrink(ch, jar, amount)) {
		return;
	}

	if (subcmd == kScmdDrink) {
		act(fmt::format("$n выпил$g {} из $o1.", drinks[jar->GetValue(ObjVal::EValueKey::kLiquidType)]), true, ch, jar, nullptr, kToRoom);
		SendMsgToChar(fmt::format("Вы выпили {} из {}.\r\n",
								  drinks[jar->GetValue(ObjVal::EValueKey::kLiquidType)], OBJN(jar, ch, grammar::ECase::kGen)), ch);
	} else {
		act("$n отхлебнул$g из $o1.", true, ch, jar, nullptr, kToRoom);
		SendMsgToChar(fmt::format("Вы узнали вкус {}.\r\n", drinks[jar->GetValue(ObjVal::EValueKey::kLiquidType)]), ch);
	}

	if (jar->get_type() != EObjType::kFountain) {
		weight_change_object(jar, -std::min(amount, jar->get_weight()));
	}

	if (
		(drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kDrunk] > 0) && //Если жидкость с градусом
			(
				// Чар все еще не смертельно пьян и не начал трезветь
				(GET_DRUNK_STATE(ch) < kMortallyDrunked && GET_DRUNK_STATE(ch) == GET_COND(ch, condition::kDrunk)) ||
					// Или Чар еще не пьян
					(GET_COND(ch, condition::kDrunk) < kDrunked)
			)
		) {
		// Не понимаю зачем делить на 4, но оставим для пьянки 2
		gain_condition(ch, condition::kDrunk, (int) ((int) drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kDrunk] * amount) / 2);
		GET_DRUNK_STATE(ch) = std::max(GET_DRUNK_STATE(ch), GET_COND(ch, condition::kDrunk));
	}

	if (drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kFull] != 0) {
		gain_condition(ch, condition::kFull, drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kFull] * amount);
		if (drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kFull] < 0 && GET_COND(ch, condition::kFull) <= kNormCondition)
			SendMsgToChar("Вы чувствуете приятную тяжесть в желудке.\r\n", ch);
	}

	if (drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kThirst] != 0) {
		gain_condition(ch, condition::kThirst, drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kThirst] * amount);
		if (drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kThirst] < 0 && GET_COND(ch, condition::kThirst) <= kNormCondition)
			SendMsgToChar("Вы не чувствуете жажды.\r\n", ch);
	}

	TryDrinkAlcohol(ch, jar, amount);
	TryDrinkPoison(ch, jar, amount);

	// empty the container, and no longer poison. 999 - whole fountain //
	if (jar->get_type() != EObjType::kFountain || jar->GetValue(ObjVal::EValueKey::kLiquidCurrent) != 999) {
		jar->SetValue(ObjVal::EValueKey::kLiquidCurrent, jar->GetValue(ObjVal::EValueKey::kLiquidCurrent) - amount);
	}
	if (!jar->GetValue(ObjVal::EValueKey::kLiquidCurrent))    // The last bit //
	{
		jar->SetValue(ObjVal::EValueKey::kLiquidType, 0);
		name_from_drinkcon(jar);
		// Отрава и свежесть живут в ключах; раньше их снимало обнуление val3. Как и при выливании,
		// опустевший сосуд забывает их, иначе вода из колодца в нём оставалась бы отравленной.
		drinkcon::reset_potion_values(jar);
	}
}

ObjData *GetDrinkingJar(CharData *ch, char *jar_name) {
	ObjData *jar = nullptr;
	if (!(jar = get_obj_in_list_vis(ch, jar_name, ch->carrying))) {
		if (!(jar = get_obj_in_list_vis(ch, jar_name, world[ch->in_room]->contents))) {
			SendMsgToChar("Вы не смогли это найти!\r\n", ch);
			return jar;
		}

		if (jar->get_type() == EObjType::kLiquidContainer) {
			SendMsgToChar("Прежде это стоит поднять.\r\n", ch);
			return nullptr;
		}
	}
	return jar;
}

int CanDrink(CharData *ch, ObjData *jar) {
	if (ch->IsFlagged(EPrf::kIronWind)) {
		SendMsgToChar("Не стоит отвлекаться в бою!\r\n", ch);
		return 0;
	}

	if (jar->get_type() == EObjType::kMagicComponent) {
		SendMsgToChar("Не можешь приготовить - покупай готовое!\r\n", ch);
		return 0;
	}

	if (jar->get_type() != EObjType::kLiquidContainer
		&& jar->get_type() != EObjType::kFountain) {
		SendMsgToChar("Не стоит. Козлят и так много!\r\n", ch);
		return 0;
	}

	if (AFF_FLAGGED(ch, EAffect::kStrangled) && AFF_FLAGGED(ch, EAffect::kSilence)) {
		SendMsgToChar("Да вам сейчас и глоток воздуха не проглотить!\r\n", ch);
		return 0;
	}

	if (jar->GetValue(ObjVal::EValueKey::kLiquidCurrent) == 0) {
		SendMsgToChar("Пусто.\r\n", ch);
		return 0;
	}

	return 1;
}

int CalcDrinkAmount(CharData *ch, ObjData *jar, int subcmd) {
	int amount = 1;
	float V = 1.0;

	if (drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kDrunk] > 0) {
		if (GET_COND(ch, condition::kDrunk) >= kMortallyDrunked) {
			amount = -1;
		} else {
			//Тут магия из-за /4
			amount = (2 * kMortallyDrunked - GET_COND(ch, condition::kDrunk)) / drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kDrunk];
			amount = std::max(1, amount); // ну еще чуть-чуть
		}
	} else {
		amount = number(3, 10);
	}

	// Если жидкость утоляет жаду
	if (drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kThirst] < 0) {
		V = (float) -GET_COND(ch, condition::kThirst) / drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kThirst];
	} else if (drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kThirst] > 0) {
		// Если жидоксть вызывает сушняк
		V = (float) (kMaxCondition - GET_COND(ch, condition::kThirst)) / drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kThirst];
	} else {
		V = 999.0;
	}
	amount = MIN(amount, round(V + 0.49999));

	if (subcmd != kScmdDrink) // пьем прямо, не глотаем, не пробуем
	{
		amount = std::min(amount, 1);
	}

	//обрезаем до объема контейнера
	amount = std::min(amount, jar->GetValue(ObjVal::EValueKey::kLiquidCurrent));
	return amount;
}

int IsAbleToDrink(CharData *ch, ObjData *jar, int amount) {
	//Сушняк, если у чара жажда - а напиток сушит (ВОДКА и САМОГОН!!!), заодно спасаем пьяниц от штрафов
	if ( drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kThirst] > 0 && condition::GetCondAboveNorm(ch, condition::kThirst) > 5) {
		SendMsgToChar("У вас пересохло в горле, нужно что-то попить.\r\n", ch);
		return 0;
	}

	if (drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kDrunk] > 0) {
		if (AFF_FLAGGED(ch, EAffect::kAbstinent)) {
			if (GetSkill(ch, ESkill::kHangovering) > 0) {//если опохмел есть
				SendMsgToChar(
					"Вас передернуло от одной мысли о выпивке.\r\nПохоже, вам стоит опохмелиться.\r\n",
					ch);
			} else {
				SendMsgToChar("Вы пытались... но не смогли заставить себя выпить...\r\n", ch);
			}
			return 0;
		}
		if (GET_COND(ch, condition::kDrunk) >= kDrunked) {
			if (GET_DRUNK_STATE(ch) == kMortallyDrunked || GET_COND(ch, condition::kDrunk) < GET_DRUNK_STATE(ch)) {
				SendMsgToChar("На сегодня вам достаточно, крошки уже плавают...\r\n", ch);
				return 0;
			}
		}
	}

	if (amount <= 0 && !privilege::IsGod(ch)) {
		SendMsgToChar("В вас больше не лезет.\r\n", ch);
		return 0;
	}

	if (ch->GetEnemy()) {
		SendMsgToChar("Не стоит отвлекаться в бою.\r\n", ch);
		return 0;
	}
	return 1;
}

void TryDrinkAlcohol(CharData *ch, ObjData *jar, int amount) {
	int duration;

	if (drink_aff[jar->GetValue(ObjVal::EValueKey::kLiquidType)][condition::kDrunk] <= 0)
		return;

	if (amount == 0)
		return;

	// \TODO Все, что ниже, нужно перенестив в отдельную механику опьянения (а можеет и всю функцию)
	if (GET_COND(ch, condition::kDrunk) >= kDrunked) {
		if (GET_COND(ch, condition::kDrunk) >= kMortallyDrunked) {
			SendMsgToChar("Напилися вы пьяны, не дойти вам до дому....\r\n", ch);
		} else {
			SendMsgToChar("Приятное тепло разлилось по вашему телу.\r\n", ch);
		}

		duration = 2 + std::max(0, GET_COND(ch, condition::kDrunk) - kDrunked);

		if (CanUseFeat(ch, EFeat::kDrunkard))
			duration += duration / 2;

		if (!AFF_FLAGGED(ch, EAffect::kAbstinent)
			&& GET_DRUNK_STATE(ch) < kMaxCondition
			&& GET_DRUNK_STATE(ch) == GET_COND(ch, condition::kDrunk)) {
			// **** Decrease AC ***** //
			Affect<EApply> af;
			af.duration = CalcDuration(ch, ch, ESkill::kUndefined, duration, 0, 0, 0);
			af.modifier = -20;
			af.location = EApply::kAc;
			af.affect_type = EAffect::kDrunked;
			af.battleflag.clear();
			ImposeAffect(ch, af, false, false, false, false);
			// **** Decrease HR ***** //
			af.duration = CalcDuration(ch, ch, ESkill::kUndefined, duration, 0, 0, 0);
			af.modifier = -2;
			af.location = EApply::kHitroll;
			af.affect_type = EAffect::kDrunked;
			af.battleflag.clear();
			ImposeAffect(ch, af, false, false, false, false);
			// **** Increase DR ***** //
			af.duration = CalcDuration(ch, ch, ESkill::kUndefined, duration, 0, 0, 0);
			af.modifier = GetRealLevel(ch) / 5 + remort::GetRealRemort(ch) / 5;
			af.location = EApply::kPhysicDamagePercent;
			af.affect_type = EAffect::kDrunked;
			af.battleflag.clear();
			ImposeAffect(ch, af, false, false, false, false);
			// issue.affect-migration: imposition narration on the kDrunked affect (self).
			EmitAffectImpose(ch, nullptr, EAffect::kDrunked, false);
		}
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
