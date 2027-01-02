/**
\file damage.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 05.11.2025.
\brief Brief description.
\detail Detail description.
*/

#include "gameplay/statistics/combat_log.h"
#include "damage.h"
#include "gameplay/core/experience.h"
#include "utils/logger.h"
#include "administration/privilege.h"
#include "utils/grammar/gender.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/mount.h"
#include "gameplay/mechanics/resist.h"
#include "gameplay/mechanics/bonus.h"
#include "engine/entities/char_data.h"
#include "engine/db/global_objects.h"
// \TODO Используемые функции из fight.h нужно вынести в механики. Помереть, скажем, можно не только в бою.
#include "gameplay/fight/fight.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/clans/house_exp.h"
#include "gameplay/statistics/dps.h"
#include "engine/observability/event_sink.h"
#include "gameplay/core/remort.h"
#include "engine/ui/color.h"
#include "gameplay/core/game_limits.h"
#include "engine/core/utils_char_obj.inl"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/magic/magic.h"   // issue.character-affect-triggers: RunCharEventTriggers / EventContext (kKill)
#include "gameplay/affects/affect_messages.h"   // issue.damage-change: affects::AffectActions
#include "gameplay/abilities/talents_actions.h"  // issue.damage-change: DamageChange / kWardDamage
#include "gameplay/abilities/ability_resources.h"
#include "gameplay/magic/affect_actions.h"   // issue.magus-veil: PatchedAffectActions
#include "gameplay/ai/spec_procs.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/tutelar.h"
#include "gameplay/mechanics/sight.h"
#include "utils/backtrace.h"

#include <chrono>

#include <fmt/format.h>
#include "utils/accum_profiler.h"

void TryRemoveExtrahits(CharData *ch, CharData *victim);

// Estern - нужно разобраться, почему функции работы с опытом распиханы по всем углам
//
// Критический удар: во сколько раз растёт урон и какая доля максимума жизни жертвы -- его потолок
// (урон крита не больше max_hit / kCritHitMaxHitDivisor).
constexpr int kCritHitMultiplier = 2;
constexpr int kCritHitMaxHitDivisor = 8;

int CritHitDamage(CharData *victim, int dam) {
	// С декабря 2022 года сопротивление по ошибке применялось к исходному урону, а удвоенный
	// затирался, и крит прибавки не давал вовсе (#4283).
	const int crit = std::min(victim->get_real_max_hit() / kCritHitMaxHitDivisor, dam * kCritHitMultiplier);
	const int bonus = std::max(0, crit - dam);
	return dam + ApplyResist(victim, EResist::kVitality, bonus);
}

void Damage::CalcArmorDmgAbsorption(CharData *victim) {
	// броня на физ дамаг
	if (dam > 0 && dmg_type == fight::kPhysDmg) {
		DamageEquipment(victim, kNowhere, dam, 50);
		if (!flags[fight::kCritHit] && !flags[fight::kIgnoreArmor]) {
			// 50 брони = 50% снижение дамага
			int max_armour = 50;
			if (CanUseFeat(victim, EFeat::kImpregnable) && victim->IsFlagged(EPrf::kAwake)) {
				// непробиваемый в осторожке - до 75 брони
				max_armour = 75;
			}
			if (CanUseFeat(victim, EFeat::kShadowStrike) && victim->IsFlagged(EPrf::kAwake)) {
				// танцующая тень в осторожке - до 60 брони
				max_armour = 60;
			}
			int tmp_dam = dam * std::max(0, std::min(max_armour, GET_ARMOUR(victim))) / 100;
			// ополовинивание брони по флагу скила
			if (tmp_dam >= 2 && flags[fight::kHalfIgnoreArmor]) {
				tmp_dam /= 2;
			}
			dam -= tmp_dam;
			// крит удар умножает дамаг, если жертва без призмы и без лед.щита
		}
	}
}

/**
 * Обработка поглощения физ урона.
 * \return true - полное поглощение
 */
bool Damage::CalcDmgAbsorption(CharData *ch, CharData *victim) {
	if (dmg_type == fight::kPhysDmg
		&& skill_id < ESkill::kFirst
		&& spell_id < ESpell::kUndefined
		&& dam > 0
		&& GET_ABSORBE(victim) > 0) {
		// шансы поглощения: непробиваемый в осторожке 15%, остальные 10%
		int chance = 10 + remort::GetRealRemort(victim) / 3;
		if (CanUseFeat(victim, EFeat::kImpregnable)
			&& victim->IsFlagged(EPrf::kAwake)) {
			chance += 5;
		}
		// физ урон - прямое вычитание из дамага
		if (number(1, 100) <= chance) {
			dam -= GET_ABSORBE(victim) / 2;
			if (dam <= 0) {
				act("Ваши доспехи полностью поглотили удар $n1.",
					false, ch, nullptr, victim, kToVict);
				act("Доспехи $N1 полностью поглотили ваш удар.",
					false, ch, nullptr, victim, kToChar);
				act("Доспехи $N1 полностью поглотили удар $n1.",
					true, ch, nullptr, victim, kToNotVict | kToArenaListen);
				return true;
			}
		}
	}
	if (dmg_type == fight::kMagicDmg
		&& dam > 0
		&& GET_ABSORBE(victim) > 0
		&& !flags[fight::kIgnoreAbsorbe]) {
// маг урон - по 1% за каждые 2 абсорба, максимум 25% (цифры из mag_damage)
		int absorb = std::min(GET_ABSORBE(victim) / 2, 25);
		dam -= dam * absorb / 100;
	}
	return false;
}

// issue.damage-change: does the victim have an active affect that declares a given category property?
// Lets engine damage rules test a declared affect property instead of naming a specific affect id. A
// shield's property counts only when it is the shield chosen for this hit (so ice/air stay selection-
// gated); a non-shield affect (e.g. prismatic aura) counts whenever it is present.
static bool VictimAffectDeclares(int selected_shield, CharData *victim, EAffFlag flag) {
	for (const auto &aff : victim->affected) {
		if (!aff) {
			continue;
		}
		const EAffect at = aff->affect_type;
		if (!affects::AffectFlagsByType(at).get(flag)) {
			continue;
		}
		if (affects::AffectShieldWeight(at) > 0 && static_cast<int>(at) != selected_shield) {
			continue;   // a shield acts only when it is the one chosen for this hit
		}
		return true;
	}
	return false;
}

// issue.damage-change: does the victim have any affect that grants TOTAL damage immunity (kAfFullAbsorb,
// e.g. the "magic cocoon" kGodsShield)? Unlike VictimAffectDeclares this reads the AFF_FLAGS bitset, not
// the affect structs, so it holds for EVERY holder -- cast (affect_total ORs the flag), worn item
// (weapon-affect sets the flag) and bare-flag NPC (vendors/renters) alike -- without needing a struct.
static bool VictimFullyAbsorbs(CharData *victim) {
	for (const EAffect at : affects::FullAbsorbAffects()) {
		if (AFF_FLAGGED(victim, at)) {
			return true;
		}
	}
	return false;
}

void Damage::SendCritHitMsg(CharData *ch, CharData *victim) {
	// issue.damage-change: the ice-shield "sank into the icy veil" crit flavor now lives in the ice
	// crit-absorb <damage_change>'s kTransformCrit* sheaf message (shown on the 94% absorb). This is just
	// the plain crit line for a crit that lands.
	SendMsgToChar(fmt::format("&G&qВаше меткое попадание тяжело ранило {}.&Q&n\r\n",
							  sight::PersonName(victim, ch, 3)), ch);

	SendMsgToChar(fmt::format("&r&qМеткое попадание {} тяжело ранило вас.&Q&n\r\n",
							  sight::PersonName(ch, victim, 1)), victim);
	// Закомментил чтобы не спамило, сделать потом в виде режима
	//act("Меткое попадание $N1 заставило $n3 пошатнуться.", true, victim, nullptr, ch, TO_NOTVICT);
}

static const std::string kNoDamageMessage;

bool SendDamageMessages(CharData *ch, CharData *victim, const std::string &to_char,
						const std::string &to_vict, const std::string &to_room, int flags) {
	if (!to_char.empty()) {
		act(to_char.c_str(), false, ch, nullptr, victim, kToChar | flags, "", msdp::Category::kCombat);
	}
	if (!to_vict.empty()) {
		act(to_vict.c_str(), false, ch, nullptr, victim, kToVict | flags, "", msdp::Category::kCombat);
	}
	if (!to_room.empty()) {
		act(to_room.c_str(), true, ch, nullptr, victim, kToNotVict | kToArenaListen | flags, "", msdp::Category::kCombat);
	}
	return !to_char.empty() || !to_vict.empty() || !to_room.empty();
}

// issue.damage-change: apply the victim's data-driven incoming-damage modifiers. Each kWardDamage
// <damage_change> whose <conditions> match this Damage (type/element/flags) rolls its prob, then scales
// `dam` by the variation and edits `flags`. Replaces the hardcoded per-affect blocks (kSanctuary,
// kPrismaticAura, ... as they migrate); applied in affect-list order. -1 masks mean "any".
void Damage::ApplyAffectDamageChanges(CharData *ch, CharData *victim, bool late_stage) {
	if (dam <= 0 || !victim || victim->affected.empty()) {
		return;
	}
	// issue #3971: один аффект -- одно ослабление удара, сколько бы экземпляров его ни висело.
	// Освящение от двух вещей -- это по-прежнему одно освящение: до этой проверки его 50%
	// применялись дважды, и из 100 физического урона доходило 23 вместо 49.
	BitsetFlags<EAffect> warded;
	for (const auto &aff : victim->affected) {
		// Аффект без типа (kUndefined) -- голая прибавка, например от поднятия мертвых или dgaffect:
		// действий и веса щита у него нет. Нумерация флагов 1-based, и обращение к множеству по
		// kUndefined уходит за его емкость: сам бит отбрасывается, а в лог раз за запуск шла ложная
		// тревога "BitsetFlags<7EAffect>: flag index 18446744073709551615 exceeds capacity".
		if (!aff || aff->affect_type == EAffect::kUndefined) {
			continue;
		}
		// issue.damage-change: a shield affect acts only when it is the one chosen for this hit.
		if (const int sw = affects::AffectShieldWeight(aff->affect_type);
			sw > 0 && static_cast<int>(aff->affect_type) != selected_shield_) {
			continue;
		}
		if (warded.get(aff->affect_type)) {
			continue;
		}
		warded.set(aff->affect_type);
		ApplyAffectDamageChangesOf(ch, victim, aff->affect_type, late_stage, kAllDamageChanges);
	}
	// Флаг без узла аффекта -- например, мигание от способности "Увертливость" (feats.xml, affect="kBlink"):
	// узла в victim->affected у него нет, но сила эффекта лежит в apply носителя. Такой флаг дает только
	// изменения с chance= (сила -- значение apply), а не с фиксированным prob: у тех сила -- сам узел.
	for (const EAffect at : affects::AffectsWithWardDamageChance()) {
		if (!warded.get(at) && AFF_FLAGGED(victim, at)) {
			warded.set(at);
			ApplyAffectDamageChangesOf(ch, victim, at, late_stage, kChanceDamageChangesOnly);
		}
	}
}

namespace {

// Значение apply носителя, которое задает шанс <damage_change chance=>: сила эффекта.
int DamageChangeChanceStat(const CharData *victim, EApply ap) {
	switch (ap) {
		case EApply::kSpelledBlinkPhys: return victim->add_abils.percent_spell_blink_phys;
		case EApply::kSpelledBlinkMag:  return victim->add_abils.percent_spell_blink_mag;
		default:                        return 0;
	}
}

} // namespace

void Damage::ApplyAffectDamageChangesOf(CharData *ch, CharData *victim, EAffect at, bool late_stage,
										EDamageChangeSet which) {
	for (const auto &action : affects::AffectActions(at).list()) {
		if (!action.GetTrigger().test(talents_actions::EActionTrigger::kWardDamage)) {
			continue;
		}
		const auto &dc = action.GetDamageChange();
		if (!dc.present) {
			continue;
		}
		if (which == kChanceDamageChangesOnly && dc.chance == EApply::kNone) {
			continue;
		}
		// stage="late" modifiers (shield reductions) run at a separate, later hook so a hardcoded
		// reflect still reads the pre-reduction damage; the default (early) hook handles the rest.
		if (dc.late != late_stage) {
			continue;
		}
		if (dam <= 0) {
			return;
		}
		if (dc.type_mask && !(dc.type_mask & (1u << static_cast<unsigned>(dmg_type)))) {
			continue;
		}
		if (dc.element_mask && !(dc.element_mask & (1u << static_cast<unsigned>(element)))) {
			continue;
		}
		const unsigned long long f = flags.to_ullong();   // re-read: a prior change may have edited flags
		if ((f & dc.flags_present) != dc.flags_present || (f & dc.flags_missing) != 0) {
			continue;
		}
		if (dc.chance != EApply::kNone) {
			if (number(1, 100) > DamageChangeChanceStat(victim, dc.chance)) {
				continue;
			}
		} else if (dc.prob < 100 && number(1, 100) > dc.prob) {
			continue;
		}
		if (dc.var_factor != 0) {
			const int pct = (dc.var_min == dc.var_max) ? dc.var_min : number(dc.var_min, dc.var_max);
			dam = dam * (100 + dc.var_factor * pct) / 100;
			if (dam < 0) {
				dam = 0;
			}
		}
		for (int i = 0; i < fight::kHitFlagsNum; ++i) {
			if (dc.flags_add & (1ULL << i)) {
				flags.set(i);
			}
			if (dc.flags_remove & (1ULL << i)) {
				flags.reset(i);
			}
		}
		// The modification applied: show the affect's own transform flavor (e.g. "the shield softened
		// the blow"). The bearer is `victim` ($N); the attacker is `ch` ($n). Optional -- empty = silent.
		if (ch && dc.msg_variant != 2) {
			using EAMT = affects::EAffectMsgType;
			const EAMT sc = (dc.msg_variant == 1) ? EAMT::kTransformCritToChar : EAMT::kTransformToChar;
			const EAMT sv = (dc.msg_variant == 1) ? EAMT::kTransformCritToVict : EAMT::kTransformToVict;
			const EAMT sr = (dc.msg_variant == 1) ? EAMT::kTransformCritToRoom : EAMT::kTransformToRoom;
			const int brief = (dc.msg_variant == 3) ? 0 : kToNoBriefShields;
			const std::string &mc = affects::AffectMsgRaw(at, sc);
			const std::string &mv = affects::AffectMsgRaw(at, sv);
			const std::string &mr = affects::AffectMsgRaw(at, sr);
			SendDamageMessages(ch, victim, mc, mv, mr, brief);
		}
	}
}

void Damage::ApplyResourceAbsorbs(CharData *ch, CharData *victim) {
	if (dam <= 0 || !victim || victim->affected.empty()) {
		return;
	}
	using talents_actions::EAction;
	using talents_actions::EActionTrigger;
	// One affect -- one absorb, however many instances of it hang on the bearer (as for damage changes).
	BitsetFlags<EAffect> seen;
	for (const auto &aff : victim->affected) {
		if (!aff || aff->affect_type == EAffect::kUndefined || seen.get(aff->affect_type)) {
			continue;
		}
		const EAffect at = aff->affect_type;
		seen.set(at);
		const auto &own = affects::AffectActions(at).list();
		const bool has_absorb = std::any_of(own.begin(), own.end(), [](const talents_actions::Action &a) {
			return a.GetTrigger().test(EActionTrigger::kWardDamage) && a.Contains(EAction::kResourceAbsorb);
		});
		if (!has_absorb) {
			continue;
		}
		for (const auto &action : PatchedAffectActions(victim, at, EActionTrigger::kWardDamage)) {
			if (dam <= 0) {
				return;
			}
			if (!action.Contains(EAction::kResourceAbsorb)) {
				continue;
			}
			const auto &absorb = action.GetResourceAbsorb();
			if (!ability_resources::HasResource(victim, absorb.resource)) {
				continue;   // nothing to pay with: the veil absorbs nothing
			}
			const auto split = talents_actions::SplitResourceAbsorb(dam, absorb.share, absorb.cost,
					ability_resources::GetResource(victim, absorb.resource));
			if (split.absorbed <= 0) {
				continue;
			}
			ability_resources::ChangeResource(victim, absorb.resource, -split.spent);
			SendToTC(victim, false, true, false,
					 "&CПоглощение ресурсом %s: %d урона из %d оплачено %d.&n\r\n",
					 NAME_BY_ITEM<EResource>(absorb.resource).c_str(), split.absorbed, dam, split.spent);
			dam -= split.absorbed;
			// The affect's transform flavor (e.g. "the veil swallowed part of the blow"). Optional.
			using EAMT = affects::EAffectMsgType;
			const std::string &mc = affects::AffectMsgRaw(at, EAMT::kTransformToChar);
			const std::string &mv = affects::AffectMsgRaw(at, EAMT::kTransformToVict);
			const std::string &mr = affects::AffectMsgRaw(at, EAMT::kTransformToRoom);
			if (ch == victim) {
				// Self-inflicted: only the bearer's own line, addressed to them.
				SendDamageMessages(victim, victim, mv, kNoDamageMessage, kNoDamageMessage, kToNoBriefShields);
			} else {
				SendDamageMessages(ch, victim, mc, mv, mr, kToNoBriefShields);
			}
		}
	}
}

void Damage::ApplyRetaliations(CharData *ch, CharData *victim) {
	if (dam <= 0 || !ch || !victim || victim->affected.empty()) {
		return;
	}
	// A reflected hit must never itself retaliate, or two thorns-bearers would bounce forever.
	if (flags[fight::kMagicReflect]) {
		return;
	}
	// issue #3971: ответный удар тоже один на аффект, а не по экземпляру.
	BitsetFlags<EAffect> retaliated;
	for (const auto &aff : victim->affected) {
		// Аффект без типа ответного удара не дает (см. ApplyAffectDamageChanges).
		if (!aff || aff->affect_type == EAffect::kUndefined) {
			continue;
		}
		// issue.damage-change: a shield affect retaliates only when it is the one chosen for this hit.
		if (const int sw = affects::AffectShieldWeight(aff->affect_type);
			sw > 0 && static_cast<int>(aff->affect_type) != selected_shield_) {
			continue;
		}
		if (retaliated.get(aff->affect_type)) {
			continue;
		}
		retaliated.set(aff->affect_type);
		for (const auto &action : affects::AffectActions(aff->affect_type).list()) {
			if (!action.GetTrigger().test(talents_actions::EActionTrigger::kWardDamage)) {
				continue;
			}
			const auto &rt = action.GetRetaliation();
			if (!rt.present) {
				continue;
			}
			if (rt.type_mask && !(rt.type_mask & (1u << static_cast<unsigned>(dmg_type)))) {
				continue;
			}
			if (rt.element_mask && !(rt.element_mask & (1u << static_cast<unsigned>(element)))) {
				continue;
			}
			const unsigned long long f = flags.to_ullong();
			if ((f & rt.flags_present) != rt.flags_present || (f & rt.flags_missing) != 0) {
				continue;
			}
			if (rt.prob < 100 && number(1, 100) > rt.prob) {
				continue;
			}
			// Percent of the PRE-reduction damage, plus the bearer's (victim's) NPC/boss bonuses.
			int pct = (rt.pct_min == rt.pct_max) ? rt.pct_min : number(rt.pct_min, rt.pct_max);
			if (victim->IsNpc() && !IsCharmice(victim)) {
				pct += rt.npc_bonus;
				if (victim->get_role(RoleBit(EMobClass::kBoss))) {
					pct += rt.boss_bonus;
				}
			}
			const int amount = dam * pct / 100;
			if (amount > 0) {
				ReflectHit hit;
				hit.amount = amount;
				hit.type = static_cast<fight::DmgType>((rt.dmg_type >= 0) ? rt.dmg_type : dmg_type);
				hit.element = (rt.element >= 0) ? static_cast<EElement>(rt.element) : element;
				hit.ward = static_cast<int>(aff->affect_type);   // so DealReflectPool can show this ward's own flavor
				hit.passive = rt.passive;          // a magic mirror reflects even while stunned/downed
				reflect_pool_.push_back(hit);
			}
			// Flag edits (e.g. the kDrawBriefMagMirror HUD glyph) apply whenever the ward reacts.
			for (int i = 0; i < fight::kHitFlagsNum; ++i) {
				if (rt.flags_add & (1ULL << i)) {
					flags.set(i);
				}
				if (rt.flags_remove & (1ULL << i)) {
					flags.reset(i);
				}
			}
		}
	}
}

// Deals the pool's passive (`passive` = true) or active hits and drops them from the pool. Passive ones
// (the magic mirror) are dealt right after ApplyRetaliations, before the incoming hit is applied: a hit
// that kills the bearer is still reflected, as the mirror did before 2026-07 (CalcMagisShieldsDmgAbsoption).
// Active ones (fire/ice thorns) are dealt at the end, only if the bearer survived.
void Damage::DealReflectPool(CharData *ch, CharData *victim, bool passive) {
	if (reflect_pool_.empty() || victim->in_room == kNowhere) {
		return;
	}
	// Active retaliation (physical thorns) needs the bearer up and engaged; a PASSIVE reflect -- a magic
	// mirror, a property of the affect rather than a combat action -- fires regardless of stance/combat.
	const bool can_act = victim->GetEnemy() && victim->GetPosition() > EPosition::kStun;
	for (const auto &hit : reflect_pool_) {
		if (hit.passive != passive || hit.amount <= 0 || (!hit.passive && !can_act)) {
			continue;
		}
		// Narrate with the WARD's own flavor (e.g. the magic mirror's "reflected your magic!"), not the
		// incoming attack's generic combat line. ch = attacker ($n), victim = ward bearer ($N) -- the same
		// orientation the kWardTo* strings are written for (cf. EmitWardMsgs in magic.cpp).
		bool narrated = false;
		if (hit.ward >= 0) {
			using EAMT = affects::EAffectMsgType;
			const EAffect w = static_cast<EAffect>(hit.ward);
			const std::string &mc = affects::AffectMsgRaw(w, EAMT::kWardToChar);
			const std::string &mv = affects::AffectMsgRaw(w, EAMT::kWardToVict);
			const std::string &mr = affects::AffectMsgRaw(w, EAMT::kWardToRoom);
			// kToNoBriefShields: in brief magic-shields mode the shield collapses to a "(*)" on the triggering
			// hit, so suppress the full ward line for those players (narrated stays true, so the generic combat
			// line is still suppressed -- a brief-mode player sees only the "(*)", not the full text nor a hit).
			// Самоурон не попадает в очередь отражений. У удара всегда есть отдельный получатель.
			narrated = SendDamageMessages(ch, victim, mc, mv, mr, kToNoBriefShields);
		}
		// The reflect still deals its damage (the attacker's own defenses transform it); when the ward
		// narrated above, suppress the reflected Damage's generic combat/severity line -- a mirror reflect
		// shouldn't read as an ordinary "hit". (The reflected damage itself is still credited to spell_id.)
		Damage dmg(SpellDmg(spell_id), hit.amount, hit.type);
		dmg.element = hit.element;
		dmg.flags.set(fight::kNoFleeDmg);
		dmg.flags.set(fight::kMagicReflect);
		dmg.no_generic_msg_ = narrated;
		dmg.Process(victim, ch);
	}
	std::erase_if(reflect_pool_, [passive](const ReflectHit &hit) { return hit.passive == passive; });
}

// issue.dot-death-exp: choose who to credit for a SELF-inflicted death (a DoT/poison affect tick, or
// suffering) among the victim's room occupants `people`. A DoT/poison author is identified by UID (the
// affect's stored caster_id) -- never a live pointer -- so a DoT whose author has ALREADY DIED finds no
// live match and returns nullptr: nobody is credited and nothing stale is dereferenced. author_uid == 0
// (self-inflicted with no author, e.g. eating poisoned food) or == the victim's own uid also yields
// nullptr. Extracted from ProcessDeath so the attribution is unit-testable (tests/dot.death.credit.cpp).
CharData *SelectSelfInflictedKiller(const std::list<CharData *> &people, const CharData *victim,
								   long author_uid, fight::EDamageSource damage_source) {
	if (author_uid != 0 && author_uid != victim->get_uid()) {
		for (const auto author : people) {
			if (author != victim && author->get_uid() == author_uid) {
				return author;
			}
		}
		return nullptr;   // the author is gone (their DoT outlived them) -- credit nobody, do not deref
	}
	if (damage_source == fight::EDamageSource::kSuffering) {
		CharData *attacker = nullptr;
		for (const auto a : people) {
			if (a->GetEnemy() == victim) {
				attacker = a;
			}
		}
		return attacker;
	}
	return nullptr;
}

void Damage::ProcessDeath(CharData *ch, CharData *victim) const {
	CharData *killer = nullptr;

	if (victim->IsNpc() || victim->desc) {
		if (victim == ch && victim->in_room != kNowhere) {
			// Урон сам себе (тик повреждающего аффекта и т.п.): убийство засчитывается "автору"
			// урона (author_uid -- обычно caster_id аффекта), если он рядом. Нет автора (0) или
			// автор сам victim -- не засчитывается. Любой будущий повреждающий аффект просто
			// выставляет author_uid, отдельная ветка тут не нужна.
			killer = SelectSelfInflictedKiller(world[victim->in_room]->people, victim,
											   author_uid, damage_source);
		}

		if (ch != victim) {
			killer = ch;
		}
	}
	if (killer) {
		if (AFF_FLAGGED(killer, EAffect::kGroup)) {
			// т.к. помечен флагом AFF_GROUP - точно PC
			experience::group_gain(killer, victim);
		} else if ((killer->IsFlagged(EMobFlag::kCompanion))
			&& killer->has_master())
			// killer - зачармленный NPC с хозяином
		{
			// по логике надо бы сделать, что если хозяина нет в клетке, но
			// кто-то из группы хозяина в клетке, то опыт накинуть согруппам,
			// которые рядом с убившим моба чармисом.
			if (AFF_FLAGGED(killer->get_master(), EAffect::kGroup)
				&& killer->in_room == killer->get_master()->in_room) {
				// Хозяин - PC в группе => опыт группе
				experience::group_gain(killer->get_master(), victim);
			} else if (killer->in_room == killer->get_master()->in_room) {
				experience::perform_group_gain(killer->get_master(), victim, 1, 100);
			}
			// else
			// А хозяина то рядом не оказалось, все чармису - убрано
			// нефиг абьюзить чарм  group::perform_group_gain( killer, victim, 1, 100 );
		} else {
			// Просто NPC или PC сам по себе
			experience::perform_group_gain(killer, victim, 1, 100);
		}
	}

	// в сислог иммам идут только смерти в пк (без арен)
	// в файл пишутся все смерти чаров
	// если чар убит палачем то тоже не спамим
	if (!victim->IsNpc() && !(killer && killer->IsFlagged(EPrf::kExecutor))) {
		UpdatePkLogs(ch, victim);

		for (const auto &ch_vict : world[ch->in_room]->people) {
			//Мобы все кто присутствовал при смерти игрока забывают
			if (privilege::IsImmortal(ch_vict))
				continue;
			if (!HERE(ch_vict))
				continue;
			if (!ch_vict->IsNpc())
				continue;
			if (ch_vict->IsFlagged(EMobFlag::kMemory)) {
				mob_ai::mobForget(ch_vict, victim);
			}
		}

	}

	// issue.character-affect-triggers: kKill trigger -- the killer just dealt the fatal damage. Fire
	// their affects' kKill actions while the victim is still a valid (dead, unpurged) pointer, before
	// die() below turns it into a corpse. Gates: (1) a real character is credited (killer != nullptr;
	// killer != victim is already guaranteed by the resolution above); (2) killer and victim are in the
	// SAME room -- an indirect DoT/spell kill only counts if its credited author is still here; (3) the
	// damage is not server/script-dealt (kTriggerDeath = DG m/w/o-damage -- "the server hit them, not a
	// character"). Recursion (an on-kill effect that itself deals damage) is bounded by the shared
	// trigger-action depth guard inside RunRoomCycledAction. The event exposes the victim as `actor` for
	// reads only -- do NOT cast on it (it is dead); the corpse guards in the cast pipeline log+bail if so.
	if (killer && killer->in_room == victim->in_room
			&& damage_source != fight::EDamageSource::kTriggerDeath) {
		EventContext kill_event;
		kill_event.trigger = talents_actions::EActionTrigger::kKill;
		kill_event.amount = dam;
		kill_event.weapon = wielded;
		kill_event.skill = skill_id;
		kill_event.actor = victim;
		RunCharEventTriggers(killer, kill_event);
		// A kill-trigger side effect (e.g. an explosion) may have purged one of the parties.
		if (victim->purged()) {
			return;   // the death was already fully processed by a nested ProcessDeath/die path
		}
		if (killer->purged()) {
			killer = nullptr;   // fall back to the original attacker for die() below
		}
	}

	if (killer) {
		ch = killer;
	}
	die(victim, ch);
}

/**
 * Разный инит щитов у мобов и чаров.
 * У мобов работают все 3 щита, у чаров только 1 рандомный на текущий удар.
 */
void Damage::SelectMagicShield(CharData *victim) {
	// issue.damage-change: a character may wear several elemental shields, but a given hit passes through
	// exactly ONE, chosen weighted-random by each shield's AffectShieldWeight (roulette-wheel). This
	// unifies PCs and NPCs (both: all shields active, one applies per hit) and is decided up-front so
	// BOTH the retaliation pass and the reduction pass gate on the same choice. The pool is every shield
	// the victim has, independent of the hit -- so e.g. a crit is absorbed only when ice is the pick.
	// issue #3971: вес щита -- свойство самого щита, а не каждого его экземпляра. Один и тот же
	// щит от вещи и накастованный поверх удваивал бы свою долю в рулетке и вытеснял остальные,
	// поэтому каждый тип попадает в колесо однажды.
	BitsetFlags<EAffect> counted;
	int total = 0;
	for (const auto &aff : victim->affected) {
		// Аффект без типа щитом не бывает (см. ApplyAffectDamageChanges).
		if (!aff || aff->affect_type == EAffect::kUndefined || counted.get(aff->affect_type)) {
			continue;
		}
		const int w = affects::AffectShieldWeight(aff->affect_type);
		if (w <= 0) {
			continue;
		}
		counted.set(aff->affect_type);
		total += w;
	}
	if (total <= 0) {
		return;   // no shields -> selected_shield_ stays -1
	}
	int roll = number(1, total);
	int acc = 0;
	BitsetFlags<EAffect> spun;
	for (const auto &aff : victim->affected) {
		if (!aff || aff->affect_type == EAffect::kUndefined || spun.get(aff->affect_type)) {
			continue;
		}
		const int w = affects::AffectShieldWeight(aff->affect_type);
		if (w <= 0) {
			continue;
		}
		spun.set(aff->affect_type);
		acc += w;
		if (acc >= roll) {
			selected_shield_ = static_cast<int>(aff->affect_type);
			break;
		}
	}
}

void Damage::PerformPostInit(CharData *ch, CharData *victim) {
	if (ch_start_pos == EPosition::kUndefined) {
		ch_start_pos = ch->GetPosition();
	}

	if (victim_start_pos == EPosition::kUndefined) {
		victim_start_pos = victim->GetPosition();
	}

	SelectMagicShield(victim);

	// issue.damage-change: expose the precise-style (точный стиль) crit as a hit-flag so the ice-shield
	// crit-absorb <damage_change> can gate on it -- a punctual crit (dam_critic>0) pierces the ice shield.
	if (dam_critic > 0) {
		flags.set(fight::kPunctualCrit);
	}
}

// обработка щитов, зб, поглощения, сообщения для огн. щита НЕ ЗДЕСЬ
// возвращает сделанный дамаг
int Damage::Process(CharData *ch, CharData *victim) {
	utils::CAccumScope profile_scope(utils::ViolenceProfiler(), "damage");
	PerformPostInit(ch, victim);
	if (victim->in_room == kNowhere || ch->in_room == kNowhere || ch->in_room != victim->in_room) {
		log("SYSERR: Attempt to damage '%s' in room kNowhere by '%s'.",
			GET_NAME(victim), GET_NAME(ch));
		debug::backtrace(runtime_config.logs(SYSLOG).handle());
		return 0;
	}
	if (victim->purged()) { //будем мониторить коредамп
		log("SYSERR: Attempt to damage purged char/mob '%s' in room #%d by '%s'.",
			GET_NAME(victim), GET_ROOM_VNUM(victim->in_room), GET_NAME(ch));
		debug::backtrace(runtime_config.logs(SYSLOG).handle());
		return 0;
	}
	if (!check_valid_chars(ch, victim, __FILE__, __LINE__)) {
		log("SYSERR: Attempt to damage purged char/mob ch or vict");
		debug::backtrace(runtime_config.logs(SYSLOG).handle());
		return 0;
	}
	if (victim->GetPosition() <= EPosition::kDead) {
		log("SYSERR: Attempt to damage corpse '%s' in room #%d by '%s'.",
			GET_NAME(victim), GET_ROOM_VNUM(victim->in_room), GET_NAME(ch));
		debug::backtrace(runtime_config.logs(SYSLOG).handle());
		die(victim, nullptr);
		return 0;
	}
	if ((ch->IsNpc() && ch->IsFlagged(EMobFlag::kNoFight))
		|| (victim->IsNpc() && victim->IsFlagged(EMobFlag::kNoFight))) {
		return 0;
	}
	// Начало боя с мобом: триггер kMobStartFight срабатывает не только когда моб нападает сам
	// (mobact), но и когда нападают на него. return 0 в триггере -- боя нет и удар не прошел.
	if (victim != ch && victim->IsNpc() && victim->GetEnemy() == nullptr) {
		if (!start_fight_mtrigger(victim, ch) || ch->purged() || victim->purged()) {
			return 0;
		}
	}
	if (dam > 0) {
		if (privilege::IsGod(victim)) {
			dam = 0;
		} else if (privilege::IsImmortal(victim) || GET_GOD_FLAG(victim, EGf::kGodsLike)) {
			dam /= 4;
		} else if (GET_GOD_FLAG(victim, EGf::kGodscurse)) {
			dam *= 2;
		}
	}

	mob_ai::update_mob_memory(ch, victim);

	// If you attack a pet, it hates your guts
	if (!group::same_group(ch, victim)) {
		check_agro_follower(ch, victim);
	}
	if (victim != ch) {
		if (ch->GetPosition() > EPosition::kStun && (ch->GetEnemy() == nullptr)) {
			if (!pk_agro_action(ch, victim)) {
				return 0;
			}
			SetFighting(ch, victim);
			npc_groupbattle(ch);
		}
		// Start the victim fighting the attacker
		if (victim->GetPosition() > EPosition::kDead && (victim->GetEnemy() == nullptr)) {
			SetFighting(victim, ch);
			npc_groupbattle(victim);
		}

		// лошадь сбрасывает седока при уроне
		if (mount::IsOnHorse(ch) && mount::GetHorse(ch) == victim) {
			mount::DropFromHorse(victim);
		} else if (mount::IsOnHorse(victim) && mount::GetHorse(victim) == ch) {
			mount::DropFromHorse(ch);
		}
	}
	sight::Appear(ch);
	sight::Appear(victim);

	if (dam < 0 || ch->in_room == kNowhere || victim->in_room == kNowhere || ch->in_room != victim->in_room) {
		return 0;
	}

	if (ch->GetPosition() <= EPosition::kIncap) {
		return 0;
	}

	int absorbed = 0;
	if (dam >= 2) {
		// issue.damage-change: data-driven incoming-damage modifiers (kWardDamage <damage_change>).
		// kSanctuary and kPrismaticAura are now affect data (their hardcoded phys/magic scaling lived
		// right here and was removed); kHold and the shields' reduction migrate in later phases.
		const int before = dam;
		ApplyAffectDamageChanges(ch, victim, /*late_stage=*/false);
		absorbed += std::max(0, before - dam);

		if (victim->IsNpc() && Bonus::is_bonus_active(Bonus::EBonusType::BONUS_DAMAGE)) {
			dam *= Bonus::get_mult_bonus();
		}
	}
	//учет резистов для магического урона
	if (dmg_type == fight::kMagicDmg) {
		const int before = dam;
		if (spell_id > ESpell::kUndefined) {
			dam = ApplyResist(victim, GetResistType(spell_id), dam);
		} else {
			dam = ApplyResist(victim, GetResisTypeWithElement(element), dam);
		};
		absorbed += std::max(0, before - dam);
	};

	// учет положения атакующего и жертвы
	// Include a damage multiplier if victim isn't ready to fight:
	// Position sitting  1.5 x normal
	// Position resting  2.0 x normal
	// Position sleeping 2.5 x normal
	// Position stunned  3.0 x normal
	// Position incap    3.5 x normal
	// Position mortally 4.0 x normal
	// Note, this is a hack because it depends on the particular
	// values of the POSITION_XXX constants.

	// физ дамага атакера из сидячего положения
	if (ch_start_pos < EPosition::kFight && dmg_type == fight::kPhysDmg) {
		dam -= dam * (EPosition::kFight - ch_start_pos) / 4;
	}

	// дамаг не увеличивается если:
	// на жертве есть воздушный щит
	// атака - каст моба (в mage_damage увеличение дамага от позиции было только у колдунов)
	if (victim_start_pos < EPosition::kFight
		&& !VictimAffectDeclares(selected_shield_, victim, kAfNoPositionBonus)
		&& !(dmg_type == fight::kMagicDmg
			&& ch->IsNpc())) {
		dam += dam * (EPosition::kFight - victim_start_pos) / 4;
	}

	// прочие множители

	// issue.damage-change: kHold's "held target takes more physical damage" migrated to a data-driven
	// <damage_change> (kWardDamage) on the affect -- applied at the ApplyAffectDamageChanges hook above.
	// Simplified to a flat x1.5 (the old NPC x1.5 / PC x1.25 split was dropped as a pointless distinction).

	if (!victim->IsNpc() && IsCharmice(ch)) {
		dam = dam * 8 / 10;
	}

	if (GET_PR(victim) && dmg_type == fight::kPhysDmg) {
		int ResultDam = dam - (dam * GET_PR(victim) / 100);
		SendToTC(ch, false, true, false,
					   "&CУчет поглощения урона: %d начислено, %d применено.&n\r\n", dam, ResultDam);
		SendToTC(victim, false, true, false,
						   "&CУчет поглощения урона: %d начислено, %d применено.&n\r\n", dam, ResultDam);
		absorbed += std::max(0, dam - std::max(0, ResultDam));
		dam = ResultDam;
	}
	if (!privilege::IsImmortal(ch) && VictimFullyAbsorbs(victim)) {
		combat_log::DamageDone(ch, victim, 0, absorbed + std::max(0, dam), false);
		if (skill_id == ESkill::kBash) {
			SendSkillMessages(dam, ch, victim, skill_id);
		}
		if (ch != victim) {
			act("Магический кокон полностью поглотил удар $N1.", false, victim, nullptr, ch, kToChar);
			act("Магический кокон вокруг $N1 полностью поглотил ваш удар.", false, ch, nullptr, victim, kToChar);
			act("Магический кокон вокруг $N1 полностью поглотил удар $n1.", true, ch, nullptr, victim, kToNotVict | kToArenaListen);
		} else {
			act("Магический кокон полностью поглотил повреждения.", false, ch, nullptr, nullptr, kToChar);
			act("Магический кокон вокруг $N1 полностью поглотил повреждения.", true, ch, nullptr, victim, kToNotVict | kToArenaListen);
		}
		return 0;
	}
	// щиты, броня, поглощение
	if (victim != ch) {
		// issue.damage-change: the elemental shields are fully data-driven now (kWardDamage
		// <retaliation>/<damage_change> on the shield affects). Retaliation reads the pre-reduction
		// damage; the late <damage_change> pass applies the one-per-hit reduction (kShieldApplied) and
		// the ice crit-absorb. CalcMagisShieldsDmgAbsoption is retired.
		ApplyRetaliations(ch, victim);
		DealReflectPool(ch, victim, /*passive=*/true);
		// The reflect itself never kills (capped at hit - 1), but a damage trigger on the attacker may purge
		// someone. A gone victim reads as dead (-1) to the caller, like a kill; a gone attacker -- 0.
		if (victim->purged()) {
			return -1;
		}
		if (ch->purged()) {
			return 0;
		}
		const int before = dam;
		ApplyAffectDamageChanges(ch, victim, /*late_stage=*/true);
		CalcArmorDmgAbsorption(victim);
		bool armor_full_absorb = CalcDmgAbsorption(ch, victim);
		// Бонус критического удара не должен скрывать уже поглощённый урон.
		absorbed += std::max(0, before - std::max(0, dam));
		if (flags[fight::kCritHit] && (GetRealLevel(victim) >= 5 || !ch->IsNpc())
			&& !VictimAffectDeclares(selected_shield_, victim, kAfNoCritBonus)) {
			dam = CritHitDamage(victim, dam);
		}
		// полное поглощение
		if (armor_full_absorb) {
			combat_log::DamageDone(ch, victim, 0, absorbed, false);
			return 0;
		}
	}

	// Защитная проверка: участники боя могли быть удалены в ходе обработки щитов/поглощения.
	if (!(ch && victim) || (ch->purged() || victim->purged())) {
		log("Death during incoming-damage shield/absorption stage");
		// Ушедшая жертва для вызывающего -- выбывшая, как при смерти.
		return (victim && victim->purged()) ? -1 : 0;
	}

	if (victim->IsFlagged(EMobFlag::kProtect)) {
		if (victim != ch) {
			act("$n находится под защитой Богов.", false, victim, nullptr, nullptr, kToRoom);
		}
		return 0;
	}
	// обратка от зеркал/огненного щита
	if (flags[fight::kMagicReflect]) {
		// ограничение для зеркал на 40% от макс хп кастера
		dam = std::min(dam, victim->get_max_hit() * 4 / 10);
		// чтобы не убивало обраткой
		dam = std::min(dam, victim->get_hit() - 1);
	}

	// issue.magus-veil: the very last reduction -- a resource (the magus mana pool) pays part of the hit.
	const int before_resources = dam;
	ApplyResourceAbsorbs(ch, victim);
	absorbed += before_resources - dam;

	dam = std::clamp(dam, 0, kMaxHits);
	if (dam >= 0) {
		// Триггер урона моба видит урон любого типа. is_skill: 0 -- магический, 1 -- физический,
		// 2 -- ядовитый, 3 -- чистый (odamage/mdamage/wdamage без типа), 4 -- неопределенный (ловушки).
		// name -- умение для физического урона, заклинание для остальных; если его нет (простой удар,
		// дыхание моба, урон из триггера), то пустая строка, а не "!undef!".
		const char *skill_name = (skill_id != ESkill::kUndefined) ? MUD::Skill(skill_id).GetName() : "";
		const char *spell_name = (spell_id > ESpell::kUndefined) ? MUD::Spell(spell_id).GetCName() : "";
		const char *dmg_name;
		int is_skill;
		switch (dmg_type) {
			case fight::kPhysDmg:
				is_skill = 1;
				dmg_name = *skill_name ? skill_name : spell_name;
				break;
			case fight::kMagicDmg:
				is_skill = 0;
				dmg_name = *spell_name ? spell_name : skill_name;
				break;
			case fight::kPoisonDmg:
				is_skill = 2;
				dmg_name = *spell_name ? spell_name : skill_name;
				break;
			case fight::kPureDmg:
				is_skill = 3;
				dmg_name = *spell_name ? spell_name : skill_name;
				break;
			default:
				is_skill = 4;
				dmg_name = *spell_name ? spell_name : skill_name;
				break;
		}
		utils::CAccumScope trigger_scope(utils::ViolenceProfiler(), "damage.trigger");
		if (!damage_mtrigger(ch, victim, dam, dmg_name, is_skill, wielded)) {
			return 0;
		}
	}
	if (!InTestZone(ch)) {
		experience::gain_battle_exp(ch, victim, dam);
	}

	// real_dam так же идет в обратку от огн.щита
	int real_dam = dam;
	int over_dam = 0;

	if (dam > victim->get_hit() + 11) {
		real_dam = victim->get_hit() + 11;
		over_dam = dam - real_dam;
	}
	// собственно нанесение дамага
	victim->set_hit(victim->get_hit() - dam);
	// Как в дметре, исключаем перебой по уже умирающей цели.
	combat_log::DamageDone(ch, victim, std::max(0, real_dam), absorbed, flags[fight::kCritHit]);
	// Точка инструментации для автономного симулятора баланса (issue #2967):
	// эмитим точные числа на каждый успешный удар. В проде список sink'ов
	// пуст -- HasAnyEventSink() возвращает false, ранний выход без построения
	// Event и без аллокаций.
	if (observability::HasAnyEventSink()) {
		observability::Event ev;
		ev.name = "damage";
		ev.ts_unix_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::system_clock::now().time_since_epoch()).count();
		ev.attrs["attacker_name"] = GET_NAME(ch) ? GET_NAME(ch) : "";
		ev.attrs["victim_name"] = GET_NAME(victim) ? GET_NAME(victim) : "";
		ev.attrs["dam"] = static_cast<std::int64_t>(dam);
		ev.attrs["real_dam"] = static_cast<std::int64_t>(real_dam);
		ev.attrs["over_dam"] = static_cast<std::int64_t>(over_dam);
		ev.attrs["victim_hp_after"] = static_cast<std::int64_t>(victim->get_hit());
		ev.attrs["dmg_type"] = static_cast<std::int64_t>(dmg_type);
		ev.attrs["crit"] = flags[fight::kCritHit];
		// spell_id/skill_id выставлены если урон пришёл из заклинания/умения
		// (kUndefined для обычной автоатаки). В виз позволяет отличить
		// melee от cast.
		ev.attrs["spell_id"] = static_cast<std::int64_t>(spell_id);
		ev.attrs["skill_id"] = static_cast<std::int64_t>(skill_id);
		// Чармис/поднятая нежить -- атаковал не сам PC, а его подчинённый.
		// Визуализатору это нужно, чтобы отделить вклад хозяина и слуг.
		ev.attrs["attacker_is_charmie"] = IsCharmice(ch);
		ev.attrs["attacker_master_name"] = 
			(IsCharmice(ch) && ch->has_master() && GET_NAME(ch->get_master()))
				? GET_NAME(ch->get_master()) : "";
		observability::EmitToAllSinks(ev);
	}
	SendToTC(victim, false, true, true, "&MПолучен урон = %d&n\r\n", dam);
	SendToTC(ch, false, true, true, "&MПрименен урон = %d&n\r\n", dam);
	if (dmg_type == fight::kPhysDmg && GET_GOD_FLAG(ch, EGf::kSkillTester) && skill_id != ESkill::kUndefined) {
		log("SKILLTEST:;%s;skill;%s;damage;%d;Luck;%s", GET_NAME(ch), MUD::Skill(skill_id).GetName(), dam, flags[fight::kCritLuck] ? "yes" : "no");
	}
	// issue.character-affect-triggers: the kVampirism HP-leech moved OUT of the damage pipeline to the
	// affect's data-driven kPostHit <points> heal (affects.xml). (SoulLink master-share dropped for now --
	// re-add as a second action / handler if needed.)
	// запись в дметр фактического и овер дамага
	DpsSystem::UpdateDpsStatistics(ch, real_dam, over_dam);
	// запись дамага в список атакеров
	if (victim->IsNpc()) {
		victim->mark_attacked(ch);
	}
	// попытка спасти жертву через ангела
	CheckTutelarSelfSacrfice(ch, victim);

	// обновление позиции после удара и ангела
	update_pos(victim);
	// если вдруг виктим сдох после этого, то произойдет креш, поэтому вставил тут проверочку
	if (!(ch && victim) || (ch->purged() || victim->purged())) {
		log("Error in fight_hit, function process()\r\n");
		// Ушедшая жертва для вызывающего -- выбывшая, как при смерти.
		return (victim && victim->purged()) ? -1 : 0;
	}
	// если у чара есть жатва жизни
	if (CanUseFeat(victim, EFeat::kHarvestOfLife)) {
		if (victim->GetPosition() == EPosition::kDead) {
			int souls = victim->get_souls();
			if (souls >= 10) {
				victim->set_hit(0 + souls * 10);
				update_pos(victim);
				SendMsgToChar("&GДуши спасли вас от смерти!&n\r\n", victim);
				victim->set_souls(0);
			}
		}
	}
	// сбивание надува черноков //
	if (spell_id != ESpell::kPoison && dam > 0 && !flags[fight::kMagicReflect]) {
		TryRemoveExtrahits(ch, victim);
	}

	if (dam && flags[fight::kCritHit] && !dam_critic && spell_id != ESpell::kPoison) {
		SendCritHitMsg(ch, victim);
	}

	// инит Damage::brief_shields_
	if (flags.test(fight::kDrawBriefFireShield)
		|| flags.test(fight::kDrawBriefAirShield)
		|| flags.test(fight::kDrawBriefIceShield)
		|| flags.test(fight::kDrawBriefMagMirror)) {
		char buf_[kMaxInputLength];
		snprintf(buf_, sizeof(buf_), "&n (%s%s%s%s)",
				 flags.test(fight::kDrawBriefFireShield) ? "&R*&n" : "",
				 flags.test(fight::kDrawBriefAirShield) ? "&C*&n" : "",
				 flags.test(fight::kDrawBriefIceShield) ? "&W*&n" : "",
				 flags.test(fight::kDrawBriefMagMirror) ? "&M*&n" : "");
		brief_shields_ = buf_;
	}
	// сообщения об ударах //
	utils::CAccumScope messages_scope(utils::ViolenceProfiler(), "damage.messages");
	// issue.character-affect-triggers: affect-owned damage flavor (a kDispell trap, a DoT) FULLY
	// replaces the generic combat message AND the char_dam_message severity line -- the affect speaks
	// for itself. $n = ch, $N = victim; a self-damage affect (ch == victim) uses only ToChar/ToRoom.
	if (!aff_msg_char_.empty() || !aff_msg_vict_.empty() || !aff_msg_room_.empty()) {
		SendDamageMessages(ch, victim, aff_msg_char_, ch == victim ? kNoDamageMessage : aff_msg_vict_, aff_msg_room_, 0);
	} else if (!no_generic_msg_) {
		if (MUD::Skills().IsValid(skill_id)) {
			SendSkillMessages(dam, ch, victim, skill_id, brief_shields_);
		} else if (spell_id > ESpell::kUndefined) {
			SendSkillMessages(dam, ch, victim, spell_id, brief_shields_);
		} else {
			// удар оружием/рукой или серверный урон - всё из контейнера сообщений
			// (для ударов оружием kFightHit* содержит плейсхолдер {intensity}, issue #3322)
			SendSkillMessages(dam, ch, victim, damage_source, brief_shields_);
		}
		/// Use SendMsgToChar -- act() doesn't send message if you are DEAD.
		char_dam_message(dam, ch, victim, flags[fight::kNoFleeDmg]);
	}
	messages_scope.Stop();

	// Триггер "удар оружием" (issue #4354): после строки удара, но до смерти -- на смертельном
	// ударе цель еще здесь.
	if (dmg_type == fight::kPhysDmg && dam > 0 && wielded && ch != victim && wielded->get_worn_by() == ch) {
		weapon_hit_otrigger(wielded, ch, victim, dam);
		if (victim->purged()) {
			return -1;
		}
		if (ch->purged()) {
			return 0;
		}
		// триггер мог поправить цели хиты
		update_pos(victim);
	}


	// Проверить, что жертва все еще тут. Может уже сбежала по трусости.
	// Думаю, простой проверки достаточно.
	// Примечание, если сбежал в FIRESHIELD,
	// то обратного повреждения по атакующему не будет
	if (ch->in_room != victim->in_room) {
		return dam;
	}

	// Stop someone from fighting if they're stunned or worse
	/*if ((victim->GetPosition() <= EPosition::kStun)
		&& (victim->GetEnemy() != NULL))
	{
		stop_fighting(victim, victim->GetPosition() <= EPosition::kDead);
	} */

	// жертва умирает //
	if (victim->GetPosition() == EPosition::kDead) {
		utils::CAccumScope death_scope(utils::ViolenceProfiler(), "damage.death");
		ProcessDeath(ch, victim);
		return -1;
	}
	// issue.damage-change: deal the accumulated data-driven thorns (fire/ice/glass retaliation) here, at
	// the post-pipeline point where fire's fs_damage used to be applied -- each as its own kMagicReflect-
	// capped bearer->attacker hit, so the attacker's own defenses transform it.
	DealReflectPool(ch, victim, /*passive=*/false);
	return dam;
}

// * При надуве выше х 1.5 в пк есть 1% того, что весь надув слетит одним ударом.
void TryRemoveExtrahits(CharData *ch, CharData *victim) {
	if (((!ch->IsNpc() && ch != victim)
		|| (ch->has_master()
			&& !ch->get_master()->IsNpc()
			&& ch->get_master() != victim))
		&& !victim->IsNpc()
		&& victim->GetPosition() != EPosition::kDead
		&& victim->get_hit() > victim->get_real_max_hit() * 1.5
		&& number(1, 100) == 5)// пусть будет 5, а то 1 по субъективным ощущениям выпадает как-то часто
	{
		victim->set_hit(victim->get_real_max_hit());
		SendMsgToChar(victim, "%s'Будь%s тощ%s аки прежде' - мелькнула чужая мысль в вашей голове.%s\r\n",
					  kColorWht, grammar::PluralVerbEnding(IsPoly(victim)), grammar::InstrEnding((victim)->get_sex()), kColorNrm);
		act("Вы прервали золотистую нить, питающую $N3 жизнью.", false, ch, nullptr, victim, kToChar);
		act("$n прервал$g золотистую нить, питающую $N3 жизнью.", false, ch, nullptr, victim, kToNotVict | kToArenaListen);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
