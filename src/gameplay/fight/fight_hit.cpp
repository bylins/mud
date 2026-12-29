#include "fight_hit.h"
#include "gameplay/classes/mob_classes_info.h"

#include <fmt/format.h>

#include "utils/logger.h"
#include "administration/privilege.h"
#include "gameplay/mechanics/condition.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/animate_dead.h"
#include "gameplay/mechanics/mount.h"
#include "gameplay/mechanics/resist.h"
#include "gameplay/fight/common.h"

#include "engine/observability/event_sink.h"
#include "engine/ui/color.h"
#include "gameplay/magic/magic.h"
#include "pk.h"
#include "gameplay/statistics/dps.h"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/mechanics/poison.h"
#include "gameplay/ai/mobact.h"
#include "fight.h"
#include "engine/db/global_objects.h"
#include "utils/backtrace.h"
#include "gameplay/ai/mob_memory.h"
#include "gameplay/classes/pc_classes.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/core/remort.h"
#include "gameplay/core/base_stats.h"
#include "gameplay/affects/affect_data.h"
#include "utils/utils_time.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/skills/punctual_style.h"
#include "gameplay/skills/intercept.h"
#include "gameplay/skills/overhelm.h"
#include "gameplay/skills/mighthit.h"
#include "gameplay/skills/deviate.h"
#include "gameplay/skills/parry.h"
#include "gameplay/skills/multyparry.h"
#include "gameplay/skills/shield_block.h"
#include "gameplay/skills/backstab.h"
#include "gameplay/skills/ironwind.h"
#include "engine/observability/helpers.h"
#include "engine/observability/metrics.h"

#include <chrono>
#include "gameplay/mechanics/armor.h"
#include "gameplay/skills/addshot.h"
#include "gameplay/mechanics/sight.h"
#include "utils/accum_profiler.h"

/**
* Расчет множителя дамаги пушки с концентрацией силы.
* Текущая: 1 + ((сила-25)*0.4 + левел*0.2)/10 * ремы/5,
* в цифрах множитель выглядит от 1 до 2.6 с равномерным
* распределением 62.5% на силу и 37.5% на уровни + штрафы до 5 ремов.
* Способность не плюсуется при железном ветре и оглушении.
*/
int CalcStrCondensationDamage(CharData *ch, ObjData * /*wielded*/, int damage) {
	if (ch->IsNpc()
		|| GetRealStr(ch) <= 25
		|| !CanUseFeat(ch, EFeat::kStrengthConcentration)
		|| ch->battle_affects.get(kEafIronWind)
		|| ch->battle_affects.get(kEafOverwhelm)) {
		return damage;
	}
	double str_mod = (GetRealStr(ch) - 25.0) * 0.4;
	double lvl_mod = GetRealLevel(ch) * 0.2;
	double rmt_mod = std::min(5, remort::GetRealRemort(ch)) / 5.0;
	double res_mod = 1.0 + (str_mod + lvl_mod) / 10.0 * rmt_mod;

	return static_cast<int>(damage * res_mod);
}

/**
* Расчет прибавки дамаги со скрытого стиля.
* (скилл/5 + реморты*3) * (среднее/(10 + среднее/2)) * (левел/30)
*/
int CalcNoparryhitDmg(CharData *ch, ObjData *wielded) {
	if (!GetSkill(ch, ESkill::kNoParryHit)) return 0;

	const int dice_count = wielded->GetValue(ObjVal::EValueKey::kDiceCount);
	const int dice_sides = wielded->GetValue(ObjVal::EValueKey::kDiceSides);
	double weap_dmg = ((dice_sides + 1) / 2.0) * dice_count;
	double weap_mod = weap_dmg / (10.0 + weap_dmg / 2.0);
	double level_mod = static_cast<double>(GetRealLevel(ch)) / 30.0;
	double skill_mod = static_cast<double>(GetSkill(ch, ESkill::kNoParryHit)) / 5.0;

	return static_cast<int>((skill_mod + remort::GetRealRemort(ch) * 3.0) * weap_mod * level_mod);
}

// бонусы/штрафы классам за юзание определенных видов оружия (редкостный бред)
void GetClassWeaponMod(ECharClass class_id, const ESkill skill, int *damroll, int *hitroll) {
	int dam = *damroll;
	int calc_thaco = *hitroll;

	switch (class_id) {
		case ECharClass::kSorcerer:
			switch (skill) {
				case ESkill::kLongBlades:
					calc_thaco += 2;
					dam -= 1;
					break;
				case ESkill::kNonstandart:
					calc_thaco += 1;
					dam -= 2;
					break;
				default: break;
			}
			break;

		case ECharClass::kConjurer:
		case ECharClass::kWizard:
		case ECharClass::kCharmer: [[fallthrough]];
		case ECharClass::kNecromancer:
			switch (skill) {
				case ESkill::kAxes:
				case ESkill::kLongBlades: [[fallthrough]];
				case ESkill::kSpades:
					calc_thaco += 1;
					dam += 0;
					break;
				case ESkill::kTwohands:
					calc_thaco += 1;
					dam -= 3;
					break;
				default: break;
			}
			break;

		case ECharClass::kWarrior:
			switch (skill) {
				case ESkill::kShortBlades: [[fallthrough]];
				case ESkill::kPicks:
					calc_thaco += 2;
					dam += 0;
					break;
				default: break;
			}
			break;

		case ECharClass::kRanger:
			switch (skill) {
				case ESkill::kLongBlades: [[fallthrough]];
				case ESkill::kTwohands: calc_thaco += 1;
					dam += 0;
					break;
				default: break;
			}
			break;

		case ECharClass::kGuard:
		case ECharClass::kThief: [[fallthrough]];
		case ECharClass::kAssasine:
			switch (skill) {
				case ESkill::kAxes:
				case ESkill::kLongBlades:
				case ESkill::kTwohands: [[fallthrough]];
				case ESkill::kSpades:
					calc_thaco += 1;
					dam += 0;
					break;
				default: break;
			}
			break;
		case ECharClass::kMerchant:
			switch (skill) {
				case ESkill::kLongBlades: [[fallthrough]];
				case ESkill::kTwohands:
					calc_thaco += 1;
					dam += 0;
					break;
				default: break;
			}
			break;

		case ECharClass::kMagus:
			switch (skill) {
				case ESkill::kLongBlades:
				case ESkill::kTwohands: [[fallthrough]];
				case ESkill::kBows:
					calc_thaco += 1;
					dam += 0;
					break;
				default: break;
			}
			break;
		default: break;
	}

	*damroll = dam;
	*hitroll = calc_thaco;
}

// * Проверка на фит "любимое оружие".
void HitData::CheckWeapFeats(const CharData *ch, ESkill weap_skill, int &calc_thaco, int &dam) {
	switch (weap_skill) {
		case ESkill::kPunch:
			if (ch->HaveFeat(EFeat::kPunchFocus)) {
				calc_thaco -= 2;
				dam += 2;
			}
			break;
		case ESkill::kClubs:
			if (ch->HaveFeat(EFeat::kClubsFocus)) {
				calc_thaco -= 2;
				dam += 2;
			}
			break;
		case ESkill::kAxes:
			if (ch->HaveFeat(EFeat::kAxesFocus)) {
				calc_thaco -= 1;
				dam += 2;
			}
			break;
		case ESkill::kLongBlades:
			if (ch->HaveFeat(EFeat::kLongsFocus)) {
				calc_thaco -= 1;
				dam += 2;
			}
			break;
		case ESkill::kShortBlades:
			if (ch->HaveFeat(EFeat::kShortsFocus)) {
				calc_thaco -= 2;
				dam += 3;
			}
			break;
		case ESkill::kNonstandart:
			if (ch->HaveFeat(EFeat::kNonstandartsFocus)) {
				calc_thaco -= 1;
				dam += 3;
			}
			break;
		case ESkill::kTwohands:
			if (ch->HaveFeat(EFeat::kTwohandsFocus)) {
				calc_thaco -= 1;
				dam += 3;
			}
			break;
		case ESkill::kPicks:
			if (ch->HaveFeat(EFeat::kPicksFocus)) {
				calc_thaco -= 2;
				dam += 3;
			}
			break;
		case ESkill::kSpades:
			if (ch->HaveFeat(EFeat::kSpadesFocus)) {
				calc_thaco -= 1;
				dam += 2;
			}
			break;
		case ESkill::kBows:
			if (ch->HaveFeat(EFeat::kBowsFocus)) {
				calc_thaco -= 7;
				dam += 4;
			}
			break;
		default: break;
	}
}

int HitData::ProcessExtradamage(CharData *ch, CharData *victim) {
	if (!check_valid_chars(ch, victim, __FILE__, __LINE__)) {
		return 0;
	}

	const int memorized_dam = dam;
	dam = std::max(0, dam);
	ProcessMighthit(ch, victim, *this);
	ProcessOverhelm(ch, victim, *this);
	RunObjAffectWeaponHit(wielded, ch, victim, dam);   // issue.obj-affects: poison-on-hit via trigger
	ProcessToxicMob(ch, victim, *this);
	ProcessPunctualStyle(ch, victim, *this);
	auto dmg = GenerateExtradamage(memorized_dam);
	return dmg.Process(ch, victim);
}

Damage HitData::GenerateExtradamage(int initial_dmg) {
	// Если удар парирован, необходимо все равно ввязаться в драку.
	// Вызывается damage с отрицательным уроном
	dam = (initial_dmg >= 0 ? dam : -1);
	Damage dmg(SkillDmg(skill_num), dam, fight::kPhysDmg, wielded);
	dmg.damage_source = fight::EDamageSource(hit_type);
	dmg.dam_critic = dam_critic;
	dmg.flags = GetFlags();
	dmg.ch_start_pos = ch_start_pos;
	dmg.victim_start_pos = victim_start_pos;
	return dmg;
}

/**
 * Инициализация всех нужных первичных полей (отделены в хедере), после
 * этой функции уже начинаются подсчеты собсна хитролов/дамролов и прочего.
 */
void HitData::Init(CharData *ch, CharData *victim) {
	// Find weapon for attack number weapon //
	if (weapon == fight::AttackType::kMainHand) {
		if (!(wielded = GET_EQ(ch, EEquipPos::kWield))) {
			wielded = GET_EQ(ch, EEquipPos::kBoths);
			weapon_pos = EEquipPos::kBoths;
		}
	} else if (weapon == fight::AttackType::kOffHand) {
		wielded = GET_EQ(ch, EEquipPos::kHold);
		weapon_pos = EEquipPos::kHold;
		if (!wielded) { // удар второй рукой
			weap_skill = ESkill::kLeftHit;
// зачем вычисления и спам в лог если ниже переопределяется
//			weap_skill_is = CalcCurrentSkill(ch, weap_skill, victim);
			TrainSkill(ch, weap_skill, true, victim);
		}
	}

	if (wielded && wielded->get_type() == EObjType::kWeapon) {
		// для всех типов атак скилл берется из пушки, если она есть
		weap_skill = static_cast<ESkill>(wielded->get_spec_param());
	} else {
		// удар голыми руками
		weap_skill = ESkill::kPunch;
	}
	if (skill_num == ESkill::kBackstab || skill_num == ESkill::kThrow) {
		TrainSkill(ch, weap_skill, true, victim);
	}
	if (skill_num == ESkill::kUndefined) {
		TrainSkill(ch, weap_skill, true, victim);
		SkillRollResult result = MakeSkillTest(ch, weap_skill, victim);
		weap_skill_is = result.SkillRate;
		if (result.CritLuck) {
			SendMsgToChar(ch, "Вы удачно поразили %s в уязвимое место.\r\n", victim->player_data.PNames[grammar::ECase::kAcc].c_str());
			act("$n поразил$g вас в уязвимое место.", true, ch, nullptr, victim, kToVict);
			act("$n поразил$g $N3 в уязвимое место.", true, ch, nullptr, victim, kToNotVict);
			SetFlag(fight::kCritLuck);
			SetFlag(fight::kIgnoreSanct);
			SetFlag(fight::kHalfIgnoreArmor);
			SetFlag(fight::kIgnoreAbsorbe);
		}
	}
	//* обработка ESkill::kNoParryHit //
	if ((skill_num == ESkill::kUndefined || skill_num == ESkill::kBackstab) && GetSkill(ch, ESkill::kNoParryHit)) {
		int tmp_skill = CalcCurrentSkill(ch, ESkill::kNoParryHit, victim);
		bool success = tmp_skill >= number(1, MUD::Skill(ESkill::kNoParryHit).difficulty);
		TrainSkill(ch, ESkill::kNoParryHit, success, victim);
		if (success) {
			hit_no_parry = true;
		}
	}

	if (ch->battle_affects.get(kEafOverwhelm) || ch->battle_affects.get(kEafHammer)) {
		hit_no_parry = true;
	}

	if (wielded && wielded->get_type() == EObjType::kWeapon) {
		hit_type = wielded->GetValue(ObjVal::EValueKey::kAttackType);
	} else {
		weapon_pos = 0;
		if (ch->IsNpc()) {
			hit_type = ch->mob_specials.attack_type;
		}
	}

	// позиции сражающихся до применения скилов и прочего, что может их изменить
	ch_start_pos = ch->GetPosition();
	victim_start_pos = victim->GetPosition();
}

/**
 * Подсчет статичных хитролов у чара, не меняющихся от рандома типа train_skill
 * (в том числе weap_skill_is) или параметров противника.
 * Предполагается, что в итоге это пойдет в 'счет все' через что-то вроде
 * TestSelfHitroll() в данный момент.
 */
void HitData::CalcBaseHitroll(CharData *ch) {
	if (skill_num != ESkill::kThrow && skill_num != ESkill::kBackstab) {
		if (wielded
			&& wielded->get_type() == EObjType::kWeapon
			&& !ch->IsNpc()) {
			// Apply HR for light weapon
			int percent = 0;
			switch (weapon_pos) {
				case EEquipPos::kWield: percent = (str_bonus(GetRealStr(ch), STR_WIELD_W) - wielded->get_weight() + 1) / 2;
					break;
				case EEquipPos::kHold: percent = (str_bonus(GetRealStr(ch), STR_HOLD_W) - wielded->get_weight() + 1) / 2;
					break;
				case EEquipPos::kBoths:
					percent = (str_bonus(GetRealStr(ch), STR_WIELD_W) +
						str_bonus(GetRealStr(ch), STR_HOLD_W) - wielded->get_weight() + 1) / 2;
					break;
			}
			calc_thaco -= std::min(3, std::max(percent, 0));
		} else if (!ch->IsNpc()) {
			if (!CanUseFeat(ch, EFeat::kBully)) {
				calc_thaco += 4;
			} else {
				calc_thaco -= 3;
			}
		}
	}

	CheckWeapFeats(ch, weap_skill, calc_thaco, dam);

	if (ch->battle_affects.get(kEafOverwhelm) || ch->battle_affects.get(kEafHammer)) {
		calc_thaco -= std::max(0, (GetSkill(ch, weap_skill) - 70) / 8);
	}

	//    AWAKE style - decrease hitroll
	if (ch->battle_affects.get(kEafAwake)
		&& !CanUseFeat(ch, EFeat::kShadowStrike)
		&& skill_num != ESkill::kThrow
		&& skill_num != ESkill::kBackstab) {
		if (CanPerformAutoblock(ch)) {
			// осторожка со щитом в руках у дружа с блоком - штрафы на хитролы (от 0 до 10)
			calc_thaco += GetSkill(ch, ESkill::kAwake) * 5 / 100;
		} else {
			// здесь еще были штрафы на дамаг через деление, но положительного дамага
			// на этом этапе еще нет, так что делили по сути нули
			calc_thaco += ((GetSkill(ch, ESkill::kAwake) + 9) / 10) + 2;
		}
	}

	if (!ch->IsNpc() && skill_num != ESkill::kThrow && skill_num != ESkill::kBackstab) {
		// Casters use weather, int and wisdom
		if (IsCaster(ch)) {
			/*	  calc_thaco +=
				    (10 -
				     complex_skill_modifier (ch, kAny, GAPPLY_ESkill::SKILL_SUCCESS,
							     10));
			*/
			calc_thaco -= (int) ((GetRealInt(ch) - 13) / GetRealLevel(ch));
			calc_thaco -= (int) ((GetRealWis(ch) - 13) / GetRealLevel(ch));
		}
	}

	if (AFF_FLAGGED(ch, EAffect::kBless)) {
		calc_thaco -= 4;
	}
	if (AFF_FLAGGED(ch, EAffect::kCurse)) {
		calc_thaco += 6;
		dam -= 5;
	}

	// Учет мощной и прицельной атаки
	if (ch->IsFlagged(EPrf::kPerformPowerAttack) && CanUseFeat(ch, EFeat::kPowerAttack)) {
		calc_thaco += 2;
	} else if (ch->IsFlagged(EPrf::kPerformGreatPowerAttack) && CanUseFeat(ch, EFeat::kGreatPowerAttack)) {
		calc_thaco += 4;
	} else if (ch->IsFlagged(EPrf::kPerformAimingAttack) && CanUseFeat(ch, EFeat::kAimingAttack)) {
		calc_thaco -= 2;
	} else if (ch->IsFlagged(EPrf::kPerformGreatAimingAttack) && CanUseFeat(ch, EFeat::kGreatAimingAttack)) {
		calc_thaco -= 4;
	}

	// Calculate the THAC0 of the attacker
	if (!ch->IsNpc()) {
		calc_thaco += GetThac0(ch->GetClass(), GetRealLevel(ch));
	} else {
		// штраф мобам по рекомендации Триглава
		calc_thaco += (25 - GetEffectiveLevel(ch) / 3);
	}

	//Вычисляем штраф за голод
	float p_hitroll = condition::GetCondPenalty(ch, condition::kHitroll);

	calc_thaco -= static_cast<int>(GET_REAL_HR(ch) * p_hitroll);
	calc_thaco -= static_cast<int>(str_bonus(GetRealStr(ch), STR_TO_HIT) * p_hitroll);
	if ((skill_num == ESkill::kThrow
		|| skill_num == ESkill::kBackstab)
		&& wielded
		&& wielded->get_type() == EObjType::kWeapon) {
		if (skill_num == ESkill::kBackstab) {
			calc_thaco -= std::max(0, (GetSkill(ch, ESkill::kSneak) + GetSkill(ch, ESkill::kHide) - 100) / 30);
		}
	} else {
		calc_thaco += 4;
	}

	if (IsAffected(ch, EAffect::kBerserk)) {
		calc_thaco -= (12 * ((ch->get_real_max_hit() / 2) - ch->get_hit()) / ch->get_real_max_hit());
	}

}

/**
 * Соответственно подсчет динамических хитролов, не попавших в calc_base_hr()
 * Все, что меняется от раза к разу или при разных противниках
 * При любом изменении содержимого нужно поддерживать адекватность CalcStaticHitroll()
 */
void HitData::CalcCircumstantialHitroll(CharData *ch, CharData *victim) {
	//считаем штраф за голод
	float p_hitroll = condition::GetCondPenalty(ch, condition::kHitroll);
	// штраф в размере 1 хитролла за каждые
	// недокачанные 10% скилла "удар левой рукой"

	if (weapon == fight::AttackType::kOffHand
		&& skill_num != ESkill::kThrow
		&& skill_num != ESkill::kBackstab
		&& !(wielded && wielded->get_type() == EObjType::kWeapon)
		&& !ch->IsNpc()) {
			calc_thaco += std::max(0, (CalcSkillMinCap(victim, ESkill::kLeftHit) - CalcCurrentSkill(ch, ESkill::kLeftHit, victim)) / 10);
	}

	// courage
	if (IsAffected(ch, EAffect::kCourage)) {
		int range = number(1, MUD::Skill(ESkill::kCourage).difficulty + ch->get_real_max_hit() - ch->get_hit());
		int prob = CalcCurrentSkill(ch, ESkill::kCourage, victim);
		TrainSkill(ch, ESkill::kCourage, prob > range, victim);
		if (prob > range) {
			dam += ((GetSkill(ch, ESkill::kCourage) + 19) / 20);
			calc_thaco -= static_cast<int>(((GetSkill(ch, ESkill::kCourage) + 9.0) / 20.0) * p_hitroll);
		}
	}

	// Horse modifier for attacker
	if (!ch->IsNpc() && skill_num != ESkill::kThrow && skill_num != ESkill::kBackstab && mount::IsOnHorse(ch)) {
		mount::ApplyRiderToHit(ch, victim, calc_thaco);
	}

	// not can see (blind, dark, etc)
	if (!sight::CanSee(ch, victim))
		calc_thaco += (CanUseFeat(ch, EFeat::kBlindFight) ? 2 : ch->IsNpc() ? 6 : 10);
	if (!sight::CanSee(victim, ch))
		calc_thaco -= (CanUseFeat(victim, EFeat::kBlindFight) ? 2 : 8);

	// "Dirty" methods for battle
	if (skill_num != ESkill::kThrow && skill_num != ESkill::kBackstab) {
		int prob = (GetSkill(ch, weap_skill) + ChaApp(GetRealCha(ch)).illusive) -
			(GetSkill(victim, weap_skill) + IntApp(GetRealInt(victim)).observation);

		if (prob >= 30 && !victim->battle_affects.get(kEafAwake)
			&& (ch->IsNpc() || !ch->battle_affects.get(kEafPunctual))) {
			calc_thaco -= static_cast<int>((GetSkill(ch, weap_skill) -
				GetSkill(victim, weap_skill) > 60 ? 2 : 1) * p_hitroll);
			if (!victim->IsNpc())
				dam += (prob >= 70 ? 3 : (prob >= 50 ? 2 : 1));
		}
	}

	// AWAKE style for victim
	if (victim->battle_affects.get(kEafAwake)
		&& !AFF_FLAGGED(victim, EAffect::kStopFight)
		&& !AFF_FLAGGED(victim, EAffect::kMagicStopFight)
		&& !AFF_FLAGGED(victim, EAffect::kHold)) {
		// Бросок делает тот, кто защищается осторожкой, -- victim. С разделения train_skill на
		// CalcCurrentSkill + TrainSkill (2021) сюда попал ch, то есть нападающий: у мобов осторожки
		// нет, CalcCurrentSkill возвращал 0, и штраф не срабатывал вовсе, а в pvp доставался тому,
		// кто бьёт. TrainSkill ниже всё это время качал victim -- по нему и выправляем.
		bool success = CalcCurrentSkill(victim, ESkill::kAwake, ch)
			>= number(1, MUD::Skill(ESkill::kAwake).difficulty);
		if (success) {
			// > и зачем так? кто балансом занимается поправте.
			// воткнул мин. разницу, чтобы анализаторы не ругались
			dam -= ch->IsNpc() ? 5 : 4;
			calc_thaco += ch->IsNpc() ? 4 : 2;
		}
		TrainSkill(victim, ESkill::kAwake, success, ch);
	}

	// скилл владения пушкой или голыми руками
	if (weap_skill_is <= 80)
		calc_thaco -= static_cast<int>((weap_skill_is / 20.0) * p_hitroll);
	else if (weap_skill_is <= 160)
		calc_thaco -= static_cast<int>((4.0 + (weap_skill_is - 80.0) / 10.0) * p_hitroll);
	else
		calc_thaco -= static_cast<int>((12.0 + (weap_skill_is - 160.0) / 5.0) * p_hitroll);
}

// * Версия calc_rand_hr для показа по 'счет', без рандомов и статов жертвы.
void HitData::CalcStaticHitroll(CharData *ch) {
	//считаем штраф за голод
	float p_hitroll = condition::GetCondPenalty(ch, condition::kHitroll);
	// штраф в размере 1 хитролла за каждые
	// недокачанные 10% скилла "удар левой рукой"
	if (weapon == fight::AttackType::kOffHand
		&& skill_num != ESkill::kThrow
		&& skill_num != ESkill::kBackstab
		&& !(wielded && wielded->get_type() == EObjType::kWeapon)
		&& !ch->IsNpc()) {
		calc_thaco += (MUD::Skill(ESkill::kLeftHit).difficulty - GetSkill(ch, ESkill::kLeftHit)) / 10;
	}

	// courage
	if (IsAffected(ch, EAffect::kCourage)) {
		dam += ((GetSkill(ch, ESkill::kCourage) + 19) / 20);
		calc_thaco -= static_cast<int>(((GetSkill(ch, ESkill::kCourage) + 9.0) / 20.0) * p_hitroll);
	}

	// Horse modifier for attacker
	if (!ch->IsNpc() && skill_num != ESkill::kThrow && skill_num != ESkill::kBackstab && mount::IsOnHorse(ch)) {
		mount::ApplyRiderHitAndDamage(ch, dam, calc_thaco);
	}

	// скилл владения пушкой или голыми руками
	if (GetSkill(ch, weap_skill) <= 80)
		calc_thaco -= static_cast<int>((GetSkill(ch, weap_skill) / 20.0) * p_hitroll);
	else if (GetSkill(ch, weap_skill) <= 160)
		calc_thaco -= static_cast<int>((4.0 + (GetSkill(ch, weap_skill) - 80.0) / 10.0) * p_hitroll);
	else
		calc_thaco -= static_cast<int>((12.0 + (GetSkill(ch, weap_skill) - 160.0) / 5.0) * p_hitroll);
}

// * Подсчет армор класса жертвы.
void HitData::CalcCircumstantialAc(CharData *victim) {
	victim_ac = CalcTotalAc(victim, victim_ac);
}

void HitData::ProcessDefensiveAbilities(CharData *ch, CharData *victim) {
	ProcessIntercept(ch, *this);
	ProcessDeviate(ch, victim, *this);
	ProcessParry(ch, victim, *this);
	ProcessMultyparry(ch, victim, *this);
	ProcessShieldBlock(ch, victim, *this);
}

/**
 * В данный момент:
 * добавление дамролов с пушек
 * добавление дамага от концентрации силы
 */
void HitData::AddWeaponDmg(CharData *ch, bool need_dice) {
	int damroll;
	const int dice_count = wielded->GetValue(ObjVal::EValueKey::kDiceCount);
	const int dice_sides = wielded->GetValue(ObjVal::EValueKey::kDiceSides);
 	if (need_dice) {
		if (GetFlags()[fight::kCritLuck]) {
			damroll = dice_count * dice_sides;
		} else {
			damroll = RollDices(dice_count, dice_sides);
		}
	} else {
		damroll = (dice_count * dice_sides + dice_count) / 2;
	}
	if (ch->IsNpc()
		&& !ch->IsFlagged(EMobFlag::kCompanion)) {
		damroll *= kMobDamageMult;
	} else {
		damroll = std::min(damroll, damroll * wielded->get_current_durability() / std::max(1, wielded->get_maximum_durability()));
	}

	damroll = CalcStrCondensationDamage(ch, wielded, damroll);
	dam += std::max(1, damroll);
}

void HitData::AddBareHandsDmg(CharData *ch, bool need_dice) {

	if (AFF_FLAGGED(ch, EAffect::kStoneHands)) {
		if (GetFlags()[fight::kCritLuck]) {
			dam += 8 + remort::GetRealRemort(ch) / 2;
		} else {
			dam += need_dice ? RollDices(2, 4) + remort::GetRealRemort(ch) / 2  : 5 + remort::GetRealRemort(ch) / 2;
		}
		if (CanUseFeat(ch, EFeat::kBully)) {
			dam += GetRealLevel(ch) / 5;
			dam += std::max(0, GetRealStr(ch) - 25);
		}
	} else {
		if (GetFlags()[fight::kCritLuck]) {
			dam  += 3;
		} else {
			dam += need_dice? number(1, 3) : 2;
		}
	}
	// Мультипликатор повреждений без оружия и в перчатках (линейная интерполяция)
	// <вес перчаток> <увеличение>
	// 0  50%
	// 5 100%
	// 10 150%
	// 15 200%
	// НА МОЛОТ НЕ ВЛИЯЕТ
	if (!ch->battle_affects.get(kEafHammer)
		|| GetFlags()[fight::kCritHit]) //в метком молоте идет учет перчаток
	{
		int modi = 10 * (5 + (GET_EQ(ch, EEquipPos::kHands) ? std::min(GET_EQ(ch, EEquipPos::kHands)->get_weight(), 18)
															: 0)); //вес перчаток больше 18 не учитывается
		if (ch->IsNpc() || CanUseFeat(ch, EFeat::kBully)) {
			modi = std::max(100, modi);
		}
		dam = modi * dam / 100;
	}
}

// * Расчет шанса на критический удар (не точкой).
void HitData::CalcCritHitChance(CharData *ch) {
	dam_critic = 0;
	int calc_critic = 0;

	// Маги, волхвы и чармисы не умеют критать //
	if ((!ch->IsNpc() && !IsMage(ch) && !IS_MAGUS(ch))
			|| (ch->IsNpc() && (!AFF_FLAGGED(ch, EAffect::kCharmed)
			&& !AFF_FLAGGED(ch, EAffect::kHelper)))) {
		calc_critic = std::min(GetSkill(ch, weap_skill), 70);
		if (CanUseFeat(ch, FindWeaponMasterFeat(weap_skill))) {
			calc_critic += std::max(0, GetSkill(ch, weap_skill) - 70);
		}
		if (CanUseFeat(ch, EFeat::kThieveStrike)) {
			calc_critic += GetSkill(ch, ESkill::kBackstab);
		}
		if (!ch->IsNpc()) {
			calc_critic += static_cast<int>(GetSkill(ch, ESkill::kPunctual) / 2);
			calc_critic += static_cast<int>(GetSkill(ch, ESkill::kNoParryHit) / 3);
		}
		// Мобу перевоплощения уже вошли в эффективный уровень: второй раз их не прибавляем.
		calc_critic += ch->IsNpc() ? GetEffectiveLevel(ch) : GetRealLevel(ch) + remort::GetRealRemort(ch);
	}
	if (number(0, 2000) < calc_critic) {
		SetFlag(fight::kCritHit);
	} else {
		ResetFlag(fight::kCritHit);
	}
}
int HitData::CalcDmg(CharData *ch, bool need_dice) {
	if (ch->IsFlagged(EPrf::kExecutor)) {
		SendMsgToChar(ch, "&YСкилл: %s. Дамага без бонусов == %d&n\r\n", MUD::Skill(weap_skill).GetName(), dam);
	}
	if (GetSkill(ch, weap_skill) == 0) {
		calc_thaco += (50 - std::min(50, GetRealInt(ch))) / 3;
		dam -= (50 - std::min(50, GetRealInt(ch))) / 6;
	} else {
		GetClassWeaponMod(ch->GetClass(), weap_skill, &dam, &calc_thaco);
	}
	if (GetSkill(ch, weap_skill) >= 60) { //от уровня скилла
		dam += ((GetSkill(ch, weap_skill) - 50) / 10);
		if (ch->IsFlagged(EPrf::kExecutor))
			SendMsgToChar(ch, "&YДамага с уровнем скилла == %d&n\r\n", dam);
	}
	// Учет мощной и прицельной атаки
	if (ch->IsFlagged(EPrf::kPerformPowerAttack) && CanUseFeat(ch, EFeat::kPowerAttack)) {
		dam += 5;
	} else if (ch->IsFlagged(EPrf::kPerformGreatPowerAttack) && CanUseFeat(ch, EFeat::kGreatPowerAttack)) {
		dam += 10;
	} else if (ch->IsFlagged(EPrf::kPerformAimingAttack) && CanUseFeat(ch, EFeat::kAimingAttack)) {
		dam -= 5;
	} else if (ch->IsFlagged(EPrf::kPerformGreatAimingAttack) && CanUseFeat(ch, EFeat::kGreatAimingAttack)) {
		dam -= 10;
	}
	if (ch->IsFlagged(EPrf::kExecutor))
		SendMsgToChar(ch, "&YДамага с учетом перков мощная-улучш == %d&n\r\n", dam);
	// courage
	// issue.affects-improve: courage is an affect identity now (IsAffected/EAffect::kCourage), not a
	// spell-affect. Keep master's need_dice averaging so identify (need_dice == false) shows a stable
	// expected damage instead of a fresh roll.
	if (IsAffected(ch, EAffect::kCourage)) {
		const int courage_range = MUD::Skill(ESkill::kCourage).difficulty + ch->get_real_max_hit() - ch->get_hit();
		int range = need_dice ? number(1, courage_range) : (1 + courage_range) / 2;
		int prob = CalcCurrentSkill(ch, ESkill::kCourage, ch);
		if (prob > range) {
			dam += ((GetSkill(ch, ESkill::kCourage) + 19) / 20);
		if (ch->IsFlagged(EPrf::kExecutor))
			SendMsgToChar(ch, "&YДамага с бухлом == %d&n\r\n", dam);
		}
	}
	// обработка по факту попадания
	if (skill_num < ESkill::kFirst) {
		dam += GetAutoattackDamroll(ch, GetSkill(ch, weap_skill));
	if (ch->IsFlagged(EPrf::kExecutor))
		SendMsgToChar(ch, "&YДамага +дамролы автоатаки == %d&n\r\n", dam);
	} else {
		dam += GetRealDamroll(ch);
		if (ch->IsFlagged(EPrf::kExecutor))
			SendMsgToChar(ch, "&YДамага +дамролы скилла== %d&n\r\n", dam);
	}
	if (CanUseFeat(ch, EFeat::kFInesseShot) || CanUseFeat(ch, EFeat::kWeaponFinesse)) {
		dam += str_bonus(GetRealDex(ch), STR_TO_DAM);
	} else {
		dam += str_bonus(GetRealStr(ch), STR_TO_DAM);
	}
	if (ch->IsFlagged(EPrf::kExecutor))
		SendMsgToChar(ch, "&YДамага с бонусами от силы или ловкости == %d str_bonus == %d str == %d&n\r\n", dam, str_bonus(
						  GetRealStr(ch), STR_TO_DAM),
					  GetRealStr(ch));
	// оружие/руки и модификаторы урона скилов, с ними связанных
	if (wielded && wielded->get_type() == EObjType::kWeapon) {
		AddWeaponDmg(ch, need_dice);
		if (ch->IsFlagged(EPrf::kExecutor))
			SendMsgToChar(ch, "&YДамага +кубики оружия дамага == %d вооружен %s vnum %d&n\r\n", dam,
						  wielded->get_PName(grammar::ECase::kGen).c_str(), GET_OBJ_VNUM(wielded));
		if (GET_EQ(ch, EEquipPos::kBoths) && weap_skill != ESkill::kBows) { //двуруч множим на 2
			dam *= 2;
		if (ch->IsFlagged(EPrf::kExecutor))
			SendMsgToChar(ch, "&YДамага двуручем множим на 2 == %d&n\r\n", dam);
		}
		// скрытый удар
		int tmp_dam = CalcNoparryhitDmg(ch, wielded);
		if (tmp_dam > 0) {
			// 0 раунд и стаб = 70% скрытого, дальше раунд * 0.4 (до 5 раунда)
			int round_dam = tmp_dam * 7 / 10;
			if (CanUseFeat(ch, EFeat::kSnakeRage)) {
				if (ch->round_counter >= 1 && ch->round_counter <= 3) {
					dam *= ch->round_counter;
				}
			}
			if (skill_num == ESkill::kBackstab || ch->round_counter <= 0) {
				dam += round_dam;
			} else {
				dam += round_dam*std::min(3, ch->round_counter);
			}
			if (ch->IsFlagged(EPrf::kExecutor))
				SendMsgToChar(ch, "&YДамага от скрытого удара == %d&n\r\n", dam);
		}
	} else {
		AddBareHandsDmg(ch, need_dice);
		if (ch->IsFlagged(EPrf::kExecutor))
			SendMsgToChar(ch, "&YДамага руками == %d&n\r\n", dam);
	}
	if (ch->IsFlagged(EPrf::kExecutor))
		SendMsgToChar(ch, "&YДамага после расчета руки или оружия == %d&n\r\n", dam);

	if (ch->battle_affects.get(kEafIronWind)) {
		dam += GetSkill(ch, ESkill::kIronwind) / 2;
		if (ch->IsFlagged(EPrf::kExecutor))
			SendMsgToChar(ch, "&YДамага после расчета железного ветра == %d&n\r\n", dam);
	}

	if (IsAffected(ch, EAffect::kBerserk)) {
		dam = (dam*std::max(150, 150 + GetRealLevel(ch) +
			RollDices(0, remort::GetRealRemort(ch)) * 2)) / 100;
		if (ch->IsFlagged(EPrf::kExecutor))
			SendMsgToChar(ch, "&YДамага с учетом берсерка== %d&n\r\n", dam);
	}
	if (ch->IsNpc()) { // урон моба из олц
		// при показе (need_dice == false) берём среднее кубиков, иначе урон в опознании "плавает"
		dam += need_dice
			? RollDices(ch->mob_specials.damnodice, ch->mob_specials.damsizedice)
			: ch->mob_specials.damnodice * (ch->mob_specials.damsizedice + 1) / 2;
	}

	mount::ApplyRiderDamageMult(ch, dam);

	if (ch->add_abils.percent_physdam_add != 0) {
		dam = need_dice
			? RollDamagePercent(dam, ch->add_abils.percent_physdam_add)
			: AverageDamagePercent(dam, ch->add_abils.percent_physdam_add);
		if (ch->IsFlagged(EPrf::kExecutor))
			SendMsgToChar(ch, "&YДамага c процентами дамаги == %d, процент = %d&n\r\n",
				dam, ch->add_abils.percent_physdam_add);
	}
	//режем дамаг от голода
	dam *= condition::GetCondPenalty(ch, condition::kDamroll);
	if (ch->IsFlagged(EPrf::kExecutor))
		SendMsgToChar(ch, "&YДамага с бонусами итого == %d&n\r\n", dam);
	return dam;

}

// Breath as magic melee (issue: breath without a pseudo-spell). A breathing mob's
// EMobFlag selects an element + an attack type; the hit is dealt as kMagicDmg of
// that element, so Damage::Process picks the matching resist channel. Replaces the
// old GetSpellIdByBreathflag + CastDamage(kService breath spell) workaround.
namespace {
struct BreathAttack {
	EElement element{EElement::kUndefined};
	fight::EDamageSource source{fight::EDamageSource::kUndefined};
};

BreathAttack GetBreathAttack(CharData *ch) {
	if (ch->IsFlagged(EMobFlag::kFireBreath))     return {EElement::kFire,  fight::EDamageSource::kFireBreath};
	if (ch->IsFlagged(EMobFlag::kGasBreath))      return {EElement::kEarth, fight::EDamageSource::kGasBreath};
	if (ch->IsFlagged(EMobFlag::kFrostBreath))    return {EElement::kAir,   fight::EDamageSource::kFrostBreath};
	if (ch->IsFlagged(EMobFlag::kAcidBreath))     return {EElement::kWater, fight::EDamageSource::kAcidBreath};
	if (ch->IsFlagged(EMobFlag::kLightingBreath)) return {EElement::kDark,  fight::EDamageSource::kLightingBreath};
	return {};
}

// One breath hit: the mob's melee dice dealt as kMagicDmg of the breath element.
// GET_MR keeps its legacy role as a flat chance to fully resist the elemental hit.
// CalcMagicElementCoeff is deliberately NOT applied -- breath is magic melee, not a
// spell; the element alone drives the resist channel inside Damage::Process.
// issue #4000: дыхание -- тоже удар мобом, и триггеры аффектов на удар должны стрелять и для него.
// Раньше ветка дыхания уходила из hit() до блока kPreHit/kPostHit, поэтому дышащий моб не запускал
// ни одного действия своих аффектов на удар (у дышащего вампира, например, не срабатывало лечение).
// Стреляем после нанесения урона: только если урон дошёл и жертва жива (-1 -- погибла).
static void RunBreathHitTriggers(CharData *ch, CharData *victim, int dam) {
	if (dam <= 0 || !victim || victim->purged() || ch->purged()) {
		return;
	}
	EventContext event;
	event.trigger = talents_actions::EActionTrigger::kPostHit;
	event.amount = dam;
	event.actor = victim;
	event.skill = ESkill::kUndefined;
	RunCharEventTriggers(ch, event);
}

// issue #4000: возвращает нанесённый урон (-1, если жертва погибла, 0 если сопротивилась) --
// по нему вызывающий решает, стрелять ли триггерам аффектов на удар.
int DealBreathDamage(CharData *ch, CharData *victim, const BreathAttack &breath, fight::AttackType weapon) {
	if (!pk_agro_action(ch, victim)) {
		return 0;
	}
	int dam = 0;
	if (number(1, 100) > CapResist(victim, GET_MR(victim))) {
		dam = RollDices(ch->mob_specials.damnodice, ch->mob_specials.damsizedice)
			+ GetRealDamroll(ch) + str_bonus(GetRealStr(ch), STR_TO_DAM);
		dam = std::clamp(dam, 0, kMaxHits);
	}
	Damage breath_dmg(SimpleDmg(breath.source), dam, fight::kMagicDmg);
	breath_dmg.element = breath.element;
	// issue #4067: дыхание не проверяет попадание, поэтому каждая атака дышащего за раунд
	// печатала комнате свою строку, и в групповом бою из этого выходил столбик одинаковых
	// строк. Озвучивает первый удар раунда, прочие дыхания наносят урон молча -- тем же
	// приёмом, каким молчит ответ магического зеркала. Первый удар -- это тот, которым моб
	// бьёт первой рукой: обычно правой, а при отбитой правой (kStopRight вешает пинок)
	// первой идёт левая. Ту же руку и тем же способом выбирают stun.cpp и backstab.cpp.
	// Смертельный удар озвучивается всегда: в Process урон может только уменьшиться,
	// поэтому dam меньше текущих хитов -- верный признак, что жертва выживет и строка о
	// смерти с молчанием не потеряется.
	const auto first_hand = AFF_FLAGGED(ch, EAffect::kStopRight) ? fight::kOffHand : fight::kMainHand;
	if (weapon != first_hand && dam < victim->get_hit()) {
		breath_dmg.SilenceGenericMsg();
	}
	return breath_dmg.Process(ch, victim);
}
}  // namespace

/**
* обработка ударов оружием, санка, призма, стили, итд.
*/
namespace {

// Эмиссия события 'miss' для автономного симулятора баланса (issue #2967).
// reason: 'auto_5pct' / 'level_diff' / 'thac0_roll' -- какая ветка hit()
// привела к промаху. В проде список sink'ов пуст -- ранний выход до
// построения Event.
void EmitMissEvent(CharData *ch, CharData *victim, const char *reason) {
	if (!observability::HasAnyEventSink()) return;
	observability::Event ev;
	ev.name = "miss";
	ev.ts_unix_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::system_clock::now().time_since_epoch()).count();
	ev.attrs["attacker_name"] = GET_NAME(ch) ? GET_NAME(ch) : "";
	ev.attrs["victim_name"] = GET_NAME(victim) ? GET_NAME(victim) : "";
	ev.attrs["reason"] = std::string(reason);
	observability::EmitToAllSinks(ev);
}

// "имя #внум" для моба и просто имя для игрока. Номер читается только у NPC: GET_MOB_VNUM на
// игроке лезет в mob_index по отрицательному индексу (то же предостережение стоит ниже, в расчете
// предела damroll для поднятых).
std::string DescribeFighter(CharData *ch) {
	if (!ch) {
		return "отсутствует";
	}
	const char *name = GET_NAME(ch) ? GET_NAME(ch) : "безымянный";
	if (ch->IsNpc()) {
		return fmt::format("{} #{}", name, GET_MOB_VNUM(ch));
	}
	return name;
}

}  // namespace

void hit(CharData *ch, CharData *victim, ESkill type, fight::AttackType weapon) {
	utils::CAccumScope profile_scope(utils::ViolenceProfiler(), "hit");
	if (!victim) {
		return;
	}
	if (!ch || ch->purged() || victim->purged()) {
		// Удаленный бьющий и жертва, умершая в этом же пульсе, -- разные беды, а строка была на
		// обе одна и не называла никого. Жертва тут обычное дело: в групповом бою первый удар
		// убивает, остальные замахи того же пульса приходят в пустоту, и возврат правильный.
		// Удаленный бьющий -- настоящая ошибка, кто-то держит указатель на мертвого. Пока в
		// строке не было ни имен, ни умения, одно пряталось за потоком другого: замах двуручника
		// по убитому давал под две с половиной тысячи строк в сутки и перекрывал все остальное
		// (#4242). Начало строки оставлено прежним, чтобы не ломать уже настроенные выборки.
		log("SYSERROR: ch = %s, victim = %s, бьющий %s, жертва %s, умение %s (%s:%d)",
			ch ? (ch->purged() ? "purged" : "true") : "false",
			victim->purged() ? "purged" : "true",
			DescribeFighter(ch).c_str(), DescribeFighter(victim).c_str(),
			MUD::Skill(type).GetName(), __FILE__, __LINE__);
		return;
	}


	// OpenTelemetry: Measure hit duration
	observability::ScopedMetric hit_metric("combat.hit.duration");
	// Do some sanity checking, in case someone flees, etc.
	if (ch->in_room != victim->in_room || ch->in_room == kNowhere) {
		if (ch->GetEnemy() && ch->GetEnemy() == victim) {
			stop_fighting(ch, true);
		}
		return;
	}
	// Stand awarness mobs
	if (sight::CanSee(victim, ch)
		&& !victim->GetEnemy()
		&& ((victim->IsNpc() && (victim->get_hit() < victim->get_max_hit()
			|| victim->IsFlagged(EMobFlag::kAware)))
			|| AFF_FLAGGED(victim, EAffect::kAwarness))
		&& !AFF_FLAGGED(victim, EAffect::kHold) && victim->get_wait() <= 0) {
		set_battle_pos(victim);
	}

	// Breathing mob: a magic-typed melee attack of an element (no pseudo-spell).
	if (type == ESkill::kUndefined) {
		const BreathAttack breath = GetBreathAttack(ch);
		if (breath.element != EElement::kUndefined) {
			if (!ch->GetEnemy())
				SetFighting(ch, victim);
			if (!victim->GetEnemy())
				SetFighting(victim, ch);
			// AOE breath hits every non-groupmate in the room.
			if (ch->IsFlagged(EMobFlag::kAreaAttack)) {
				const auto people = world[ch->in_room]->people;    // copy: list may change inside the loop
				for (const auto &tch : people) {
					if (privilege::IsImmortal(tch) || ch->in_room == kNowhere || tch->in_room == kNowhere)
						continue;
					if (tch != ch && !group::same_group(ch, tch)) {
						const int breath_dam = DealBreathDamage(ch, tch, breath, weapon);
						if (ch->purged())
							return;
						RunBreathHitTriggers(ch, tch, breath_dam);
						if (ch->purged())
							return;
					}
				}
				return;
			}
			const int breath_dam = DealBreathDamage(ch, victim, breath, weapon);
			RunBreathHitTriggers(ch, victim, breath_dam);
			return;
		}
	}

	//go_autoassist(ch);

	// старт инициализации полей для удара
	HitData hit_params;
	//конвертация скиллов, которые предполагают вызов hit()
	//c тип_андеф, в тип_андеф.
	hit_params.skill_num = type != ESkill::kOverwhelm && type != ESkill::kHammer ? type : ESkill::kUndefined;
	hit_params.weapon = weapon;
	hit_params.Init(ch, victim);
	//  дополнительный маг. дамаг независимо от попадания физ. атаки
	// issue.character-affect-triggers: per-hit (kPreHit) affect triggers, fired once per basic melee hit
	// (skill_num kUndefined; not an overwhelm/hammer setup) -- the same gate the hand-coded kCloudOfArrows
	// proc used. kCloudOfArrows is now data-driven: <actions><trigger kPreHit><target kTarFightVict>
	// <side_spell kCloudOfArrowsBolt>; RunCharHitTriggers casts each bearer's kPreHit action on the current
	// opponent at the proc level (NPC -> real level, как раньше для болта облака стрел).
	if (hit_params.skill_num == ESkill::kUndefined
		&& (ch->GetEnemy()
		|| (!ch->battle_affects.get(kEafHammer) && !ch->battle_affects.get(kEafOverwhelm)))) {
		// здесь можно получить спурженного victim, но ch не умрет от зеркала
		// issue.character-affect-triggers: kPreHit event = pre-damage swing (weapon + weapon-skill known;
		// the physical amount is computed below, so it rides on kPostHit, not here).
		EventContext hit_event;
		hit_event.trigger = talents_actions::EActionTrigger::kPreHit;
		hit_event.weapon = hit_params.wielded;
		hit_event.skill = hit_params.weap_skill;
		hit_event.actor = victim;
		RunCharEventTriggers(ch, hit_event);
		if (ch->purged() || victim->purged()) { // вдруг помер
			return;
		}

		if (ch->in_room != victim->in_room) {  //если сбег по трусости
			return;
		}
	}
	// вычисление хитролов/ац
	hit_params.CalcBaseHitroll(ch);
	hit_params.CalcCircumstantialHitroll(ch, victim);
	hit_params.CalcCircumstantialAc(victim);
	hit_params.CalcDmg(ch); // попытка все собрать в кучу
	// рандом разброс базового дамага для красоты
	if (hit_params.dam > 0) {
		int min_rnd = hit_params.dam - hit_params.dam / 4;
		int max_rnd = hit_params.dam + hit_params.dam / 4;
		hit_params.dam = std::max(1, number(min_rnd, max_rnd));
	}
	if (hit_params.skill_num  == ESkill::kUndefined && !hit_params.GetFlags()[fight::kCritLuck]) { //автоатака
		const int victim_lvl_miss = GetRealLevel(victim) + remort::GetRealRemort(victim);
		const int ch_lvl_miss = GetRealLevel(ch) + remort::GetRealRemort(ch);

		// собсно выяснение попали или нет
		if (victim_lvl_miss - ch_lvl_miss <= 5 || (!ch->IsNpc() && !victim->IsNpc())) {
			// 5% шанс промазать, если цель в пределах 5 уровней или пвп случай
			if ((number(1, 100) <= 5)) {
				hit_params.dam = 0;
				hit_params.ProcessExtradamage(ch, victim);
				hitprcnt_mtrigger(victim);
				EmitMissEvent(ch, victim, "auto_5pct");
				return;
			}
		} else {
			// шанс промазать = разнице уровней и мортов
			const int diff = victim_lvl_miss - ch_lvl_miss;
			if (number(1, 200) <= diff) {
				hit_params.dam = 0;
				hit_params.ProcessExtradamage(ch, victim);
				hitprcnt_mtrigger(victim);
				EmitMissEvent(ch, victim, "level_diff");
				return;
			}
		}
		// всегда есть 5% вероятность попасть (diceroll == 20)
		if ((hit_params.diceroll < 20 && AWAKE(victim))
			&& hit_params.calc_thaco - hit_params.diceroll > hit_params.victim_ac) {
			hit_params.dam = 0;
			hit_params.ProcessExtradamage(ch, victim);
			hitprcnt_mtrigger(victim);
			EmitMissEvent(ch, victim, "thac0_roll");
			return;
		}
	}
	// расчет критических ударов
	hit_params.CalcCritHitChance(ch);
	// зовется до DamageEquipment, чтобы не абузить повреждение пушек
	if (hit_params.weapon_pos) {
		DamageEquipment(ch, hit_params.weapon_pos, hit_params.dam, 10);
	}

	if (ProcessBackstab(ch, victim, hit_params)) {
		return;
	}

	if (hit_params.skill_num == ESkill::kThrow) {
		hit_params.SetFlag(fight::kIgnoreFireShield);
		hit_params.dam *= (CalcCurrentSkill(ch, ESkill::kThrow, victim) + 10) / 10;
		if (ch->IsNpc()) {
			hit_params.dam = std::min(300, hit_params.dam);
		}
		hit_params.dam = ApplyResist(victim, EResist::kVitality, hit_params.dam);
		hit_params.ProcessExtradamage(ch, victim);
		return;
	}
	//Рассчёт шанса точного стиля:
	bool paladine_inspiration = false;
	if (!IsCharmice(ch) && ch->battle_affects.get(kEafPunctual) && ch->punctual_wait <= 0 && ch->get_wait() <= 0
		&& (hit_params.diceroll >= 18 - AFF_FLAGGED(victim, EAffect::kHold))) {
		SkillRollResult result = MakeSkillTest(ch, ESkill::kPunctual, victim);
		bool success = result.success;
		TrainSkill(ch, ESkill::kPunctual, success, victim);
		if (!privilege::IsImmortal(ch)) {
			PUNCTUAL_WAIT_STATE(ch, 1 * kBattleRound);
		}
		if (success && (hit_params.calc_thaco - hit_params.diceroll < hit_params.victim_ac - 5
			|| result.CritLuck)) {
			hit_params.SetFlag(fight::kCritHit);
			hit_params.dam_critic = CalcPunctualCritDmg(ch, victim, hit_params.wielded);
			SendToTC(ch, false, true, false, "&CДамага точки равна = %d&n\r\n", hit_params.dam_critic);
			SendToTC(victim, false, true, false, "&CДамага точки равна = %d&n\r\n", hit_params.dam_critic);
			if (!privilege::IsImmortal(ch)) {
				PUNCTUAL_WAIT_STATE(ch, 2 * kBattleRound);
			}
			paladine_inspiration = true;
		}
	}

	// обнуляем флаги, если у нападающего есть лаг
	if ((ch->battle_affects.get(kEafOverwhelm) || ch->battle_affects.get(kEafHammer)) && ch->get_wait() > 0) {
		ch->battle_affects.unset(kEafOverwhelm);
		ch->battle_affects.unset(kEafHammer);
	}

	// обработка защитных скилов (захват, уклон, парир, веер, блок)
	hit_params.ProcessDefensiveAbilities(ch, victim);

	// точный стиль: если точка сработала, дамаг не может быть нулевым
	if (hit_params.GetFlags()[fight::kCritHit] && hit_params.dam_critic && hit_params.dam <= 0) {
		hit_params.dam = 1;
	}

	// kPaladineInspiration - только если удар не заблокирован полностью
	if (paladine_inspiration && hit_params.dam > 0) {
		CallMagic(ch, victim, nullptr, nullptr, ESpell::kPaladineInspiration, GetRealLevel(ch));
	}

	// итоговый дамаг
	SendToTC(ch, false, true, true, "&CНанёс: Регуляр дамаг = %d&n\r\n", hit_params.dam);
	SendToTC(victim, false, true, true, "&CПолучил: Регуляр дамаг = %d&n\r\n", hit_params.dam);
	int made_dam = hit_params.ProcessExtradamage(ch, victim);

	// issue.character-affect-triggers: kPostHit event = a landed melee hit resolved. Fires only when
	// the hit dealt damage AND the victim survived (made_dam == -1 means the victim died this hit -> no
	// post-hit trigger on a corpse). Event carries the actual amount, the weapon, the weapon-skill and
	// the victim, for handlers (no XML grammar for these).
	if (made_dam != -1 && hit_params.dam > 0) {
		EventContext dmg_event;
		dmg_event.trigger = talents_actions::EActionTrigger::kPostHit;
		dmg_event.amount = hit_params.dam;
		dmg_event.weapon = hit_params.wielded;
		dmg_event.skill = hit_params.weap_skill;
		dmg_event.actor = victim;
		RunCharEventTriggers(ch, dmg_event);
		if (ch->purged() || victim->purged()) {
			return;
		}
	}

	//Обнуление лага, когда виктим убит с применением
	//оглушить или молотить. Чтобы все это было похоже на
	//действие скиллов экстраатак(пнуть, сбить и т.д.)
/*
	if (ch->get_wait() > 0
		&& made_dam == -1
		&& (type == ESkill::kOverwhelm
			|| type == ESkill::kHammer))
	{
		ch->set_wait(0u);
	} */
	if (made_dam == -1) {
		if (type == ESkill::kOverwhelm) {
			ch->setSkillCooldown(ESkill::kOverwhelm, 0u);
		} else if (type == ESkill::kHammer) {
			ch->setSkillCooldown(ESkill::kHammer, 0u);
		}
	}

	// check if the victim has a hitprcnt trigger
	if (made_dam != -1) {
		// victim is not dead after hit
		hitprcnt_mtrigger(victim);
	}
}

// Обработка доп.атак
void ProcessExtrahits(CharData *ch, CharData *victim, ESkill type, fight::AttackType weapon) {
	if (!ch || ch->purged()) {
		log("SYSERROR: ch = %s (%s:%d)", ch ? (ch->purged() ? "purged" : "true") : "false", __FILE__, __LINE__);
		return;
	}
	ProcessIronWindHits(ch, weapon);
	ProcessMultyShotHits(ch, victim, type, weapon);
	// Цель могли добить доп.атаки выше: victim тут -- указатель, взятый до них, и по
	// выбывшему из мира бойцу главный удар уже некому нанести.
	if (!victim || victim->in_room == kNowhere) {
		return;
	}
	hit(ch, victim, type, weapon);
}

int CalcPcDamrollBonus(CharData *ch) {
	const int kMaxRemortForDamrollBonus = 35;
	const int kRemortDamrollBonus[kMaxRemortForDamrollBonus + 1] =
		{0, 0, 0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7, 8, 8, 8, 8, 8};
	int bonus = 0;
	if (IS_VIGILANT(ch) || IS_GUARD(ch) || IS_RANGER(ch)) {
		bonus = kRemortDamrollBonus[std::min(kMaxRemortForDamrollBonus, remort::GetRealRemort(ch))];
	}
	// И с чего бы такое счастье именно обладателям луков и допа?
	// Кстати, к ремортам оно каким боком?
//	if (CanUseFeat(ch, EFeat::kBowsFocus) && GetSkill(ch, ESkill::kAddshot)) {
//		bonus *= 3;
//	}
	return bonus;
}

int CalcNpcDamrollBonus(CharData *ch) {
	const int level = GetEffectiveLevel(ch);
	if (level > kStrongMobLevel) {
		return static_cast<int>(level * number(100, 200) / 100.0);
	}
	return 0;
}

/**
* еще есть рандом дамролы, в данный момент максимум 30d127
*/
// Предел дамролла подчинённого. У поднятой нежити (хозяин + флаг kCorpse) он выше -- так
// заведено в GetRealDamroll, и автоатака считает по тому же правилу. Своему виду нежити
// предел можно задать в cfg/mechanics/animate_dead.xml (damroll_cap): у верхних видов бонусы
// от подъёма и «сил зла» иначе упираются в общий потолок.
static int CharmiceDamrollCap(CharData *ch) {
	// rnum < 0 -- моб без прототипа в памяти (так бывает в тестах и у служебных существ),
	// GET_MOB_VNUM на таком читать нельзя: он лезет в mob_index по отрицательному индексу.
	if (ch->IsNpc() && ch->get_rnum() >= 0) {
		const int tier_cap = MUD::AnimateDead().DamrollCapOf(GET_MOB_VNUM(ch));
		if (tier_cap > 0) {
			return tier_cap;
		}
	}

	return IsMortifier(ch) ? 100 : 50;
}

int GetRealDamroll(CharData *ch) {
	if (ch->IsNpc() && !IsCharmice(ch)) {
		return std::max(0, GET_DR(ch) + GET_DR_ADD(ch) + CalcNpcDamrollBonus(ch));
	}

	int bonus = CalcPcDamrollBonus(ch);
	return std::clamp(GET_DR(ch) + GET_DR_ADD(ch) + 2 * bonus, -50, CharmiceDamrollCap(ch) + 2 * bonus);
}

int GetAutoattackDamroll(CharData *ch, int weapon_skill) {
	if (ch->IsNpc() && !IsCharmice(ch)) {
		return std::max(0, GET_DR(ch) + GET_DR_ADD(ch) + CalcNpcDamrollBonus(ch));
	}
	if (IsCharmice(ch)) {
		// Кап от умения оружия подчинённому не годится: его дамролл приходит из прототипа,
		// подъёма и баффов, а не из прокачки. У костяка велета кулачный бой 80 давал кап 40,
		// и обрезались как его собственные 50 из прототипа, так и весь бонус сил зла
		// (issue #3958, разбор в #3670). Предел -- тот же, что в GetRealDamroll.
		return std::max(0, std::min(GET_DR(ch) + GET_DR_ADD(ch), CharmiceDamrollCap(ch)));
	}
	return std::min(GET_DR(ch) + GET_DR_ADD(ch) + 2 * CalcPcDamrollBonus(ch), weapon_skill / 2); //попробюуем так
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
