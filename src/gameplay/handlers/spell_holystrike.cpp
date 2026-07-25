/**
 \file spell_holystrike.cpp - a part of the Bylins engine.
 \brief SpellHolystrike manual-cast handler.
*/

#include "gameplay/handlers/spell_handlers.h"
#include "engine/entities/char_data.h"
#include "engine/core/comm.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/spell_messages.h"
#include "gameplay/magic/magic_internal.h"
#include "engine/core/obj_handler.h"

namespace handlers {

// Shared per-target hit, also driven by the Lua manual dispatcher. Order is Damage -> Unaffect ->
// Affect; kHolystrike's <unaffect> dispels kEviless and returns kBreak, skipping the hold for a
// just-dispelled minion. Runs in a fresh per-target ActionContext at ch's real level, not the
// outer cast's ctx.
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
// The original inline loop shadowed its "found a corpse" sentinel with the for-range loop
// variable, so it always stopped after removing at most one corpse; fixed here.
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

// Fixed structural eligibility check (undead-ish NPCs, or PCs with kZombieDrover); not a tunable
// formula, so it stays in C++ rather than crossing into Lua.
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
