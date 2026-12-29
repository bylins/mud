/**
 \file alter_bless.cpp - a part of the Bylins engine.
 \brief issue.spellhandlers: AlterBless alter-object handler (extracted from magic.cpp).
*/

#include "gameplay/handlers/spell_handlers.h"
#include "gameplay/affects/obj_affects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/core/comm.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/spell_messages.h"

namespace handlers {

EStageResult AlterBless(ActionContext &ctx) {
	CharData *ch = ctx.caster();
	ObjData *obj = ctx.ovict;
	// Благословение прибавляет прочность и кубы, поэтому имеет смысл только для оружия и брони.
	// Раньше благословить можно было что угодно, вплоть до хлеба.
	if (obj->get_type() != EObjType::kWeapon && !ObjSystem::is_armor_type(obj)) {
		return EStageResult::kFail;
	}
	if (!obj->has_flag(EObjFlag::kBless) && (obj->get_weight() <= 5 * GetRealLevel(ch))) {
		if (obj->has_flag(EObjFlag::kNodrop)) {
			obj->unset_extraflag(EObjFlag::kNodrop);
			if (obj->get_type() == EObjType::kWeapon) {
				obj->SetValue(ObjVal::EValueKey::kDiceSides, obj->GetValue(ObjVal::EValueKey::kDiceSides) + 1);
			}
		}
		obj->add_maximum(std::max(obj->get_maximum_durability() >> 2, 1));
		obj->set_current_durability(obj->get_maximum_durability());
		obj_affects::Impose(obj, obj_affects::EObjAffect::kBless, -1);
		return AlterMsg(ctx, ESpellMsg::kAlterObjToChar);
	}
	return EStageResult::kFail;
}

}  // namespace handlers

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
