#include "nav_veil.h"

#include "engine/entities/char_data.h"
#include "gameplay/abilities/timed_abilities.h"
#include "gameplay/magic/magic.h"

void DoNavVeil(CharData *ch, char * /*argument*/, int /*cmd*/, int /*subcmd*/) {
	if (ch->IsNpc() || !CanUseFeat(ch, EFeat::kNavVeil)) {
		SendMsgToChar("Вы не можете этого.\r\n", ch);
		return;
	}
	if (FeatChargesLeft(ch, EFeat::kNavVeil) <= 0) {
		SendMsgToChar("Навь пока не откликается на ваш зов.\r\n", ch);
		return;
	}
	// The service spell imposes the affect (and its talent patches) on the owner only; no success roll.
	if (CallMagic(ch, ch, nullptr, nullptr, ESpell::kNavVeil, GetRealLevel(ch)) == ECastResult::kNotCast) {
		return;
	}
	SpendFeatCharge(ch, EFeat::kNavVeil);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
