#include "protect.h"
#include "skill_messages.h"

#include "gameplay/fight/pk.h"
#include "gameplay/fight/fight.h"
#include "gameplay/fight/common.h"
#include "gameplay/fight/fight_hit.h"
#include "engine/entities/char_data.h"
#include "engine/core/target_resolver.h"
#include "engine/db/global_objects.h"
#include "utils/grammar/gender.h"
#include "utils/utils_string.h"

// Stop covering one's protectee, announcing it to both parties. The message is a
// protect-skill concern; CharData::remove_protecting() is a silent data primitive
// (also called from death/extract/dtor paths, where these messages must not fire).
static void StopProtecting(CharData *ch) {
	auto *vict = ch->get_protecting();
	if (!vict) {
		return;
	}
	SendMsgToChar(ch, "Вы перестали прикрывать %s.\r\n", GET_PAD(vict, 3));
	SendMsgToChar(vict, "%s перестал%s прикрывать вас.\r\n", GET_NAME(ch), grammar::SexEnding(ch->get_sex(), 1));
	ch->remove_protecting();
}

// ************** PROTECT PROCEDURES
void go_protect(CharData *ch, CharData *vict) {
	if (IsUnableToAct(ch)) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kProtect, ESkillMsg::kCantFightNow) + "\r\n", ch);
		return;
	}
	if (ch->get_protecting() && ch->get_protecting() != vict) {
		StopProtecting(ch);
	}
	ch->set_protecting(vict);
	act("Вы попытаетесь прикрыть $N3 от нападения.", false, ch, 0, vict, kToChar);
}

void do_protect(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	const std::string target_name = utils::ExtractFirstArgumentLower(argument);
	if (target_name.empty()) {
		if (ch->get_protecting()) {
			StopProtecting(ch);
		} else {
			SendMsgToChar("Вы никого не прикрываете.\r\n", ch);
		}
		return;
	}

	if (ch->IsNpc() || !GetSkill(ch, ESkill::kProtect)) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kProtect, ESkillMsg::kDontKnowSkill) + "\r\n", ch);
		return;
	}
	if (ch->Skills().HasActiveCooldown(ESkill::kProtect)) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kProtect, ESkillMsg::kOnCooldown) + "\r\n", ch);
		return;
	};

	CharData *vict = target_resolver::FindCharInRoom(ch, target_name);
	if (!vict) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kProtect, ESkillMsg::kNoTarget) + "\r\n", ch);
		return;
	};

	if (vict == ch) {
		SendMsgToChar("Попробуйте парировать удары или защищаться щитом.\r\n", ch);
		return;
	}

	if (ch->GetEnemy() == vict) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kProtect, ESkillMsg::kCantTargetSelf) + "\r\n", ch);
		return;
	}

	CharData *tch = nullptr;
	for (const auto i : world[ch->in_room]->people) {
		if (i->GetEnemy() == vict) {
			tch = i;
			break;
		}
	}

	if (vict->IsNpc() && tch
		&& (!tch->IsNpc()
			|| (AFF_FLAGGED(tch, EAffect::kCharmed)
				&& tch->has_master()
				&& !tch->get_master()->IsNpc()))
		&& (!ch->IsNpc()
			|| (AFF_FLAGGED(ch, EAffect::kCharmed)
				&& ch->has_master()
				&& !ch->get_master()->IsNpc()))) {
		SendMsgToChar("Вы пытаетесь прикрыть чужого противника.\r\n", ch);
		return;
	}

	for (const auto tch : world[ch->in_room]->people) {
		if (tch->GetEnemy() == vict && !may_kill_here(ch, tch, argument)) {
			return;
		}
	}

	go_protect(ch, vict);
}

bool IsAbleToProtect(const CharData *protector) {
	return !AFF_FLAGGED(protector, EAffect::kStopFight)
		&& !AFF_FLAGGED(protector, EAffect::kMagicStopFight)
		&& !AFF_FLAGGED(protector, EAffect::kBlind)
		&& !AFF_FLAGGED(protector, EAffect::kHold)
		&& protector->GetPosition() >= EPosition::kFight;
}

bool IsProtectedNow(const CharData *victim) {
	if (victim->in_room == kNowhere) {
		return false;
	}
	for (const auto protector : world[victim->in_room]->people) {
		if (protector != victim
			&& !protector->IsNpc()
			&& protector->get_protecting() == victim
			&& IsAbleToProtect(protector)) {
			return true;
		}
	}
	return false;
}

CharData *TryToFindProtector(CharData *victim, CharData *ch) {
	int percent = 0;
	int prob = 0;
	bool protect = false;

	if (ch->GetEnemy() == victim)
		return victim;

	for (const auto vict : world[victim->in_room]->people) {
		if (vict->get_protecting() == victim && IsAbleToProtect(vict)) {
			if (vict == ch) {
				act("Вы попытались напасть на того, кого прикрывали, и замерли в глубокой задумчивости.",
					false, vict, 0, victim, kToChar);
				act("$N пытается напасть на вас! Лучше бы вам отойти.", false, victim, 0, vict, kToChar);
				vict->remove_protecting();
				SetBattleLag(vict, 1);
				Affect<EApply> af;
				af.affect_type = EAffect::kStopFight;
				af.location = EApply::kNone;
				af.modifier = 0;
				af.duration = CalcDuration(vict, vict, ESkill::kUndefined, 1, 0, 0, 0);
				af.battleflag = {kAfBattledec, kAfPulsedec};
				ImposeAffect(vict, af, true, false, true, false);
				return victim;
			}

			if (protect) {
				SendMsgToChar(vict,
							  "Чьи-то широкие плечи помешали вам прикрыть %s.\r\n",
							  GET_PAD(vict->get_protecting(), 3));
				continue;
			}

			protect = true;
			percent = number(1, MUD::Skill(ESkill::kProtect).difficulty);
			prob = CalcCurrentSkill(vict, ESkill::kProtect, victim);
			prob = prob * 8 / 10;
			if (vict->Skills().HasActiveCooldown(ESkill::kProtect)) {
				prob /= 2;
			};
			if (GET_GOD_FLAG(vict, EGf::kGodscurse)) {
				prob = 0;
			}
			bool success = prob >= percent;
			ImproveSkill(vict, ESkill::kProtect, success, ch);
			SendSkillBalanceMsg(ch, MUD::Skill(ESkill::kProtect).name, percent, prob, success);

			if ((vict->GetEnemy() != ch) && (ch != victim)) {
				// агрим жертву после чего можно будет проверить возможно ли его здесь прикрыть(костыли конечно)
				if (!pk_agro_action(ch, victim))
					return victim;
				if (!may_kill_here(vict, ch, NoArgument))
					continue;
				// Вписываемся в противника прикрываемого ...
				stop_fighting(vict, false);
				SetFighting(vict, ch);
			}

			if (!success) {
				act("Вы не смогли прикрыть $N3.", false, vict, 0, victim, kToChar);
				act("$N не смог$Q прикрыть вас.", false, victim, 0, vict, kToChar);
				act("$n не смог$q прикрыть $N3.", true, vict, 0, victim, kToNotVict | kToArenaListen);
				//set_wait(vict, 3, true);
				SetSkillCooldownInFight(vict, ESkill::kGlobalCooldown, 3);
			} else {
				if (!pk_agro_action(vict, ch))
					return victim; // по аналогии с реском прикрывая кого-то можно пофлагаться
				act("Вы героически прикрыли $N3, приняв удар на себя.", false, vict, 0, victim, kToChar);
				act("$N героически прикрыл$G вас, приняв удар на себя.", false, victim, 0, vict, kToChar);
				act("$n героически прикрыл$g $N3, приняв удар на себя.",
					true,
					vict,
					0,
					victim,
					kToNotVict | kToArenaListen);
				//set_wait(vict, 1, true);
				SetSkillCooldownInFight(vict, ESkill::kGlobalCooldown, 1);
				SetSkillCooldownInFight(vict, ESkill::kProtect, 1);
				return vict;
			}
		}
	}
	return victim;
}
