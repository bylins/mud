#include "engine/network/msdp/msdp_actions.h"
#include "backstab.h"
#include "gameplay/mechanics/luck.h"
#include "gameplay/classes/mob_classes_info.h"
#include "utils/logger.h"
#include "administration/privilege.h"
#include "gameplay/mechanics/condition.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/mount.h"

#include "skill_messages.h"
#include "gameplay/fight/pk.h"
#include "gameplay/fight/common.h"
#include "gameplay/fight/fight_hit.h"
#include "engine/core/target_resolver.h"
#include "protect.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/magic/magic.h"
#include "gameplay/mechanics/damage.h"
#include "gameplay/core/remort.h"
#include "utils/utils_string.h"

int GetBackstabMultiplier(int level);
int CalcCritBackstabPercent(CharData *ch, CharData *victim);
double CalcCritBackstabMultiplier(CharData *ch, CharData *victim);

// делегат обработки команды заколоть
void DoBackstab(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	if (GetSkill(ch, ESkill::kBackstab) < 1) {
		msdp::ActionRefused(ch, "REQUIREMENTS");
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kBackstab, ESkillMsg::kDontKnowSkill) + "\r\n", ch);
		return;
	}

	const std::string target_name = utils::ExtractFirstArgumentLower(argument);
	CharData *vict = target_resolver::FindCharInRoom(ch, target_name);
	if (!vict) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kBackstab, ESkillMsg::kNoTarget) + "\r\n", ch);
		return;
	}

	if (!may_kill_here(ch, vict, argument))
		return;
	if (!check_pkill(ch, vict, target_name))
		return;

	do_backstab(ch, vict);
}

void do_backstab(CharData *ch, CharData *vict) {
	if (GetSkill(ch, ESkill::kBackstab) < 1) {
		log("ERROR: вызов стаба для персонажа %s (%d) без проверки умения", ch->get_name().c_str(), GET_MOB_VNUM(ch));
		return;
	}

	if (ch->Skills().HasActiveCooldown(ESkill::kBackstab)) {
		msdp::ActionRefused(ch, "COOLDOWN");
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kBackstab, ESkillMsg::kOnCooldown) + "\r\n", ch);
		return;
	};

	if (mount::IsOnHorse(ch)) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kBackstab, ESkillMsg::kCantWhileMounted) + "\r\n", ch);
		return;
	}

	if (ch->GetPosition() < EPosition::kFight) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kBackstab, ESkillMsg::kGetOnFeet) + "\r\n", ch);
		return;
	}

	if (vict == ch) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kBackstab, ESkillMsg::kCantTargetSelf) + "\r\n", ch);
		return;
	}

	if (!GET_EQ(ch, EEquipPos::kWield) && (!ch->IsNpc() || IsCharmice(ch))) {
		msdp::ActionRefused(ch, "NEED_WEAPON");
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kBackstab, ESkillMsg::kNeedWeapon) + "\r\n", ch);
		return;
	}

  if ((!ch->IsNpc() || IsCharmice(ch)) && GET_EQ(ch, EEquipPos::kWield)->GetValue(ObjVal::EValueKey::kAttackType) != to_underlying(fight::EDamageSource::kPierce)) {
        SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kBackstab, ESkillMsg::kWrongWeapon) + "\r\n", ch);
		return;
	}

	if (AFF_FLAGGED(ch, EAffect::kStopRight) || IsUnableToAct(ch)) {
		SendMsgToChar(MUD::SkillMessages().GetMessage(ESkill::kBackstab, ESkillMsg::kCantFightNow) + "\r\n", ch);
		return;
	}

	if (vict->GetEnemy() && !CanUseFeat(ch, EFeat::kThieveStrike)) {
		SendMsgToChar("Ваша цель слишком быстро движется - вы можете пораниться!\r\n", ch);
		return;
	}

	GoBackstab(ch, vict);
}

// *********************** BACKSTAB VICTIM
// Проверка на стаб в бою происходит до вызова этой функции
void GoBackstab(CharData *ch, CharData *vict) {

	if (mount::IsBlockedByHorse(ch))
		return;
//	if (vict->purged()) {
//		return;
//	}

	vict = TryToFindProtector(vict, ch);

	if (!pk_agro_action(ch, vict))
		return;

	if ((vict->IsFlagged(EMobFlag::kAware) && AWAKE(vict)) && !privilege::IsGod(ch)) {
		act("Вы заметили, что $N попытал$u вас заколоть!", false, vict, nullptr, ch, kToChar);
		act("$n заметил$g вашу попытку заколоть $s!", false, vict, nullptr, ch, kToVict);
		act("$n заметил$g попытку $N1 заколоть $s!", false, vict, nullptr, ch, kToNotVict | kToArenaListen);
		msdp::AttackOutcome(ch, false);
		hit(ch, vict, ESkill::kUndefined,
			AFF_FLAGGED(ch, EAffect::kStopRight) ? fight::kOffHand : fight::kMainHand);
		return;
	}

	bool success = false;
///*	
	if (ch->IsFlagged(EPrf::kTester)) {
		SkillRollResult result = MakeSkillTest(ch, ESkill::kBackstab, vict);
		success = result.success;
	} else 
//*/
{
		int percent = number(1, MUD::Skill(ESkill::kBackstab).difficulty);
		int prob = CalcCurrentSkill(ch, ESkill::kBackstab, vict);

		if (CanUseFeat(ch, EFeat::kShadowStrike)) {
			prob = prob + prob * 20 / 100;
		};

		if (vict->GetEnemy()) {
			prob = prob * (GetRealDex(ch) + 50) / 100;
		}

		if (AFF_FLAGGED(ch, EAffect::kHide)) {
			prob += 5;
		}
		if (AFF_FLAGGED(vict, EAffect::kHold)) {
			prob = prob * 5 / 4;
		}
		if (GET_GOD_FLAG(vict, EGf::kGodscurse)) {
			prob = percent;
		}
		if (GET_GOD_FLAG(vict, EGf::kGodsLike) || GET_GOD_FLAG(ch, EGf::kGodscurse)) {
			prob = 0;
		}
		success = percent <= prob;
		SendSkillBalanceMsg(ch, MUD::Skill(ESkill::kBackstab).name, percent, prob, success);
	}

	msdp::AttackOutcome(ch, success);
	TrainSkill(ch, ESkill::kBackstab, success, vict);
	if (!success) {
		Damage dmg(SkillDmg(ESkill::kBackstab), fight::kZeroDmg, fight::kPhysDmg, ch->equipment[EEquipPos::kWield]);
		dmg.Process(ch, vict);
	} else {
		hit(ch, vict, ESkill::kBackstab, fight::kMainHand);
	}
	SetWait(ch, 1, true);
	SetSkillCooldownInFight(ch, ESkill::kGlobalCooldown, 1);
	SetSkillCooldownInFight(ch, ESkill::kBackstab, 2);
}

bool ProcessBackstab(CharData *ch, CharData *victim, HitData &hit_data) {
	if (hit_data.skill_num != ESkill::kBackstab) {
		return false;
	}
	hit_data.ResetFlag(fight::kCritHit);
	hit_data.SetFlag(fight::kIgnoreFireShield);
	if (CanUseFeat(ch, EFeat::kThieveStrike)) {
		hit_data.SetFlag(fight::kIgnoreSanct);
		hit_data.SetFlag(fight::kIgnoreBlink);
		hit_data.SetFlag(fight::kIgnoreArmor);
	} else if (CanUseFeat(ch, EFeat::kShadowStrike)) {
		hit_data.SetFlag(fight::kIgnoreArmor);
	} else {
		hit_data.SetFlag(fight::kHalfIgnoreArmor);
	}
	if (CanUseFeat(ch, EFeat::kShadowStrike)) {
		hit_data.dam *=
			GetBackstabMultiplier(GetEffectiveLevel(ch)) * (1.0 + GetSkill(ch, ESkill::kNoParryHit) / 200.0);
	} else if (CanUseFeat(ch, EFeat::kThieveStrike)) {
		if (victim->GetEnemy()) {
			hit_data.dam *= GetBackstabMultiplier(GetEffectiveLevel(ch));
		} else {
			hit_data.dam *= GetBackstabMultiplier(GetEffectiveLevel(ch)) * 1.3;
		}
	} else {
		hit_data.dam *= GetBackstabMultiplier(GetEffectiveLevel(ch));
	}

	if (!ch->IsNpc()
		&& CanUseFeat(ch, EFeat::kShadowStrike)
		&& !ROOM_FLAGGED(ch->in_room, ERoomFlag::kArena)
		&& !(AFF_FLAGGED(victim, EAffect::kGodsShield) && !(victim->IsFlagged(EMobFlag::kProtect)))
		&& (number(1, 100) <= 6 * condition::GetCondPenalty(ch, condition::kHitroll))
		&& !victim->get_role(RoleBit(EMobClass::kBoss))) {
		victim->set_hit(1);
		hit_data.dam = victim->get_hit() + fight::kLethalDmg;
		SendMsgToChar(ch, "&GПрямо в сердце, насмерть!&n\r\n");
		hit_data.SetFlag(fight::kIgnoreBlink);
		hit_data.ProcessExtradamage(ch, victim);
		return true;
	}

	if (!ch->IsNpc()
		&& (number(1, 100) < CalcCritBackstabPercent(ch, victim) * condition::GetCondPenalty(ch, condition::kHitroll))
		&& (!CalcGeneralSaving(ch, victim, ESaving::kCritical, CalculateSkillRate(ch, ESkill::kBackstab, victim)))) {
		hit_data.dam = static_cast<int>(hit_data.dam * CalcCritBackstabMultiplier(ch, victim));
		if ((hit_data.dam > 0)
			&& !AFF_FLAGGED(victim, EAffect::kGodsShield)
			&& !(victim->IsFlagged(EMobFlag::kProtect))) {
			SendMsgToChar("&GПрямо в сердце!&n\r\n", ch);
			hit_data.SetFlag(fight::kIgnoreBlink);
		}
	}

	hit_data.dam = ApplyResist(victim, EResist::kVitality, hit_data.dam);
	// режем стаб
	if (CanUseFeat(ch, EFeat::kShadowStrike) && !ch->IsNpc()) {
		hit_data.dam = std::min(8000 + remort::GetRealRemort(ch) * 20 * GetRealLevel(ch), hit_data.dam);
	}

	SendToTC(ch, false, true, false, "&CДамага стаба равна = %d&n\r\n", hit_data.dam);
	SendToTC(victim, false, true, false, "&RДамага стаба  равна = %d&n\r\n", hit_data.dam);
	hit_data.ProcessExtradamage(ch, victim);
	return true;
}

int GetBackstabMultiplier(int level) {
	if (level <= 0)
		return 1;    // level 0 //
	else if (level <= 5)
		return 2;    // level 1 - 5 //
	else if (level <= 10)
		return 3;    // level 6 - 10 //
	else if (level <= 15)
		return 4;    // level 11 - 15 //
	else if (level <= 20)
		return 5;    // level 16 - 20 //
	else if (level <= 25)
		return 6;    // level 21 - 25 //
	else if (level <= 30)
		return 7;    // level 26 - 30 //
	else
		return 10;
}

/**
* Процент прохождения крит.стаба = скилл/11 + (декса-20)/(декса/30) для воровского удара,
* для остального в учет только ловку
* при 74х мортах максимальный скилл заколоть будет около 500. декса 90 ессно - получается 75% критстабов.
* попробуем скилл/15 + (декса - 20) / (декса/20) - получается около 50% критстабов.
* Удача -- состязание удачи с жертвой: выиграл -- ещё 5%. Проиграл -- надбавки нет, а при критическом провале
* (бросок d100 от 96, как в проверке удачи при умении) крита нет вовсе.
*/
int CalcCritBackstabPercent(CharData *ch, CharData *victim) {
	constexpr double kLuckBonusPercent = 5.0;
	const bool critical_roll = number(1, 100) > 100 - luck::kSkillTestCriticalPercent;
	const bool lucky = luck::Contest(ch, victim);
	if (!lucky && critical_roll) {
		return 0;
	}
	double percent = lucky ? kLuckBonusPercent : 0.0;

	if (CanUseFeat(ch, EFeat::kThieveStrike)) {
		percent += ((GetRealDex(ch) - 20) / (GetRealDex(ch) * 0.05)) + (GetSkill(ch, ESkill::kBackstab) * 0.066);
	} else {
		percent += (GetRealDex(ch) - 20) / (GetRealDex(ch) * 0.033);
	}
	return static_cast<int>(percent);
}

/*
 *  Расчет множителя критстаба.
* против игроков только у воров.
 */
double CalcCritBackstabMultiplier(CharData *ch, CharData *victim) {
	double bs_coeff = 1.0;
	if (victim->IsNpc()) {
		if (CanUseFeat(ch, EFeat::kThieveStrike)) {
			bs_coeff *= GetSkill(ch, ESkill::kBackstab) * 0.066;
		} else {
			bs_coeff *= GetSkill(ch, ESkill::kBackstab) * 0.04;
		}
		if (CanUseFeat(ch, EFeat::kShadowStrike) && (GetSkill(ch, ESkill::kNoParryHit))) {
			bs_coeff *= (1 + (GetSkill(ch, ESkill::kNoParryHit) * 0.0025));
		}
	} else if (CanUseFeat(ch, EFeat::kThieveStrike)) {
		if (victim->GetEnemy()) {
			bs_coeff *= (1.0 + (GetSkill(ch, ESkill::kBackstab) * 0.00225));
		} else {
			bs_coeff *= (1.0 + (GetSkill(ch, ESkill::kBackstab) * 0.00350));
		}
	}

	return std::max(1.0, bs_coeff);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
