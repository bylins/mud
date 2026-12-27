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
	// The service spell kNavVeil (spells.xml) imposes the affect, with its talent patches, on the owner only,
	// through the ability entry point: no roll, mana or slots; the charge is the feat's own cost.
	if (!MayCastAbilitySpell(ch, ch, nullptr, nullptr, ESpell::kNavVeil)) {
		return;
	}
	if (CastTookEffect(CastAbilitySpell(ch, ch, nullptr, nullptr, ESpell::kNavVeil))) {
		SpendFeatCharge(ch, EFeat::kNavVeil);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
