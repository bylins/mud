/**
 \file alter_curse.cpp - a part of the Bylins engine.
 \brief issue.spellhandlers: AlterCurse alter-object handler (extracted from magic.cpp).
*/

#include "gameplay/handlers/spell_handlers.h"
#include "gameplay/affects/obj_affects.h"
#include "engine/entities/obj_data.h"
#include "engine/core/comm.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/spell_messages.h"

namespace handlers {

EStageResult AlterCurse(ActionContext &ctx) {
	ObjData *obj = ctx.ovict;
	if (!obj->has_flag(EObjFlag::kNodrop)) {
		obj_affects::Impose(obj, obj_affects::EObjAffect::kCurse, -1);
		// Проклятие убавляет по единице, но не ниже нуля.
		const auto weaken = [obj](const ObjVal::EValueKey key) {
			const int value = obj->GetValue(key);
			if (value > 0) {
				obj->SetValue(key, value - 1);
			}
		};
		if (obj->get_type() == EObjType::kWeapon) {
			weaken(ObjVal::EValueKey::kDiceSides);
		} else if (ObjSystem::is_armor_type(obj)) {
			weaken(ObjVal::EValueKey::kArmorClass);
			weaken(ObjVal::EValueKey::kArmour);
		}
		// issue #3618: испорченные характеристики обратно не поднимаются -- вещь больше не прототип.
		obj->set_extra_flag(EObjFlag::kTransformed);
		return AlterMsg(ctx, ESpellMsg::kAlterObjToChar);
	}
	return EStageResult::kFail;
}

}  // namespace handlers

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
