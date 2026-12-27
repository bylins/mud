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
#include "gameplay/magic/magic_utils.h"

namespace {

// Шанс короткой (в 1 тик) задержки после удачного сглаза: столько процентов бросков, и ещё нужно выиграть
// у жертвы состязание удачи.
constexpr int kShortCooldownChance = 25;

} // namespace

// issue.magus-veil: the jinx is a spell cast through the ability entry point. The service spell kJinx
// (spells.xml) lays the hex kJinxed and then deals the blow; its target rules, peaceful-room and PK refusals
// and messages are the spell's. The skill keeps what is its own: knowing it, the cooldown, the NPC-only and
// gods' shield checks and its roll.
void do_manadrain(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	if (ch->IsNpc() || !GetSkill(ch, ESkill::kJinx)) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kJinx, ESkillMsg::kDontKnowSkill) + "\r\n", ch);
		return;
	}

	if (IsTimedBySkill(ch, ESkill::kJinx) || ch->Skills().HasActiveCooldown(ESkill::kJinx)) {
		SendMsgToChar("Так часто не получится.\r\n", ch);
		return;
	}

	char arg[kMaxInputLength];
	one_argument(argument, arg);
	CharData *vict = nullptr;
	ObjData *tobj = nullptr;
	RoomData *troom = nullptr;
	int dir = -1;
	if (!FindCastTarget(ESpell::kJinx, arg, ch, &vict, &tobj, &troom, &dir, nullptr) || !vict) {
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

	if (!MayCastAbilitySpell(ch, vict, nullptr, troom, ESpell::kJinx)) {
		return;
	}

	const int skill = GetSkill(ch, ESkill::kJinx);
	const int skill_bonus = std::max(0, (skill - 80) / 6);
	const int level_gap = std::max(0, GetRealLevel(vict) - GetRealLevel(ch) - skill_bonus);
	const int percent = number(1, MUD::Skill(ESkill::kJinx).difficulty);
	const int prob = std::max(20, 90 - 5 * level_gap);
	SendToTC(ch, true, true, true, "&gСГЛАЗ: percent %d prob %d skillbonus %d difflevel %d&n\r\n",
			 percent, prob, skill_bonus, 5 * level_gap);
	const bool success = percent <= prob;
	TrainSkill(ch, ESkill::kJinx, !success, vict);
	if (success) {
		CastAbilitySpell(ch, vict, nullptr, troom, ESpell::kJinx);
	} else {
		const auto &msgs = MUD::SkillMessages();
		act(msgs.GetMessage(ESkill::kJinx, ESkillMsg::kFightMissToChar).c_str(), false, ch, nullptr, vict, kToChar);
		act(msgs.GetMessage(ESkill::kJinx, ESkillMsg::kFightMissToVict).c_str(), false, ch, nullptr, vict, kToVict);
		act(msgs.GetMessage(ESkill::kJinx, ESkillMsg::kFightMissToRoom).c_str(), true, ch, nullptr, vict,
			kToNotVict | kToArenaListen);
	}

	if (!privilege::IsImmortal(ch)) {
		TimedSkill timed;
		timed.skill = ESkill::kJinx;
		const bool lucky = number(1, 100) <= kShortCooldownChance
			&& !vict->purged() && luck::Contest(ch, vict);
		if (lucky || !success) {
			timed.time = 1;
		} else {
			timed.time = 6 - std::min(4, (skill + 30) / 50);
		}
		ImposeTimedSkill(ch, &timed);
	}
}
