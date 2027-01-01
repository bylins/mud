/**
\file do_drunkoff.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 28.10.2025.
\brief Brief description.
\detail Detail description.
*/

#include <fmt/format.h>

#include "engine/entities/obj_data.h"
#include "gameplay/mechanics/condition.h"
#include "engine/entities/char_data.h"
#include "gameplay/magic/magic.h"
#include "engine/core/target_resolver.h"
#include "gameplay/abilities/timed_abilities.h"
#include "gameplay/mechanics/liquid.h"
#include "engine/db/global_objects.h"
#include "engine/core/utils_char_obj.inl"
#include "gameplay/core/game_limits.h"

void do_drunkoff(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	ObjData *obj;
	struct TimedSkill timed;
	int amount, weight, prob, percent, duration;
	int on_ground = 0;

	if (ch->IsNpc())
		return;

	if (ch->GetEnemy()) {
		SendMsgToChar("Не стоит отвлекаться в бою.\r\n", ch);
		return;
	}

	if (AFF_FLAGGED(ch, EAffect::kDrunked)) {
		SendMsgToChar("Вы хотите испортить себе весь кураж?\r\n" "Это не есть по русски!\r\n", ch);
		return;
	}

	if (!AFF_FLAGGED(ch, EAffect::kAbstinent) && GET_COND(ch, condition::kDrunk) < kDrunked) {
		SendMsgToChar("Не стоит делать этого на трезвую голову.\r\n", ch);
		return;
	}

	if (IsTimedBySkill(ch, ESkill::kHangovering)) {
		SendMsgToChar("Вы не в состоянии так часто похмеляться.\r\n"
					  "Попросите Богов закодировать вас.\r\n", ch);
		return;
	}

	char name[kMaxInputLength];
	one_argument(argument, name);

	if (!*name) {
		for (obj = ch->carrying; obj; obj = obj->get_next_content()) {
			if (obj->get_type() == EObjType::kLiquidContainer) {
				break;
			}
		}
		if (!obj) {
			SendMsgToChar("У вас нет подходящего напитка для похмелья.\r\n", ch);
			return;
		}
	} else if (!(obj = get_obj_in_list_vis(ch, name, ch->carrying))) {
		if (!(obj = get_obj_in_list_vis(ch, name, world[ch->in_room]->contents))) {
			SendMsgToChar("Вы не смогли это найти!\r\n", ch);
			return;
		} else {
			on_ground = 1;
		}
	}

	if (obj->get_type() != EObjType::kLiquidContainer
		&& obj->get_type() != EObjType::kFountain) {
		SendMsgToChar("Этим вы вряд-ли сможете похмелиться.\r\n", ch);
		return;
	}

	if (on_ground && (obj->get_type() == EObjType::kLiquidContainer)) {
		SendMsgToChar("Прежде это стоит поднять.\r\n", ch);
		return;
	}

	if (!obj->GetValue(ObjVal::EValueKey::kLiquidCurrent)) {
		SendMsgToChar("Пусто.\r\n", ch);
		return;
	}

	switch (obj->GetValue(ObjVal::EValueKey::kLiquidType)) {
		case LIQ_BEER:
		case LIQ_WINE:
		case LIQ_ALE:
		case LIQ_QUAS:
		case LIQ_BRANDY:
		case LIQ_VODKA:
		case LIQ_BRAGA: break;
		default: SendMsgToChar("Вспомните народную мудрость :\r\n" "\"Клин вышибают клином...\"\r\n", ch);
			return;
	}

	amount = std::max(1, GET_WEIGHT(ch) / 50);
	if (amount > obj->GetValue(ObjVal::EValueKey::kLiquidCurrent)) {
		SendMsgToChar("Вам точно не хватит этого количества для опохмела...\r\n", ch);
		return;
	}

	timed.skill = ESkill::kHangovering;
	timed.time = 12;
	ImposeTimedSkill(ch, &timed);

	percent = number(1, MUD::Skill(ESkill::kHangovering).difficulty);
	prob = CalcCurrentSkill(ch, ESkill::kHangovering, nullptr);
	TrainSkill(ch, ESkill::kHangovering, percent <= prob, nullptr);
	amount = MIN(amount, obj->GetValue(ObjVal::EValueKey::kLiquidCurrent));
	weight = MIN(amount, obj->get_weight());
	weight_change_object(obj, -weight);    // Subtract amount //
	obj->SetValue(ObjVal::EValueKey::kLiquidCurrent, obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) - amount);
	if (!obj->GetValue(ObjVal::EValueKey::kLiquidCurrent))    // The last bit //
	{
		obj->SetValue(ObjVal::EValueKey::kLiquidType, 0);
		name_from_drinkcon(obj);
		// Отрава и свежесть опустевшего сосуда -- как в do_drink.
		drinkcon::reset_potion_values(obj);
	}

	if (percent > prob) {
		act(fmt::format("Вы отхлебнули {} из $o1, но ваша голова стала еще тяжелее...",
						drinks[obj->GetValue(ObjVal::EValueKey::kLiquidType)]), false, ch, obj, 0, kToChar);
		duration = std::max(1, amount / 3);
		Affect<EApply> af[3];
		af[0].duration = CalcDuration(ch, ch, ESkill::kHangovering, duration, 15, 0, 0);
		af[0].modifier = 0;
		af[0].location = EApply::kDamroll;
		af[0].affect_type = EAffect::kAbstinent;
		af[0].battleflag = {kAfCurable};
		af[1].duration = CalcDuration(ch, ch, ESkill::kHangovering, duration, 15, 0, 0);
		af[1].modifier = 0;
		af[1].location = EApply::kHitroll;
		af[1].affect_type = EAffect::kAbstinent;
		af[1].battleflag = {kAfCurable};
		af[2].duration = CalcDuration(ch, ch, ESkill::kHangovering, duration, 15, 0, 0);
		af[2].modifier = 0;
		af[2].location = EApply::kAc;
		af[2].affect_type = EAffect::kAbstinent;
		af[2].battleflag = {kAfCurable};
		switch (number(0, GetSkill(ch, ESkill::kHangovering) / 20)) {
			case 0:
			case 1: af[0].modifier = -2;
				break;
			case 2:
			case 3: af[0].modifier = -2;
				af[1].modifier = -2;
				break;
			default: af[0].modifier = -2;
				af[1].modifier = -2;
				af[2].modifier = 10;
				break;
		}
		for (prob = 0; prob < 3; prob++) {
			ImposeAffect(ch, af[prob], true, false, true, false);
		}
		gain_condition(ch, condition::kDrunk, amount);
		EmitAffectImpose(ch, nullptr, EAffect::kAbstinent, false);
	} else {
		act(fmt::format("Вы отхлебнули {} из $o1 и почувствовали приятную легкость во всем теле...",
						drinks[obj->GetValue(ObjVal::EValueKey::kLiquidType)]), false, ch, obj, 0, kToChar);
		act("$n похмелил$u и расцвел$g прям на глазах.", false, ch, nullptr, nullptr, kToRoom);
		RemoveAffectFromCharAndRecalculate(ch, EAffect::kAbstinent);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
