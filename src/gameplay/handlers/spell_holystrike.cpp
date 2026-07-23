/**
 \file spell_holystrike.cpp - a part of the Bylins engine.
 \brief issue.spellhandlers: SpellHolystrike manual-cast handler (extracted from spells.cpp).
*/

#include "gameplay/handlers/spell_handlers.h"
#include "engine/entities/char_data.h"
#include "engine/core/comm.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/spell_messages.h"
#include "gameplay/magic/magic_internal.h"
#include "engine/core/obj_handler.h"

namespace handlers {

// issue.spellhandlers (stage 9): shared per-target hit, also driven by the Lua manual dispatcher.
// Order is Damage -> Unaffect -> Affect (matches CallMagic's stage order). kHolystrike's
// <unaffect> dispels kEviless on the target and returns kBreak, which skips the hold imposition
// for that just-dispelled minion. Damage always lands first, so the high-damage replacement for
// the old instant_death still bites kEviless minions on the way through. Deliberately runs in a
// *fresh* per-target ActionContext at ch's real level -- not the outer cast's ctx -- bypassing the
// outer cast's own potency/history the same way the original inline loop did.
void ApplyHolystrikeHit(CharData *ch, CharData *target) {
	ActionContext hs_ctx(ch, ESpell::kHolystrike, GetRealLevel(ch), {});
	hs_ctx.cvict = target;
	CastDamage(hs_ctx);
	if (CastUnaffects(hs_ctx) == EStageResult::kBreak) {
		return;
	}
	CastAffect(hs_ctx);
}

// Extracts every corpse object from `room` (SpellHolystrike's post-cast battlefield cleanup).
//
// issue.spellhandlers (stage 9) bug fix: the original inline loop declared its "found a corpse"
// sentinel as `ObjData *o = nullptr;` and then re-declared `o` as the for-range loop variable,
// shadowing the sentinel. The outer `o` was therefore always nullptr, `while (o)` was always
// false, and the loop ran exactly once -- removing at most one corpse per cast instead of every
// corpse. Fixed here (not just renamed) so the fallback and the Lua-driven primitive both remove
// every corpse in the room, matching this function's contract.
void ExtractCorpsesFromRoom(RoomData *room) {
	bool found_corpse;
	do {
		found_corpse = false;
		for (auto obj : room->contents) {
			if (!IS_CORPSE(obj)) {
				continue;
			}

			ExtractObjFromWorld(obj);
			found_corpse = true;
			break;
		}
	} while (found_corpse);
}

// The eligibility rule below is a fixed structural check (undead-ish NPCs, or PCs with
// kZombieDrover), not a tunable formula, so -- like locate_object_candidates's walk -- it stays
// in C++ rather than crossing into Lua; only the per-cast narration/cleanup around it is
// Lua-driven for the manual-cast path.
void RunHolystrikeOverRoom(CharData *ch) {
	const auto people_copy = world[ch->in_room]->people;
	for (const auto tch : people_copy) {
		if (tch->IsNpc()) {
			if (!tch->IsFlagged(EMobFlag::kCorpse)
				&& GET_RACE(tch) != ENpcRace::kZombie
				&& GET_RACE(tch) != ENpcRace::kBoggart) {
				continue;
			}
		} else {
			//Чуток нелогично, но раз зомби гоняет -- сам немного мертвяк. :)
			//Тут сам спелл бредовый... Но пока на скорую руку.
			if (!CanUseFeat(tch, EFeat::kZombieDrover)) {
				continue;
			}
		}

		ApplyHolystrikeHit(ch, tch);
	}
}

EStageResult SpellHolystrike(ActionContext &ctx) {
	CharData *ch = ctx.caster();
	const char *msg1 = "Земля под вами засветилась и всех поглотил плотный туман.";
	const char *msg2 = "Вдруг туман стал уходить обратно в землю, забирая с собой тела поверженных.";

	act(msg1, false, ch, nullptr, nullptr, kToChar);
	act(msg1, false, ch, nullptr, nullptr, kToRoom | kToArenaListen);

	RunHolystrikeOverRoom(ch);

	act(msg2, false, ch, nullptr, nullptr, kToChar);
	act(msg2, false, ch, nullptr, nullptr, kToRoom | kToArenaListen);

	ExtractCorpsesFromRoom(world[ch->in_room]);
	return EStageResult::kSuccess;
}

}  // namespace handlers

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
