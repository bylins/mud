/**
 \file alter_poison.cpp - a part of the Bylins engine.
 \brief issue.spellhandlers: AlterPoison alter-object handler (extracted from magic.cpp).
*/

#include "gameplay/handlers/spell_handlers.h"
#include "engine/entities/obj_data.h"
#include "engine/core/comm.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/spell_messages.h"

namespace handlers {

EStageResult AlterPoison(ActionContext &ctx) {
	ObjData *obj = ctx.ovict;
	// Отрава хранится в kLiquidPoison -- её читают питьё (TryDrinkPoison) и еда (do_eat), её же снимает
	// "удалить яд". Прежняя запись в val[3] срабатывала только после перезагрузки предмета.
	if (obj->GetPotionValueKey(ObjVal::EValueKey::kLiquidPoison) <= 0
			&& (obj->get_type() == EObjType::kLiquidContainer
				|| obj->get_type() == EObjType::kFountain || obj->get_type() == EObjType::kFood)) {
		obj->SetPotionValueKey(ObjVal::EValueKey::kLiquidPoison, 1);
		obj->set_extra_flag(EObjFlag::kTransformed);   // issue #3618: отрава остается в вещи навсегда
		return AlterMsg(ctx, ESpellMsg::kAlterObjToChar);
	}
	return EStageResult::kFail;
}

}  // namespace handlers

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
