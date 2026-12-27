#include "manadrain.h"
#include "utils/logger.h"
#include "administration/privilege.h"
#include "skill_messages.h"

#include "engine/entities/char_data.h"
#include "gameplay/abilities/timed_abilities.h"
#include "gameplay/fight/pk.h"
#include "gameplay/fight/common.h"
#include "gameplay/fight/fight_hit.h"
#include "engine/db/global_objects.h"
#include "gameplay/mechanics/damage.h"
#include "gameplay/mechanics/luck.h"
#include "gameplay/magic/magic.h"

namespace {

// Шанс короткой (в 1 тик) задержки после удачного сглаза: столько процентов бросков, и ещё нужно выиграть
// у жертвы состязание удачи.
constexpr int kShortCooldownChance = 25;

} // namespace

void do_manadrain(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {

	struct TimedSkill timed;
	int prob, percent, skill;

	if (ch->IsNpc() || !GetSkill(ch, ESkill::kJinx)) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kJinx, ESkillMsg::kDontKnowSkill) + "\r\n", ch);
		return;
	}

	if (IsTimedBySkill(ch, ESkill::kJinx) || ch->Skills().HasActiveCooldown(ESkill::kJinx)) {
		SendMsgToChar("Так часто не получится.\r\n", ch);
		return;
	}

	CharData *vict = FindVictim(ch, argument);
	if (!vict) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kJinx, ESkillMsg::kNoTarget) + "\r\n", ch);
		return;
	}
//	if (vict->purged()) {
//		return;
//	}

	if (ch == vict) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kJinx, ESkillMsg::kCantTargetSelf) + "\r\n", ch);
		return;
	}

	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kPeaceful) || ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoBattle)) {
		SendMsgToChar("Поищите другое место для выражения своих кровожадных наклонностей.\r\n", ch);
		return;
	}

	if (!vict->IsNpc()) {
		SendMsgToChar("На живом человеке? Креста не вас нет!\r\n", ch);
		return;
	}
	if (IsAffected(vict, EAffect::kGodsShield) || vict->IsFlagged(EMobFlag::kProtect)) {
		SendMsgToChar("Боги хранят вашу жертву.\r\n", ch);
		return;
	}

	if (!may_kill_here(ch, vict, argument)) {
		return;
	}

	skill = GetSkill(ch, ESkill::kJinx);

	percent = number(1, MUD::Skill(ESkill::kJinx).difficulty);
	prob = std::max(20, 90 - 5 * std::max(0, GetRealLevel(vict) - GetRealLevel(ch) - std::max(0, (skill - 80) / 6)));
	auto tmp1 = std::max(0, (skill - 80) / 6);
	auto tmp2 = 5 * std::max(0, GetRealLevel(vict) - GetRealLevel(ch) - std::max(0, (skill - 80) / 6));

	SendToTC(ch, true, true, true, "&gСГЛАЗ: percent %d prob %d skillbonus %d difflevel %d&n\r\n", percent, prob, tmp1, tmp2);
	TrainSkill(ch, ESkill::kJinx, percent > prob, vict);
	Damage manadrainDamage(SkillDmg(ESkill::kJinx), fight::kZeroDmg, fight::kMagicDmg, nullptr);
	manadrainDamage.element = EElement::kDark;
	bool success = percent <= prob;
	if (success) {
		// issue.magus-veil: the jinx no longer drains mana on the spot. It lays the hex kJinxed (the service
		// spell kJinx, no roll of its own); the magus is paid when the hexed victim dies at their or an
		// ally's hand (affects.xml, the kBearerDeath trigger). The hex goes on before the blow, so a
		// victim killed by the blow itself still pays.
		CallMagic(ch, vict, nullptr, nullptr, ESpell::kJinx, GetRealLevel(ch));
		manadrainDamage.dam = 10;
	}
	if (!vict->purged() && vict->in_room == ch->in_room) {
		manadrainDamage.flags.set(fight::kIgnoreBlink);
		manadrainDamage.Process(ch, vict);
	}

	if (!privilege::IsImmortal(ch)) {
		timed.skill = ESkill::kJinx;
		const bool lucky = number(1, 100) <= kShortCooldownChance
			&& luck::Contest(ch, vict);
		if (lucky || !success)
			timed.time = 1;
		else
			timed.time = 6 - std::min(4, (GetSkill(ch, ESkill::kJinx) + 30) / 50);
		ImposeTimedSkill(ch, &timed);
	}
}
