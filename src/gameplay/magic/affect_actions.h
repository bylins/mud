/**
 \file affect_actions.h - a part of the Bylins engine.
 \brief Public entry for running an affect's own actions through the cast pipeline. For the affect
        modules (affects/), which must not include magic_internal.h.
*/

#ifndef BYLINS_SRC_GAMEPLAY_MAGIC_AFFECT_ACTIONS_H_
#define BYLINS_SRC_GAMEPLAY_MAGIC_AFFECT_ACTIONS_H_

#include "gameplay/magic/magic.h"
#include "gameplay/abilities/talents_actions.h"

#include <string>
#include <vector>

class CharData;
struct RoomData;

// Run an affect's own (trigger-filtered) actions on the room each tick, cycled
// by phase. Context from ctx_spell; tick_duration (when non-null) carries the affect's current duration
// in/out so a manual_cast handler can branch on / modify it. Defined in affect_triggers.cpp.
ECastResult CastRoomTickActionFromActions(CharData *ch, RoomData *room, ESpell ctx_spell,
										  const std::vector<talents_actions::Action> &actions, int phase,
										  int *tick_duration = nullptr, float fixed_potency = -1.0f,
										  const std::string &aff_dmg_char = "", const std::string &aff_dmg_vict = "",
										  const std::string &aff_dmg_room = "", long damage_author = 0);

// issue.magus-veil: the affect type's own actions on trigger `trig`, as a copy with the MUTATING talent
// patches (op=modify/replace/remove/...) applied that `bearer` -- or the relative each patch names -- can
// use. Additive patches (append/insert) are not included. For passive hooks that read an affect's actions
// at damage time instead of running them through the cast pipeline. Defined in affect_triggers.cpp.
std::vector<talents_actions::Action> PatchedAffectActions(CharData *bearer, EAffect type,
														  talents_actions::EActionTrigger trig);

// issue.magus-veil: the <trigger flags=> test of one kBearerDeath action -- where the caster is, who killed
// the bearer, and who the bearer was to the caster (see EBearerDeathFlag). Defined in affect_triggers.cpp.
bool BearerDeathConditionsMet(const BitsetFlags<talents_actions::EBearerDeathFlag> &flags,
							  CharData *bearer, CharData *caster, CharData *killer);

#endif  // BYLINS_SRC_GAMEPLAY_MAGIC_AFFECT_ACTIONS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
