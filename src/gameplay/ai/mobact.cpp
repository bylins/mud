/* ************************************************************************
*   File: mobact.cpp                                    Part of Bylins    *
*  Usage: Functions for generating intelligent (?) behavior in mobiles    *
*                                                                         *
*  All rights reserved.  See license.doc for complete information.        *
*                                                                         *
*  Copyright (C) 1993, 94 by the Trustees of the Johns Hopkins University *
*  CircleMUD is based on DikuMUD, Copyright (C) 1990, 1991.               *
* 									  *
*  $Author$                                                        *
*  $Date$                                           *
*  $Revision$                                                      *
************************************************************************ */
#include "mobact.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/follow.h"
#include "gameplay/mechanics/mount.h"
#include "gameplay/ai/spec_procs.h"
#include "utils/utils_time.h"

#include "gameplay/skills/backstab.h"
#include "gameplay/skills/bash.h"
#include "gameplay/skills/strangle.h"
#include "gameplay/skills/chopoff.h"
#include "gameplay/skills/disarm.h"
#include "gameplay/skills/overhelm.h"
#include "gameplay/skills/throw.h"
#include "gameplay/skills/mighthit.h"
#include "gameplay/skills/protect.h"
#include "gameplay/skills/track.h"
#include "gameplay/skills/kick.h"

#include "gameplay/abilities/abilities_rollsystem.h"
#include "gameplay/fight/group_formation.h"
#include "engine/core/target_resolver.h"
#include "engine/core/comm.h"
#include "engine/observability/helpers.h"
#include "engine/observability/metrics.h"
#include "utils/tracing/trace_manager.h"
#include "engine/core/char_movement.h"
#include "engine/db/world_characters.h"
#include "engine/db/world_objects.h"
#include "engine/core/char_equip_flags.h"
#include "engine/core/obj_handler.h"
#include "engine/entities/char_data.h"
#include "gameplay/affects/room_affects.h"  // room_affects::ERoomAffect
#include "gameplay/abilities/timed_abilities.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/magic/magic.h"
#include "gameplay/mechanics/city_guards.h"
#include "gameplay/fight/pk.h"
#include "utils/random.h"
#include "gameplay/clans/house.h"
#include "gameplay/fight/common.h"
#include "gameplay/fight/fight.h"
#include "gameplay/fight/fight_hit.h"
#include "gameplay/ai/mob_memory.h"
#include "gameplay/mechanics/weather.h"
#include "gameplay/classes/pc_classes.h"
#include "gameplay/classes/classes_constants.h"
#include "gameplay/mechanics/mob_races.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/illumination.h"
#include "gameplay/mechanics/hide.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/fight/fight_stuff.h"

#include <algorithm>
#include <vector>

// external structs
int npc_scavenge(CharData *ch);
int npc_loot(CharData *ch);
int npc_move(CharData *ch, int dir, int need_specials_check);
void npc_wield(CharData *ch);
void npc_armor(CharData *ch);
void npc_group(CharData *ch);
void npc_groupbattle(CharData *ch);
int npc_walk(CharData *ch);
int npc_steal(CharData *ch);
void npc_light(CharData *ch);
extern void SetWait(CharData *ch, int waittime, int victim_in_room);
void DropObjOnZoneReset(CharData *ch, ObjData *obj, bool inv, bool zone_reset);


namespace mob_ai {

const short kStupidMob{10};
const short kMiddleAi{30};
const short kHighAi{40};
const short kCharacterHpForMobPriorityAttack{100};
// Насколько далеко помощник слышит драку. Обычный -- соседняя клетка, с флагом
// kGreatHelper ("помогает издали") -- три ближайших.
const int kHelperRange{1};
const int kGreatHelperRange{3};

// Через сколько пульсов помощник с пометкой "иду на помощь" делает шаг. Считать надо
// кратно десяти: mobile_activity зарегистрирована в хербите с модулем 10, то есть зовется
// раз в 10 пульсов, а пульс -- 40 мс. Отсюда 10 -> 0,4 с на клетку, 20 -> 0,8 с,
// 30 -> 1,2 с. Ровно секунда не выражается: 25 пульсов не кратно десяти, поэтому берем
// ближайшее в сторону "успеет" -- 0,8 с на клетку, три клетки за 2,4 секунды.
const int kHelpStepPulses{20};

// Сколько времени и клеток ушло на поиск драки за весь обход character_list. Счетчики
// сбрасываются в начале mobile_activity и печатаются в ее же итоговый лог.
double helper_search_time = 0.0;
int helper_search_calls = 0;
int helper_search_rooms = 0;

struct Target {
    CharData* ch;
    int weight; 
};

// local functions

CharData* weighted_random_choice(const std::vector<Target>& targets) {
    if (targets.empty()) {
        return nullptr;
    }

    int total_weight = 0;
    for (const auto& target : targets) {
        total_weight += target.weight;
    }

    int random = number(1, total_weight);
    int current_weight = 0;
    for (const auto& target : targets) {
        current_weight += target.weight;
        if (random <= current_weight) {
            return target.ch;
        }
    }
    return targets.back().ch; // На случай ошибок
}

int extra_aggressive(CharData *ch, CharData *victim) {
	int time_ok = false, no_time = true, month_ok = false, no_month = true, agro = false;

	if (!ch->IsNpc())
		return (false);

	if (ch->IsFlagged(EMobFlag::kAgressive))
		return (true);

	if (ch->IsFlagged(EMobFlag::kCityGuardian) && city_guards::MustGuardianAttack(ch, victim))
		return (true);

	if (victim && ch->IsFlagged(EMobFlag::kAgressiveMono) && !victim->IsNpc() && GET_RELIGION(victim) == kReligionMono)
		agro = true;

	if (victim && ch->IsFlagged(EMobFlag::kAgressivePoly) && !victim->IsNpc() && GET_RELIGION(victim) == kReligionPoly)
		agro = true;

	if (ch->IsFlagged(EMobFlag::kAgressiveDay)) {
		no_time = false;
		if (weather_info.sunlight == kSunRise || weather_info.sunlight == kSunLight)
			time_ok = true;
	}

	if (ch->IsFlagged(EMobFlag::kAggressiveNight)) {
		no_time = false;
		if (weather_info.sunlight == kSunDark || weather_info.sunlight == kSunSet)
			time_ok = true;
	}

	if (ch->IsFlagged(EMobFlag::kAgressiveWinter)) {
		no_month = false;
		if (weather_info.season == ESeason::kWinter)
			month_ok = true;
	}

	if (ch->IsFlagged(EMobFlag::kAgressiveSpring)) {
		no_month = false;
		if (weather_info.season == ESeason::kSpring)
			month_ok = true;
	}

	if (ch->IsFlagged(EMobFlag::kAgressiveSummer)) {
		no_month = false;
		if (weather_info.season == ESeason::kSummer)
			month_ok = true;
	}

	if (ch->IsFlagged(EMobFlag::kAgressiveAutumn)) {
		no_month = false;
		if (weather_info.season == ESeason::kAutumn)
			month_ok = true;
	}

	if (ch->IsFlagged(EMobFlag::kAgressiveFullmoon)) {
		no_time = false;
		if (weather_info.moon_day >= 12 && weather_info.moon_day <= 15 &&
			(weather_info.sunlight == kSunDark || weather_info.sunlight == kSunSet))
			time_ok = true;
	}
	if (agro || !no_time || !no_month)
		return ((no_time || time_ok) && (no_month || month_ok));
	else
		return (false);
}

int attack_best(CharData *ch, CharData *victim, bool do_mode) {
	ObjData *wielded = GET_EQ(ch, EEquipPos::kWield);

	if (victim) {
		// issue.npc-races: strangle needs a victim that breathes (race <respiration/>) and isn't undead.
		if (GetSkill(ch, ESkill::kStrangle) && !IsTimedBySkill(ch, ESkill::kStrangle)
				&& CanBreathe(victim) && !victim->IsFlagged(EMobFlag::kUndead)) {
			if (do_mode)
				do_strangle(ch, victim);
			else
				go_strangle(ch, victim);
			return (true);
		}
		if ((GetSkill(ch, ESkill::kBackstab) && (!victim->GetEnemy() || CanUseFeat(ch, EFeat::kThieveStrike)) && !IsCharmice(ch))
				|| (IsCharmice(ch) && GET_EQ(ch, EEquipPos::kWield) && GetSkill(ch, ESkill::kBackstab)
						&& (!victim->GetEnemy() || CanUseFeat(ch, EFeat::kThieveStrike)))) {

			if (do_mode)
				do_backstab(ch, victim);
			else
				GoBackstab(ch, victim);
			return (true);
		}
		if ((GetSkill(ch, ESkill::kHammer) && !IsCharmice(ch))
			|| (IsCharmice(ch)
				&& !(GET_EQ(ch, EEquipPos::kWield) || GET_EQ(ch, EEquipPos::kBoths) || GET_EQ(ch, EEquipPos::kHold))
				&& GetSkill(ch, ESkill::kHammer))) {
			if (do_mode)
				DoMighthit(ch, victim);
			else
				GoMighthit(ch, victim);
			return (true);
		}
		if (GetSkill(ch, ESkill::kOverwhelm)) {
			if (do_mode)
				DoOverhelm(ch, victim);
			else
				GoOverhelm(ch, victim);
			return (true);
		}
		if (GetSkill(ch, ESkill::kBash)) {
			if (do_mode) {
				do_bash(ch, victim);
			} else
				go_bash(ch, victim);
			return (true);
		}
		if (GetSkill(ch, ESkill::kKick)) {
			if (do_mode)
				do_kick(ch, victim);
			else
				go_kick(ch, victim);
			return (true);
		}
		if (GetSkill(ch, ESkill::kThrow)
			&& wielded
			&& wielded->get_type() == EObjType::kWeapon
			&& wielded->has_flag(EObjFlag::kThrowing)) {
			if (do_mode)
				DoThrow(ch, victim);
			else
				GoThrow(ch, victim);
		}
		if (GetSkill(ch, ESkill::kDisarm)) {
			if (do_mode)
				do_disarm(ch, victim);
			else
				go_disarm(ch, victim);
		}
		if (GetSkill(ch, ESkill::kChopoff)) {
			if (do_mode)
				do_chopoff(ch, victim);
			else
				go_chopoff(ch, victim);
		}
		if (!ch->GetEnemy()) {
			victim = TryToFindProtector(victim, ch);
			hit(ch, victim, ESkill::kUndefined, fight::kMainHand);
		}
		return (true);
	} else
		return (false);
}

#define KILL_FIGHTING   (1 << 0)
#define CHECK_HITS      (1 << 10)
// Эти три флага значат "проверить маскировку такого-то вида и уважить её результат", а не
// "пропустить проверку", как читались прежние имена SKIP_*. Крадущегося при CHECK_SNEAK моб
// обходит стороной; спрятавшегося защищает не отдельная ветка, а проверка видимости ниже.
#define CHECK_HIDE      (1 << 11)
#define CHECK_CAMOUFLAGE (1 << 12)
#define CHECK_SNEAK     (1 << 13)
#define CHECK_OPPONENT  (1 << 14)
#define GUARD_ATTACK    (1 << 15)

int check_room_tracks(const RoomRnum room, const long victim_id) {
	for (auto track = world[room]->track; track; track = track->next) {
		if (track->who == victim_id) {
			for (int i = 0; i < EDirection::kMaxDirNum; i++) {
				if (IS_SET(track->time_outgone[i], 7)) {
					return i;
				}
			}
		}
	}

	return kBfsError;
}

int npc_track(CharData *ch) {
	const bool track_method = GetRealInt(ch) < number(15, 20);
	bool msg = false;

	for (auto *d = descriptor_list; d; d = d->next) {
		const auto vict = d->character.get();
		if (vict && d->state == EConState::kPlaying && sight::CanSee(ch, vict) && vict->in_room != kNowhere) {
			for (auto names = MEMORY(ch); names; names = names->next) {
				if (vict->get_uid() == names->id
					&& (!ch->IsFlagged(EMobFlag::kStayZone)
						|| world[ch->in_room]->zone_rn == world[vict->in_room]->zone_rn)) {
					if (!msg) {
						msg = true;
						act("$n начал$g внимательно искать чьи-то следы.",
							false, ch, nullptr, nullptr, kToRoom);
					}

					const auto door = track_method
									  ? check_room_tracks(ch->in_room, vict->get_uid())
									  : go_track(ch, vict, ESkill::kTrack);

					if (kBfsError != door) {
						return door;
					}
				}
			}
		}
	}

	return kBfsError;
}

// Лошадь и компаньон (чармис, поднятый, призванный) числятся в группе хозяина, но строй их не
// закрывает и в число тех, кого надо закрыть, не входят.
static bool IsOutOfFormation(const CharData *ch) {
	return ch->IsNpc() && ch->has_master() && (mount::IsHorse(ch) || ch->IsFlagged(EMobFlag::kCompanion));
}

// ---- Хватка (gameplay/fight/group_formation.h) ----

// Сколько мест в хватке занимает моб: по роли из описания мира -- босс 3, "танк" 2, прочие 1.
static int GripWeight(const CharData *mob) {
	const bool is_boss = mob->get_role(RoleBit(EMobClass::kBoss)) || GET_RACE(mob) == kNpcBoss;
	return group_formation::CalcGripWeight(is_boss, mob->get_role(RoleBit(EMobClass::kTank)));
}

// Своих (игроков группы) в клетке с бойцом, считая его самого.
static int CountGroupHere(CharData *holder) {
	int count = 0;
	for (const auto ch : target_resolver::FriendsRosterType{holder}) {
		if (!ch->IsNpc()) {
			++count;
		}
	}
	return count;
}

static group_formation::GripHolder GripHolderOf(CharData *holder) {
	group_formation::GripHolder grip;
	grip.able = !IsUnableToAct(holder) && holder->GetPosition() >= EPosition::kFight;
	grip.in_formation = IsActiveSkirmisher(holder);
	grip.is_guard = holder->GetClass() == ECharClass::kGuard;
	grip.holds_boss_alone = grip.in_formation
		&& (holder->GetClass() == ECharClass::kWarrior || holder->GetClass() == ECharClass::kPaladine);
	grip.small_group = grip.in_formation && CountGroupHere(holder) <= group_formation::kSmallGroupSize;
	return grip;
}

// Мобы, которые бьют бойца, в порядке "кто дерется дольше -- первым", их веса и кто удержан.
struct Grip {
	std::vector<CharData *> mobs;
	std::vector<int> weights;
	std::vector<bool> held;
	int capacity{0};

	int Used() const { return group_formation::CalcGripUsed(weights, held); }
	int Overflow() const { return static_cast<int>(std::count(held.begin(), held.end(), false)); }
	bool IsHeld(const CharData *mob) const {
		for (std::size_t i = 0; i < mobs.size(); ++i) {
			if (mobs[i] == mob) {
				return held[i];
			}
		}
		return false;
	}
	// Влезет ли еще моб весом weight, если этого моба (уходящего) не считать.
	bool Fits(const CharData *mob, int weight) const {
		int used = 0;
		for (std::size_t i = 0; i < mobs.size(); ++i) {
			if (held[i] && mobs[i] != mob) {
				used += weights[i];
			}
		}
		return used + weight <= capacity;
	}
};

static bool InGrip(const CharData *mob) {
	return group_formation::TakesPartInGrip(IsCharmice(mob), mob->IsFlagged(EMobFlag::kIgnoresFormation));
}

static Grip CollectGrip(CharData *holder) {
	Grip grip;
	if (holder->in_room == kNowhere) {
		return grip;
	}
	for (const auto mob : world[holder->in_room]->people) {
		if (mob->IsNpc() && mob->GetEnemy() == holder && InGrip(mob)) {
			grip.mobs.push_back(mob);
		}
	}
	std::stable_sort(grip.mobs.begin(), grip.mobs.end(), [](const CharData *a, const CharData *b) {
		return a->GetEnemySince() < b->GetEnemySince();
	});
	for (const auto mob : grip.mobs) {
		grip.weights.push_back(GripWeight(mob));
	}
	const auto holder_grip = GripHolderOf(holder);
	grip.held = group_formation::AssignGrip(grip.weights, holder_grip);
	grip.capacity = group_formation::CalcGripCapacity(holder_grip);
	return grip;
}

// Строевику есть место в хватке под этого моба. Нынешнюю цель моба не считаем: держащего,
// который упустил своего, строй второй раз не спрашивает.
static bool TakesGrip(CharData *skirmisher, CharData *assaulter) {
	if (assaulter == nullptr || !assaulter->IsNpc()) {
		return true;
	}
	if (assaulter->GetEnemy() == skirmisher) {
		return false;
	}
	return CollectGrip(skirmisher).Fits(assaulter, GripWeight(assaulter));
}

// Строевик, который встает под удар по initialVictim, или nullptr. Все за спиной строя прикрыты
// на равных: сначала проверка покрытия (емкость строя против числа людей за спиной), потом
// строевик с весом по емкости -- из тех, у кого в хватке есть место под этого моба. Сам строевик,
// прикрытый "прикрыть", лошадь и компаньон строем не закрываются. Если в строю все, за спиной
// никого нет и перехвата нет.
static CharData *FindFormationCover(CharData *assaulter, CharData *initialVictim, int &skirmishers) {
	target_resolver::FriendsRosterType roster{initialVictim};
	std::vector<CharData *> group;
	std::vector<group_formation::Member> members;
	int victim = -1;
	for (const auto ch : roster) {
		group_formation::Member member;
		member.excluded = IsOutOfFormation(ch);
		member.in_formation = !member.excluded && IsActiveSkirmisher(ch);
		member.is_guard = ch->GetClass() == ECharClass::kGuard;
		member.personally_protected = IsProtectedNow(ch);
		member.takes_grip = member.in_formation && TakesGrip(ch, assaulter);
		if (ch == initialVictim) {
			victim = static_cast<int>(group.size());
		}
		group.push_back(ch);
		members.push_back(member);
	}
	if (victim < 0 || !group_formation::IsBehind(members[victim])) {
		return nullptr;
	}
	const auto formation = group_formation::Summarize(members);
	skirmishers = static_cast<int>(formation.skirmishers.size());
	const int coverage = group_formation::CalcCoverage(formation);
	if (coverage <= 0 || number(1, 100) > coverage) {
		return nullptr;
	}
	const int catch_capacity = group_formation::CalcCatchCapacity(members, formation);
	if (catch_capacity <= 0) {
		return nullptr;
	}
	const int skirmisher = group_formation::PickSkirmisher(members, formation, number(1, catch_capacity));
	if (skirmisher < 0) {
		return nullptr;
	}
	if (group[skirmisher]->IsFlagged(EPrf::kTester)) {
		const auto grip = CollectGrip(group[skirmisher]);
		SendMsgToChar(group[skirmisher],
					  "&CСтрой: держу %d/%d, лишних %d, емкость %d, за спиной %d, покрытие %d%%.&n\r\n",
					  grip.Used(), grip.capacity, grip.Overflow(), formation.capacity, formation.behind, coverage);
	}
	return group[skirmisher];
}

// Надбавка к броску "держать строй": строй в клетке и лидер с "десяцким" рядом. Лидер не бросает
// отдельно, его рейтинг тренируется по исходу броска строевика.
static double CalcFormationRollBonus(CharData *assaulter, CharData *group_member, int skirmishers,
									 abilities_roll::AbilityRatingProbe &leadership) {
	CharData *leader = group_member->has_master() ? group_member->get_master() : group_member;
	double leader_bonus = 0.0;
	if (assaulter->isInSameRoom(leader)) {
		leadership.Init(leader, abilities::EAbility::kTactician, assaulter);
		if (leadership.IsSuccess()) {
			leader_bonus = group_formation::CalcLeaderBonus(leadership.GetActorRating());
		}
	}
	return group_formation::CalcFormationBonus(skirmishers) + leader_bonus;
}

// Перехват удара строем: покрытие и один бросок выбранного строевика. Провал проверку дальше по
// строю не передает -- иначе шансы складываются и один строй снова закрывает всех. Лидер с
// "десяцким" рядом не бросает отдельно, а слегка сдвигает шанс строевика.
CharData *selectVictimDependingOnGroupFormation(CharData *assaulter, CharData *initialVictim) {
	if ((initialVictim == nullptr) || !AFF_FLAGGED(initialVictim, EAffect::kGroup)
		|| assaulter->IsFlagged(EMobFlag::kIgnoresFormation)) {
		return initialVictim;
	}

	int skirmishers = 0;
	CharData *newVictim = FindFormationCover(assaulter, initialVictim, skirmishers);
	if (!newVictim) {
		return initialVictim;
	}

	abilities_roll::AbilityRatingProbe leadership;
	abilities_roll::FormationRoll formationRoll{
		CalcFormationRollBonus(assaulter, initialVictim, skirmishers, leadership)};
	formationRoll.Init(newVictim, abilities::EAbility::kScirmisher, assaulter);
	if (leadership.IsSuccess()) {
		leadership.Train(formationRoll.IsSuccess());
	}
	if (!formationRoll.IsSuccess()) {
		return initialVictim;
	}

	act("Вы героически приняли удар $n1 на себя!",
		false, assaulter, nullptr, newVictim, kToVict | kToNoBriefShields);
	act("$n попытал$u ворваться в ваши ряды, но $N героически принял$G удар на себя!",
		false, assaulter, nullptr, newVictim, kToNotVict | kToNoBriefShields);
	return newVictim;
}

// Моб может сменить цель сам: не очарован, не отравлен ядом наемника (kNoBattleSwitch), не безумен.
static bool MaySwitchInBattle(CharData *mob) {
	return !AFF_FLAGGED(mob, EAffect::kCharmed)
		&& !AFF_FLAGGED(mob, EAffect::kNoBattleSwitch)
		&& !AFF_FLAGGED(mob, EAffect::kMadness)
		&& AWAKE(mob)
		&& !IsUnableToAct(mob);
}

// Держащий пробует удержать своего моба: бросок "держать строй" с надбавкой строя, а затем давка --
// с каждым мобом на держащем сверх первого шанс упустить растет на 15%.
static bool HolderKeeps(CharData *mob, CharData *holder, const Grip &grip) {
	if (!IsActiveSkirmisher(holder)) {
		return false;
	}
	int skirmishers = 0;
	for (const auto ch : target_resolver::FriendsRosterType{holder}) {
		if (!IsOutOfFormation(ch) && IsActiveSkirmisher(ch)) {
			++skirmishers;
		}
	}
	abilities_roll::AbilityRatingProbe leadership;
	abilities_roll::HolderKeepRoll keepRoll{CalcFormationRollBonus(mob, holder, skirmishers, leadership)};
	keepRoll.Init(holder, abilities::EAbility::kScirmisher, mob);
	const bool kept = keepRoll.IsSuccess()
		&& group_formation::HoldsUnderLoad(static_cast<int>(grip.mobs.size()), number(1, 100));
	if (holder->IsFlagged(EPrf::kTester)) {
		SendMsgToChar(holder, "&CСтрой: %s %s (на мне %d, держу %d/%d).&n\r\n",
					  kept ? "удержали" : "упустили", GET_PAD(mob, 3),
					  static_cast<int>(grip.mobs.size()), grip.Used(), grip.capacity);
	}
	return kept;
}

// Моб, сменивший цель, бьет новую боевым умением: молотом, если он есть и оружие подходит, иначе
// сокрушением. Так было и при прежней смене цели.
static void ArmSwitchBlow(CharData *mob) {
	if (GetSkill(mob, ESkill::kHammer) && IsArmedWithMighthitWeapon(mob)) {
		mob->battle_affects.set(kEafHammer);
	} else if (GetSkill(mob, ESkill::kOverwhelm)) {
		mob->battle_affects.set(kEafOverwhelm);
	}
}

static void SwitchTarget(CharData *mob, CharData *target) {
	stop_fighting(mob, false);
	SetFighting(mob, target);
	ArmSwitchBlow(mob);
}

// Сколько мобов бьет персонажа, не считая mob.
static int CountAttackers(const CharData *target, const CharData *mob) {
	int attackers = 0;
	for (const auto ch : world[target->in_room]->people) {
		if (ch != mob && ch->IsNpc() && ch->GetEnemy() == target && !IsCharmice(ch)) {
			++attackers;
		}
	}
	return attackers;
}

bool TryGripSwitch(CharData *mob, bool on_group_entry) {
	CharData *victim = mob->GetEnemy();
	if (!mob->IsNpc() || victim == nullptr || victim->IsNpc() || !AFF_FLAGGED(victim, EAffect::kGroup)
		|| !mob->isInSameRoom(victim)) {
		return false;
	}
	if (!InGrip(mob)) {
		return false;
	}
	if (!MaySwitchInBattle(mob)) {
		return true;
	}

	const auto grip = CollectGrip(victim);
	const bool held = grip.IsHeld(mob);

	// Моб бьет того, кто за спиной строя (кастера, бойца вне строя): строевик со свободным местом
	// пробует забрать его на себя тем же перехватом строя. Сам моб с цели не уходит.
	if (!on_group_entry && !IsActiveSkirmisher(victim) && !IsProtectedNow(victim)) {
		CharData *catcher = selectVictimDependingOnGroupFormation(mob, victim);
		if (catcher != victim && catcher->in_room == mob->in_room) {
			SwitchTarget(mob, catcher);
			return true;
		}
	}

	const bool breakthrough = !on_group_entry && group_formation::IsBreakthrough(number(1, 100));
	// Вариант А: умного удержанного ведет прежняя смена цели (вызывающий ее и запустит).
	if (!breakthrough && group_formation::UsesClassicSwitch(GetRealInt(mob), held)) {
		return on_group_entry;
	}
	if (!breakthrough && held
		&& (on_group_entry || number(1, 100) > group_formation::CalcHeldSwitchChance(GetRealInt(mob)))) {
		return true;
	}

	std::vector<CharData *> people;
	std::vector<group_formation::SwitchCandidate> candidates;
	CharData *dying = nullptr;
	const int weight = GripWeight(mob);
	for (const auto ch : target_resolver::FriendsRosterType{victim}) {
		if (ch == victim || ch->IsNpc() || IsOutOfFormation(ch) || !sight::CanSee(mob, ch)) {
			continue;
		}
		if (ch->get_hit() <= kCharacterHpForMobPriorityAttack) {
			dying = ch;
		}
		group_formation::SwitchCandidate candidate;
		candidate.caster = IsCaster(ch);
		candidate.weight = group_formation::CalcSwitchWeight(ch->GetClass());
		candidate.attackers = CountAttackers(ch, mob);
		candidate.takes_grip = IsActiveSkirmisher(ch) && CollectGrip(ch).Fits(mob, weight);
		people.push_back(ch);
		candidates.push_back(candidate);
	}

	if (breakthrough) {
		// Прорыв: на любого другого из группы, мимо держащего и строя. "Прикрыть" -- личное умение,
		// оно работает и здесь.
		const auto options = group_formation::ChooseBreakthroughOptions(candidates);
		const int total = options.TotalWeight();
		const int picked = total > 0 ? options.Pick(number(1, total)) : -1;
		if (picked < 0) {
			return true;
		}
		CharData *target = TryToFindProtector(people[picked], mob);
		if (target == victim || target->in_room != mob->in_room) {
			return true;
		}
		if (victim->IsFlagged(EPrf::kTester)) {
			SendMsgToChar(victim, "&CСтрой: %s прорвался мимо строя.&n\r\n", GET_PAD(mob, 0));
		}
		SwitchTarget(mob, target);
		return true;
	}

	CharData *target = dying;
	if (!target) {
		const int here = static_cast<int>(grip.mobs.size()) - 1;
		const auto options = group_formation::ChooseSwitchOptions(candidates, here, held);
		const int total = options.TotalWeight();
		const int picked = total > 0 ? options.Pick(number(1, total)) : -1;
		target = picked >= 0 ? people[picked] : nullptr;
	}
	if (!target || target == victim) {
		return true;
	}
	if (held && HolderKeeps(mob, victim, grip)) {
		return true;
	}

	target = selectVictimDependingOnGroupFormation(mob, target);
	target = TryToFindProtector(target, mob);
	if (target == victim || target->in_room != mob->in_room) {
		return true;
	}
	SwitchTarget(mob, target);
	return true;
}

void OnGroupEnter(CharData *ch) {
	if (ch->IsNpc() || ch->in_room == kNowhere || !AFF_FLAGGED(ch, EAffect::kGroup)) {
		return;
	}
	const auto people = world[ch->in_room]->people;
	for (const auto mob : people) {
		if (mob->purged() || !mob->IsNpc() || mob->in_room != ch->in_room) {
			continue;
		}
		CharData *enemy = mob->GetEnemy();
		if (enemy && !enemy->IsNpc() && enemy->in_room == ch->in_room && group::same_group(ch, enemy)) {
			TryGripSwitch(mob, true);
		}
	}
}

CharData *find_best_stupidmob_victim(CharData *ch, int extmode) {
	CharData *victim, *use_light = nullptr, *min_hp = nullptr, *min_lvl = nullptr, *caster = nullptr, *best = nullptr;
	int kill_this, extra_aggr = 0;

	victim = ch->GetEnemy();

	for (const auto vict : world[ch->in_room]->people) {
		if ((vict->IsNpc() && !IS_SET(extmode, CHECK_OPPONENT) && !IsCharmice(vict))
			|| (IsCharmice(vict) && !vict->GetEnemy()) // чармиса агрим только если он уже с кем-то сражается
			|| vict->IsFlagged(EPrf::kNohassle)
			|| !sight::MaySee(ch, ch, vict)
			|| (IS_SET(extmode, CHECK_OPPONENT) && ch != vict->GetEnemy())
			|| (!may_kill_here(ch, vict, NoArgument) && !IS_SET(extmode, GUARD_ATTACK)))//старжники агрят в мирках
		{
			continue;
		}

		kill_this = false;

		// Mobile too damage //обработка флага ТРУС
		if (IS_SET(extmode, CHECK_HITS)
			&& ch->IsFlagged(EMobFlag::kWimpy)
			&& AWAKE(vict)
			&& ch->get_hit() * 2 < ch->get_real_max_hit()) {
			continue;
		}

		// Mobile helpers... //ассист
		if (IS_SET(extmode, KILL_FIGHTING)
			&& vict->GetEnemy()
			&& vict->GetEnemy() != ch
			&& vict->GetEnemy()->IsNpc()
			&& !AFF_FLAGGED(vict->GetEnemy(), EAffect::kCharmed)
			&& alignment::SameAlign(ch, vict->GetEnemy())) {
			kill_this = true;
		} else {
			// ... but no aggressive for this char
			if (!(extra_aggr = extra_aggressive(ch, vict))
				&& !IS_SET(extmode, GUARD_ATTACK)) {
				continue;
			}
		}

		// skip sneaking, hiding and camouflaging pc
		if (IS_SET(extmode, CHECK_SNEAK)) {
			SkipSneaking(vict, ch);
			if (((vict)->Temporary.get(ECharExtraFlag::kFailSneak))) {
				AFF_FLAGS(vict).unset(EAffect::kSneak);
			}
			if (AFF_FLAGGED(vict, EAffect::kSneak))
				continue;
		}

		if (IS_SET(extmode, CHECK_HIDE)) {
			SkipHiding(vict, ch);
			if ((vict)->Temporary.get(ECharExtraFlag::kFailHide)) {
				AFF_FLAGS(vict).unset(EAffect::kHide);
			}
		}

		if (IS_SET(extmode, CHECK_CAMOUFLAGE)) {
			SkipCamouflage(vict, ch);
			if ((vict)->Temporary.get(ECharExtraFlag::kFailCamouflage)) {
				AFF_FLAGS(vict).unset(EAffect::kDisguise);
			}
		}
		if (!sight::CanSee(ch, vict)) {
			continue;
		}
		// Mobile aggresive
		if (!kill_this && extra_aggr) {
			if (CanUseFeat(vict, EFeat::kSilverTongue)) {
				const int number1 = number(1, GetRealLevel(vict) * GetRealCha(vict));
				const int range = ((GetRealLevel(ch) > 30)
								   ? (GetRealLevel(ch) * 2 * GetRealInt(ch) + GetRealInt(ch) * 20)
								   : (GetRealLevel(ch) * GetRealInt(ch)));
				const int number2 = number(1, range);
				const bool do_continue = number1 > number2;
				if (do_continue) {
					continue;
				}
			}
			kill_this = true;
		}

		if (!kill_this)
			continue;

		// define victim if not defined
		if (!victim)
			victim = vict;

		if (IsDefaultDark(ch->in_room)
			&& ((GET_EQ(vict, EEquipPos::kLight)
				&& GET_EQ(vict, EEquipPos::kLight)->GetValue(ObjVal::EValueKey::kBurnHours))
				|| (!AFF_FLAGGED(vict, EAffect::kHolyDark)
					&& (AFF_FLAGGED(vict, EAffect::kSingleLight)
						|| AFF_FLAGGED(vict, EAffect::kHolyLight))))
			&& (!use_light
				|| GetRealCha(use_light) > GetRealCha(vict))) {
			use_light = vict;
		}

		if (!min_hp
			|| vict->get_hit() + GetRealCha(vict) * 10 < min_hp->get_hit() + GetRealCha(min_hp) * 10) {
			min_hp = vict;
		}

		if (!min_lvl
			|| GetRealLevel(vict) + number(1, GetRealCha(vict))
				< GetRealLevel(min_lvl) + number(1, GetRealCha(min_lvl))) {
			min_lvl = vict;
		}

		if (IsCaster(vict) &&
			(!caster || caster->caster_level * GetRealCha(vict) < GetRealCha(caster) * vict->caster_level)) {
			caster = vict;
		}
	}

	if (GetRealInt(ch) < 5 + number(1, 6))
		best = victim;
	else if (GetRealInt(ch) < 10 + number(1, 6))
		best = use_light ? use_light : victim;
	else if (GetRealInt(ch) < 15 + number(1, 6))
		best = min_lvl ? min_lvl : (use_light ? use_light : victim);
	else if (GetRealInt(ch) < 25 + number(1, 6))
		best = caster ? caster : (min_lvl ? min_lvl : (use_light ? use_light : victim));
	else
		best = min_hp ? min_hp : (caster ? caster : (min_lvl ? min_lvl : (use_light ? use_light : victim)));

	if (best && !ch->GetEnemy() && ch->IsFlagged(EMobFlag::kAgressiveMono) &&
		!best->IsNpc() && GET_RELIGION(best) == kReligionMono) {
		act("$n закричал$g: 'Умри, христианская собака!' и набросил$u на вас.", false, ch, nullptr, best, kToVict);
		act("$n закричал$g: 'Умри, христианская собака!' и набросил$u на $N3.", false, ch, nullptr, best, kToNotVict);
	}

	if (best && !ch->GetEnemy() && ch->IsFlagged(EMobFlag::kAgressivePoly) &&
		!best->IsNpc() && GET_RELIGION(best) == kReligionPoly) {
		act("$n закричал$g: 'Умри, грязный язычник!' и набросил$u на вас.", false, ch, nullptr, best, kToVict);
		act("$n закричал$g: 'Умри, грязный язычник!' и набросил$u на $N3.", false, ch, nullptr, best, kToNotVict);
	}

	return selectVictimDependingOnGroupFormation(ch, best);
}
// TODO invert and rename for clarity: -> isStrayCharmice(), to return true if a charmice, and master is absent =II
bool find_master_charmice(CharData *charmice) {
	// проверяем на спелл чарма, ищем хозяина и сравниваем румы
	if (!IsCharmice(charmice) || !charmice->has_master()) {
		return true;
	}

	if (charmice->in_room == charmice->get_master()->in_room) {
		return true;
	}

	return false;
}

bool filter_victim (CharData *ch, CharData *vict, int extmode) {
	bool kill_this = false;
	if ((vict->IsNpc() && !IsCharmice(vict))
		|| (IsCharmice(vict) && !vict->GetEnemy()
			&& find_master_charmice(vict)) // чармиса агрим только если нет хозяина в руме.
		|| vict->IsFlagged(EPrf::kNohassle)
		|| !sight::MaySee(ch, ch, vict) // если не видим цель,
		|| (IS_SET(extmode, CHECK_OPPONENT) && ch != vict->GetEnemy())
		|| (!may_kill_here(ch, vict, NoArgument) && !IS_SET(extmode, GUARD_ATTACK)))//старжники агрят в мирках
	{
		return false;
	}

	// Mobile too damage //обработка флага ТРУС
	if (IS_SET(extmode, CHECK_HITS)
		&& ch->IsFlagged(EMobFlag::kWimpy)
		&& AWAKE(vict) && ch->get_hit() * 2 < ch->get_real_max_hit()) {
		return false;
	}

	int extra_aggr = extra_aggressive(ch, vict);
	// Mobile helpers... //ассист
	if ((vict->GetEnemy())
		&& (vict->GetEnemy() != ch)
		&& vict->GetEnemy()->IsNpc()
		&& (!AFF_FLAGGED(vict->GetEnemy(), EAffect::kCharmed))) {
		kill_this = true;
	} else {
		// ... but no aggressive for this char
		if (!extra_aggr && !IS_SET(extmode, GUARD_ATTACK)) {
			return false;
		}
	}
	if (IS_SET(extmode, CHECK_SNEAK)) {
		SkipSneaking(vict, ch);
		if ((vict)->Temporary.get(ECharExtraFlag::kFailSneak)) {
			AFF_FLAGS(vict).unset(EAffect::kSneak);
		}

		if (AFF_FLAGGED(vict, EAffect::kSneak)) {
			return false;
		}
	}
	if (IS_SET(extmode, CHECK_HIDE)) {
		SkipHiding(vict, ch);
		if ((vict)->Temporary.get(ECharExtraFlag::kFailHide)) {
			AFF_FLAGS(vict).unset(EAffect::kHide);
		}
	}

	if (IS_SET(extmode, CHECK_CAMOUFLAGE)) {
		SkipCamouflage(vict, ch);
		if ((vict)->Temporary.get(ECharExtraFlag::kFailCamouflage)) {
			AFF_FLAGS(vict).unset(EAffect::kDisguise);
		}
	}
	if (!sight::CanSee(ch, vict)) {
		return false;
	}
	if (!kill_this && extra_aggr) {
		if (CanUseFeat(vict, EFeat::kSilverTongue)
			&& number(1, GetRealLevel(vict) * GetRealCha(vict)) > number(1, GetRealLevel(ch) * GetRealInt(ch))) {
			return false;
		}
		kill_this = true;
	}
	return kill_this;
}

CharData *find_best_mob_victim(CharData *ch, int extmode) {
	int mobINT = GetRealInt(ch);
	if (mobINT < kStupidMob) {
		return find_best_stupidmob_victim(ch, extmode);
	}

	CharData *currentVictim = ch->GetEnemy();
  std::vector<Target> casters, druids, clers, charmmages, others;

	if (currentVictim && !currentVictim->IsNpc()) {
		if (IsCaster(currentVictim)) {
			return currentVictim;
		}
	}
	// проходим по всем чарам в комнате
	int base_weight = 10; // Базовый вес
	for (const auto vict : world[ch->in_room]->people) {
		if (!filter_victim(ch, vict, extmode)) {
			continue;
		}

		if (vict->get_hit() <= kCharacterHpForMobPriorityAttack) {
			return selectVictimDependingOnGroupFormation(ch, vict);
		}
		// Распределяем цели по категориям
		if (vict->GetClass() == ECharClass::kMagus) {
			druids.push_back({vict, base_weight});
		} else if (vict->GetClass() == ECharClass::kSorcerer) {
			clers.push_back({vict, base_weight});
		} else if (vict->GetClass() == ECharClass::kCharmer) {
			charmmages.push_back({vict, base_weight});
		} else if (IsCaster(vict)) {
			casters.push_back({vict, base_weight});
		} else {
			others.push_back({vict, base_weight});
		}
	}

// Определяем веса в зависимости от интеллекта моба
	int druid_weight = 0;
	int cler_weight = 0;
	int charmmage_weight = 0;
	int caster_weight = 0, other_weight = base_weight;

	if (mobINT < kMiddleAi) {
		// Глупый моб: равномерные веса
	} else if (mobINT < kHighAi) {
		druid_weight = 50;
		cler_weight = 50;
		charmmage_weight = 30;
		caster_weight = 30;
		other_weight = 10;
	} else {
		druid_weight = 900;
		cler_weight = 400;
		charmmage_weight = 200;
		caster_weight = 125;
		other_weight = 25;
	}

	std::vector<Target> all_targets;
	for (auto& target : druids) {
		target.weight = druid_weight;
		all_targets.push_back(target);
	}
	for (auto& target : clers) {
		target.weight = cler_weight;
		all_targets.push_back(target);
	}
	for (auto& target : charmmages) {
		target.weight = charmmage_weight;
		all_targets.push_back(target);
	}
	for (auto& target : casters) {
		target.weight = caster_weight;
		all_targets.push_back(target);
	}
	for (auto& target : others) {
		target.weight = other_weight;
		all_targets.push_back(target);
	}
	// Обычный моб (ум ниже kMiddleAi) выбирает цель с теми же весами по классу, что и хватка при
	// смене цели: кастеров видит, но реже бойцов. Прежде веса кастеров тут были 0, и такие мобы
	// кастеров не выбирали вовсе, пока в клетке был хоть один не-кастер.
	if (mobINT < kMiddleAi) {
		for (auto &target : all_targets) {
			target.weight = group_formation::CalcSwitchWeight(target.ch->GetClass());
		}
	}
	for (auto& target : all_targets) {
		if (follow::IsLeader(target.ch)) {
			target.weight = target.weight * 3 / 2;
		}
	}

	CharData* selected = weighted_random_choice(all_targets);
	if (!selected) {
		selected = currentVictim; 
	}
	return selectVictimDependingOnGroupFormation(ch, selected);
}

int perform_best_mob_attack(CharData *ch, int extmode) {
	CharData *best;
	int clone_quantity = 0;
	best = find_best_mob_victim(ch, extmode);

	if (best) {
		// если у игрока стоит олц на зону, в ней его не агрят
		if (best->player_specials->saved.olc_zone == GET_MOB_VNUM(ch) / 100) {
			SendMsgToChar(best, "&GАгромоб, атака остановлена.\r\n");
			return (false);
		}
		if (ch->GetPosition() < EPosition::kFight && ch->GetPosition() > EPosition::kSleep) {
			act("$n вскочил$g.", false, ch, nullptr, nullptr, kToRoom);
			ch->SetPosition(EPosition::kStand);
		}

		if (IS_SET(extmode, KILL_FIGHTING) && best->GetEnemy()) {
			if (best->GetEnemy()->IsFlagged(EMobFlag::kNoHelp))
				return (false);
			act("$n вступил$g в битву на стороне $N1.", false, ch, nullptr, best->GetEnemy(), kToRoom);
		}

		if (IS_SET(extmode, GUARD_ATTACK)) {
			act("'$N - за грехи свои ты заслуживаешь смерти!', сурово проговорил$g $n.",
				false, ch, nullptr, best, kToRoom);
			act("'Как страж этого города, я намерен$g привести приговор в исполнение немедленно. Защищайся!'",
				false, ch, nullptr, best, kToRoom);
		}

		if (!best->IsNpc()) {
			// поиск клонов и отработка атаки в клона персонажа
			for (auto *f : best->followers) {
				if (f->IsFlagged(EMobFlag::kClone))
					clone_quantity++;
			}
			for (auto *f : best->followers) {
				if (f->IsNpc() && clone_quantity > 0 && f->IsFlagged(EMobFlag::kClone) && f->in_room == best->in_room) {
					if (GetRealInt(ch) < kStupidMob && number(0, clone_quantity * 2) > 0) {
						best = f;
					} else if (GetRealInt(ch) < kMiddleAi && number(0, clone_quantity) > 0) {
						best = f;
					} else if (GetRealInt(ch) < kHighAi && number(0, clone_quantity) > 1) {
						best = f;
					} else if (GetRealInt(ch) >= kHighAi && number(0, clone_quantity) > 2) {
						best = f;
					}
					break;
				}
			}
		}
		if (!start_fight_mtrigger(ch, best)) {
			return false;
		}
		if (!attack_best(ch, best) && !ch->GetEnemy()) {
			hit(ch, best, ESkill::kUndefined, fight::kMainHand);
		}
		return (true);
	}
	return (false);
}

int perform_best_horde_attack(CharData *ch, int extmode) {
	if (perform_best_mob_attack(ch, extmode)) {
		return (true);
	}

	for (const auto vict : world[ch->in_room]->people) {
		if (!vict->IsNpc() || !sight::MaySee(ch, ch, vict) || vict->IsFlagged(EMobFlag::kProtect) || vict->IsFlagged(EMobFlag::kNoFight)) {
			continue;
		}
		if (!alignment::SameAlign(ch, vict)) {
			if (ch->GetPosition() < EPosition::kFight && ch->GetPosition() > EPosition::kSleep) {
				act("$n вскочил$g.", false, ch, nullptr, nullptr, kToRoom);
				ch->SetPosition(EPosition::kStand);
			}
			if (!start_fight_mtrigger(ch, vict)) {
				return false;
			}
			if (!attack_best(ch, vict) && !ch->GetEnemy()) {
				hit(ch, vict, ESkill::kUndefined, fight::kMainHand);
			}
			return (true);
		}
	}
	return (false);
}

int perform_mob_switch(CharData *ch) {
	CharData *best;
	best = find_best_mob_victim(ch, CHECK_HIDE | CHECK_CAMOUFLAGE | CHECK_SNEAK | CHECK_OPPONENT);

	if (!best)
		return false;

	best = TryToFindProtector(best, ch);
	if (best == ch->GetEnemy())
		return false;

	// переключаюсь на best
	stop_fighting(ch, false);
	SetFighting(ch, best);
	SetWait(ch, 2, false);
	ArmSwitchBlow(ch);

	return true;
}

// respect_sneak / respect_hide_and_camouflage: оба параметра положительные -- true значит
// "учитывать". Раньше второй был инвертирован (skip_hide_camouflage_checks), и вызов
// do_aggressive_mob(vict, check_sneak, false) читался как "не проверять", хотя проверял.
void do_aggressive_mob(CharData *ch, bool respect_sneak, bool respect_hide_and_camouflage) {
	if (!ch || ch->in_room == kNowhere || !ch->IsNpc() || !MayAttack(ch) || AFF_FLAGGED(ch, EAffect::kBlind)) {
		return;
	}

	int mode = respect_sneak ? CHECK_SNEAK : 0;
	if (respect_hide_and_camouflage) {
		mode |= CHECK_HIDE | CHECK_CAMOUFLAGE;
	}
	// ****************  Horde
	if (ch->IsFlagged(EMobFlag::kHorde)) {
		perform_best_horde_attack(ch, mode);
		return;
	}

	// ****************  Aggressive Mobs
	if (extra_aggressive(ch, nullptr)) {
		const auto &room = world[ch->in_room];
		for (auto affect_it = room->affected.begin(); affect_it != room->affected.end(); ++affect_it) {
			if (affect_it->get()->affect_type == room_affects::ERoomAffect::kRuneLabel && (affect_it != room->affected.end())) {
				act("$n шаркнул$g несколько раз по светящимся рунам, полностью их уничтожив.",
					false,
					ch,
					nullptr,
					nullptr,
					kToRoom | kToArenaListen);
				room_affects::RoomRemoveAffect(world[ch->in_room], affect_it);
				break;
			}
		}
		perform_best_mob_attack(ch, mode | CHECK_HITS);
		return;
	}

	if (ch->IsFlagged(EMobFlag::kCityGuardian)) {
		int guard_mode = GUARD_ATTACK | CHECK_SNEAK;
		if (respect_hide_and_camouflage) {
			guard_mode |= CHECK_HIDE | CHECK_CAMOUFLAGE;
		}
		perform_best_mob_attack(ch, guard_mode);
		return;
	}

	if (ch->IsFlagged(EMobFlag::kMemory)) {
		auto victim = FimdRememberedEnemyInRoom(ch, respect_sneak, respect_hide_and_camouflage);
		AttackToRememberedVictim(ch, victim);
		return;
	}

	// ****************  Helper Mobs
	if (ch->IsFlagged(EMobFlag::kHelper)) {
		perform_best_mob_attack(ch, mode | KILL_FIGHTING | CHECK_HITS);
		return;
	}
}

/**
* Примечание: сам ch после этой функции уже может быть спуржен
* в результате агра на себя кого-то в комнате и начале атаки
* например с глуша.
*/
void do_aggressive_room(CharData *ch, bool respect_sneak) {
	if (!ch || ch->in_room == kNowhere) {
		return;
	}

	const auto people =
		world[ch->in_room]->people;    // сделать копию people, т. к. оно может измениться в теле цикла и итераторы будут испорчены
	for (const auto &vict : people) {
		// здесь не надо преварително запоминать next_in_room, потому что как раз
		// он то и может быть спуржен по ходу do_aggressive_mob, а вот атакующий нет
		// Себе самому прятки и маскировку не проверяем -- третий аргумент сменил полярность
		do_aggressive_mob(vict, respect_sneak, vict != ch);
	}
}

/**
 * Проверка на наличие в комнате мобов с таким же спешиалом, что и входящий.
 * \param ch - входящий моб
 * \return true - можно войти, false - нельзя
 */
bool allow_enter(RoomData *room, CharData *ch) {
	if (!ch->IsNpc() || !specials::IsMobSpecial(GET_MOB_VNUM(ch))) {
		return true;
	}

	for (const auto vict : room->people) {
		if (vict->IsNpc()
			&& specials::SharesMobSpecial(GET_MOB_VNUM(vict), GET_MOB_VNUM(ch))) {
			return false;
		}
	}

	return true;
}

// Стоит ли помощнику вступаться за этого бойца. Видимость не спрашиваем -- помощник
// идет на шум, -- так что условие одно и то же и для своей клетки, и для соседней.
bool WorthHelping(CharData *helper, CharData *fighter) {
	return fighter != helper
		&& fighter->IsNpc()
		&& !AFF_FLAGGED(fighter, EAffect::kCharmed)
		&& !mount::IsHorse(fighter)
		&& fighter->GetEnemy()
		&& alignment::SameAlign(helper, fighter);
}

// Условия, при которых моб вообще ходит на помощь. Вынесены из блока помощи, потому что
// те же условия проверяются раньше -- на пометке "иду на помощь": моб, которого захармили,
// усадили, ослепили или сделали kSentinel, должен вернуться к общему ритму сразу.
bool CanRunToHelp(CharData *ch) {
	return ch->IsFlagged(EMobFlag::kHelper)
		&& !ch->IsFlagged(EMobFlag::kSentinel)
		&& !AFF_FLAGGED(ch, EAffect::kBlind)
		&& !ch->has_master()
		&& ch->GetPosition() == EPosition::kStand;
}

// Есть ли в комнате драка, из которой помощнику уходить не следует.
bool HoldsRoomForHelp(CharData *helper, RoomRnum room) {
	++helper_search_rooms;
	for (const auto fighter : world[room]->people) {
		if (WorthHelping(helper, fighter)) {
			return true;
		}
	}

	return false;
}

// Пройдет ли моб из комнаты from в направлении dir. Нужна только для шагов дальше
// первого: IsCorrectDirection смотрит на ту комнату, в которой моб стоит, и к чужой
// комнате неприменим. Аптекарской точности тут и не надо -- за тик моб делает один шаг,
// и этот шаг еще раз проходит все проверки в блоке Mob Movement; промах означает лишь,
// что на следующем тике помощник никого рядом не найдет и вернется к своим делам.
bool MobMayStep(CharData *mob, RoomRnum from, int dir) {
	const auto exit = world[from]->dir_option[dir];
	if (!exit || exit->to_room() == kNowhere) {
		return false;
	}

	if (EXIT_FLAGGED(exit, EExitFlag::kClosed) && !mob->IsFlagged(EMobFlag::kOpensDoor)) {
		return false;
	}

	const RoomRnum next = exit->to_room();
	if (ROOM_FLAGGED(next, ERoomFlag::kNoEntryMob)
		&& !mob->IsFlagged(EMobFlag::kIgnoresNoMob)
		&& !mob->IsFlagged(EMobFlag::kCompanion)) {
		return false;
	}

	return !ROOM_FLAGGED(next, ERoomFlag::kDeathTrap)
		&& !ROOM_FLAGGED(next, ERoomFlag::kGodsRoom);
}

// Направление первого шага к ближайшей драке, за которую помощнику стоит вступиться.
// Дальше range клеток не смотрим. kBfsError -- такой драки рядом нет.
//
// Обход в ширину, так что ближайшая драка выигрывает. Свой маленький обход, а не
// find_first_step: тому на каждый вызов надо снять метку с каждой комнаты зоны или мира,
// а здесь клеток от силы десятки, и зовут эту функцию на каждом помощнике каждый тик.
int FindHelpDirection(CharData *helper, int range) {
	struct Step {
		RoomRnum room;
		int dir;	// первый шаг, которым в эту комнату пришли
		int depth;
	};

	// Очереди переиспользуются между вызовами и только очищаются -- аллокации на каждом
	// тике тут лишние (тот же приём, что в find_first_step).
	static std::vector<Step> queue;
	static std::vector<RoomRnum> seen;

	utils::CExecutionTimer timer;
	++helper_search_calls;

	queue.clear();
	seen.clear();
	queue.push_back({helper->in_room, kBfsError, 0});
	seen.push_back(helper->in_room);

	int found_dir = kBfsError;
	for (std::size_t i = 0; i < queue.size() && found_dir == kBfsError; ++i) {
		const Step step = queue[i];
		if (step.depth >= range) {
			continue;
		}

		for (int dir = 0; dir < EDirection::kMaxDirNum; dir++) {
			const auto exit = world[step.room]->dir_option[dir];
			if (!exit || exit->to_room() == kNowhere) {
				continue;
			}

			const RoomRnum next = exit->to_room();
			if (std::find(seen.begin(), seen.end(), next) != seen.end()) {
				continue;
			}

			const bool passable = (step.depth == 0)
				? IsCorrectDirection(helper, dir, true, false)
				: MobMayStep(helper, step.room, dir);
			if (!passable
				|| (IsRoomForbidden(world[next]) && !helper->IsFlagged(EMobFlag::kIgnoreForbidden))
				|| (helper->IsFlagged(EMobFlag::kStayZone)
					&& world[helper->in_room]->zone_rn != world[next]->zone_rn)) {
				continue;
			}

			const int first_step = (step.depth == 0) ? dir : step.dir;
			if (HoldsRoomForHelp(helper, next)) {
				found_dir = first_step;
				break;
			}

			seen.push_back(next);
			queue.push_back({next, first_step, step.depth + 1});
		}
	}

	helper_search_time += timer.delta().count();

	return found_dir;
}


void mobile_activity(int activity_level, int missed_pulses) {
	auto activity_span = tracing::TraceManager::Instance().StartSpan("mob.activity");
	observability::ScopedMetric activity_metric("mob.activity.duration");

	utils::CExecutionTimer mobact_timer;
	int processed_mobs = 0;

	helper_search_time = 0.0;
	helper_search_calls = 0;
	helper_search_rooms = 0;

//	int door, max, was_in = -1, activity_lev, i, ch_activity;
//	int std_lev = activity_level % kPulseMobile;

	for (auto &ch : character_list) {
	  int door, max, was_in = -1, activity_lev, i, ch_activity;
	  auto std_lev = activity_level % kPulseMobile;

	  if (ch->purged()  || !ch->IsNpc() || !ch->in_used_zone()) {
		continue;
	  }
	  UpdateAffectOnPulse(ch.get(), activity_level, missed_pulses);
	  if (ch->punctual_wait > 0)
		  ch->punctual_wait -= missed_pulses;
	  else
		  ch->punctual_wait = 0;

	  if (ch->punctual_wait < 0)
		  ch->punctual_wait = 0;

	  if (ch->mob_specials.speed <= 0) {
		  activity_lev = std_lev;
	  } else {
		  activity_lev = activity_level % (ch->mob_specials.speed * kRealSec);
	  }

	  ch_activity = GET_ACTIVITY(ch);

// на случай вызова mobile_activity() не каждый пульс
	  // TODO: by WorM а где-то используется это mob_specials.speed ???
	  if (ch_activity - activity_lev < missed_pulses && ch_activity - activity_lev >= 0) {
		  ch_activity = activity_lev;
	  }
	  // Помощник, идущий на драку, ходит каждый проход, а не раз в свой слот: слот
	  // приходит раз в kPulseMobile (10 секунд), и три клетки заняли бы полминуты --
	  // дольше самой драки, отчего помощь и не доходила. Пометка держится только пока
	  // условия помощи в силе: моб захарменный, усаженный, ослеплённый или ставший
	  // kSentinel возвращается к общему ритму сразу, не дожидаясь блока помощи.
	  if (ch->Temporary.get(ECharExtraFlag::kGoesToHelp) && !CanRunToHelp(ch.get())) {
		  ch->Temporary.unset(ECharExtraFlag::kGoesToHelp);
	  }
	  const bool goes_to_help = ch->Temporary.get(ECharExtraFlag::kGoesToHelp)
		  && (activity_level % kHelpStepPulses == 0);

	  if ((ch_activity != activity_lev && !goes_to_help)
		  || (was_in = ch->in_room) == kNowhere
		  || GET_ROOM_VNUM(ch->in_room) % 100 == 99) {
		  continue;
	  }
	  ++processed_mobs;
	  character_list.mark_active(ch.get());    // #3414: запомнить активного моба для point_update

	  // Extract free horses
	if (AFF_FLAGGED(ch, EAffect::kHorse) && ch->IsFlagged(EMobFlag::kMounting) && !ch->has_master()) {
		act("Возникший как из-под земли цыган ловко вскочил на $n3 и унесся прочь.",
		false, ch.get(), nullptr, nullptr, kToRoom);
		character_list.AddToExtractedList(ch.get());
		continue;
	}
	  // Extract uncharmed mobs
	  if (ch->extract_timer > 0) {
		  if (ch->has_master()) {
			  ch->extract_timer = 0;
		  } else {
			  --(ch->extract_timer);
			  if (!(ch->extract_timer)) {
				  extract_charmice(ch.get(), true);
				  continue;
			  }
		  }
	  }
	  // If the mob has no specproc, do the default actions
	  if (ch->GetEnemy() ||
		  ch->GetPosition() <= EPosition::kStun ||
		  ch->get_wait() > 0 ||
		  AFF_FLAGGED(ch, EAffect::kCharmed) ||
		  AFF_FLAGGED(ch, EAffect::kHold) || AFF_FLAGGED(ch, EAffect::kMagicStopFight) ||
		  AFF_FLAGGED(ch, EAffect::kStopFight) || AFF_FLAGGED(ch, EAffect::kSleep)) {
		  continue;
	  }

	  if (mount::IsHorse(ch)) {
		  if (ch->GetPosition() < EPosition::kFight) {
			  ch->SetPosition(EPosition::kStand);
		  }

		  continue;
	  }

	  if (ch->GetPosition() == EPosition::kSleep && GET_DEFAULT_POS(ch) > EPosition::kSleep) {
		  ch->SetPosition(GET_DEFAULT_POS(ch));
		  act("$n проснул$u.", false, ch.get(), nullptr, nullptr, kToRoom);
	  }

	  if (!AWAKE(ch)) {
		  continue;
	  }

	  max = false;
	  for (const auto vict : world[ch->in_room]->people) {
		  if (ch.get() == vict) {
			  continue;
		  }

		  if (vict->GetEnemy() == ch.get()) {
			  continue;        // Mob is under attack
		  }

		  if (!vict->IsNpc()
			  && sight::CanSee(ch, vict)) {
			  max = true;
		  }
	  }

	  // Mob attemp rest if it is not an angel
	  if (!max && !ch->IsFlagged(EMobFlag::kNoRest) 
		  && !ch->IsFlagged(EMobFlag::kHorde) 
		  && ch->get_hit() < ch->get_real_max_hit() 
		  && !ch->IsFlagged(EMobFlag::kTutelar)
		  && !ch->IsFlagged(EMobFlag::kMentalShadow)
		  && !mount::IsOnHorse(ch.get())
		  && ch->GetPosition() > EPosition::kRest) {
		  act("$n присел$g отдохнуть.", false, ch.get(), nullptr, nullptr, kToRoom);
		  ch->SetPosition(EPosition::kRest);
	  }

	  // Mob continue to default pos if full rested or if it is an angel
	  if ((ch->get_hit() >= ch->get_real_max_hit()
		  && ch->GetPosition() != GET_DEFAULT_POS(ch))
		  || ((ch->IsFlagged(EMobFlag::kTutelar)
			  || ch->IsFlagged(EMobFlag::kMentalShadow))
			  && ch->GetPosition() != GET_DEFAULT_POS(ch))) {
		  switch (GET_DEFAULT_POS(ch)) {
			  case EPosition::kStand: act("$n поднял$u.", false, ch.get(), nullptr, nullptr, kToRoom);
				  ch->SetPosition(EPosition::kStand);
				  break;
			  case EPosition::kSit: act("$n сел$g.", false, ch.get(), nullptr, nullptr, kToRoom);
				  ch->SetPosition(EPosition::kSit);
				  break;
			  case EPosition::kRest: act("$n присел$g отдохнуть.", false, ch.get(), nullptr, nullptr, kToRoom);
				  ch->SetPosition(EPosition::kRest);
				  break;
			  case EPosition::kSleep: act("$n уснул$g.", false, ch.get(), nullptr, nullptr, kToRoom);
				  ch->SetPosition(EPosition::kSleep);
				  break;
			  default: break;
		  }
	  }
	  // continue, if the mob is an angel
	  // если моб ментальная тень или ангел он не должен проявлять активность
	  if ((ch->IsFlagged(EMobFlag::kTutelar))
		  || (ch->IsFlagged(EMobFlag::kMentalShadow))) {
		  continue;
	  }

	  // look at room before moving
	  do_aggressive_mob(ch.get(), false, true);

	  // if mob attack something
	  if (ch->GetEnemy()
		  || ch->get_wait() > 0) {
		  continue;
	  }

	  // Scavenger (picking up objects)
	  // От одного до трех предметов за раз
	  i = number(1, 3);
	  while (i) {
		  npc_scavenge(ch.get());
		  i--;
	  }

	  if (ch->extract_timer == 0) {
		  //чармисы, собирающиеся уходить - не лутят! (Купала)
		  //Niker: LootCR// Start
		  //Не уверен, что рассмотрены все случаи, когда нужно снимать флаги с моба
		  //Реализация для лута и воровства
		  int grab_stuff = false;
		  // Looting the corpses

		  grab_stuff += npc_loot(ch.get());
		  grab_stuff += npc_steal(ch.get());

		  if (grab_stuff) {
			  ch->UnsetFlag(EMobFlag::kAppearsDay);    //Взял из make_horse
			  ch->UnsetFlag(EMobFlag::kAppearsNight);
			  ch->UnsetFlag(EMobFlag::kAppearsFullmoon);
			  ch->UnsetFlag(EMobFlag::kAppearsWinter);
			  ch->UnsetFlag(EMobFlag::kAppearsSpring);
			  ch->UnsetFlag(EMobFlag::kAppearsSummer);
			  ch->UnsetFlag(EMobFlag::kAppearsAutumn);
		  }
		  //Niker: LootCR// End
	  }
	  npc_wield(ch.get());
	  npc_armor(ch.get());

	  if (ch->GetPosition() == EPosition::kStand && NPC_FLAGGED(ch, ENpcFlag::kInvis)) {
		  ch->set_affect(EAffect::kInvisible);
	  }

	  if (ch->GetPosition() == EPosition::kStand && NPC_FLAGGED(ch, ENpcFlag::kMoveFly)) {
		  ch->set_affect(EAffect::kFly);
	  }

	  if (ch->GetPosition() == EPosition::kStand && NPC_FLAGGED(ch, ENpcFlag::kSneaking)) {
		  if (CalcCurrentSkill(ch.get(), ESkill::kSneak, nullptr) >= number(0, 100)) {
			  ch->set_affect(EAffect::kSneak);
		  } else {
			  ch->remove_affect(EAffect::kSneak);
		  }
		  //affect_total(ch.get());
	  }

	  if (ch->GetPosition() == EPosition::kStand && NPC_FLAGGED(ch, ENpcFlag::kDisguising)) {
		  if (CalcCurrentSkill(ch.get(), ESkill::kDisguise, nullptr) >= number(0, 100)) {
			  ch->set_affect(EAffect::kDisguise);
		  } else {
			  ch->remove_affect(EAffect::kDisguise);
		  }

		  //affect_total(ch.get());
	  }

	  door = kBfsError;

	  // Помощник идет на шум драки в соседнюю клетку. Ни своей видимости, ни света в
	  // той клетке мы не спрашиваем: на слух -- значит на слух. Темноту тут когда-то
	  // проверяли, но больше ни один ход моба ее не проверяет (см. блок Mob Movement
	  // ниже), так что помощник просто отказывался выручать там, где любой другой моб
	  // ходит свободно; факел он и так достанет сам, уже на месте, в npc_light.
	  //
	  // Пока драка в своей клетке, помощник из нее не уходит, даже если ударить ему
	  // пока нечем: в темноте цель не видна (sight::MaySee), и раньше он на следующем
	  // же ходу спокойно утопывал по маршруту или куда попало. Теперь стоит и ждет --
	  // осветится комната или подойдет второй такой же.
	  //
	  // Направление, выбранное здесь, старше маршрута: следующие блоки с
	  // GET_DEST/npc_walk и npc_track работают только при door == kBfsError, то есть
	  // когда помогать некому.
	  bool holds_room = false;
	  if (CanRunToHelp(ch.get())) {
		  holds_room = HoldsRoomForHelp(ch.get(), ch->in_room);

		  if (!holds_room) {
			  door = FindHelpDirection(ch.get(),
									   ch->IsFlagged(EMobFlag::kGreatHelper)
										   ? kGreatHelperRange : kHelperRange);
		  }

		  // Пометка "иду на помощь" -- только для kGreatHelper: обычному помощнику идти
		  // некуда, драка у него в соседней клетке и доходит за один шаг.
		  if (ch->IsFlagged(EMobFlag::kGreatHelper)) {
			  if (!holds_room && door != kBfsError) {
				  ch->Temporary.set(ECharExtraFlag::kGoesToHelp);
			  } else {
				  // Либо дошёл (драка в своей клетке), либо помогать больше некому:
				  // цель убили, пока он шёл, или драка кончилась сама.
				  ch->Temporary.unset(ECharExtraFlag::kGoesToHelp);
			  }
		  }
	  }

	  // Отпущенный чармис/наемник (extract_timer) доживает последние тики и исчезнет: по своему
	  // маршруту он не ходит -- уведенный из зоны, он только сыпал "can't find path" в лог.
	  if (!holds_room
		  && GET_DEST(ch) != kNowhere
		  && ch->extract_timer == 0
		  && ch->GetPosition() > EPosition::kFight
		  && door == kBfsError) {
		  npc_group(ch.get());
		  door = npc_walk(ch.get());
	  }

	  if (!holds_room && MEMORY(ch) && door == kBfsError && ch->GetPosition() > EPosition::kFight
		  && GetSkill(ch.get(), ESkill::kTrack)) {
		  door = npc_track(ch.get());
	  }

	  if (door == kBfsAlreadyThere) {
		  do_aggressive_mob(ch.get(), false, true);
		  continue;
	  }

	  // Помощник, стерегущий драку в своей клетке, никуда не идет: door остается
	  // kBfsError, и блок Mob Movement ниже его не пропускает (door >= 0).
	  if (!holds_room && door == kBfsError) {
		  door = number(0, 18);
	  }

	  // Mob Movement
	  if (!ch->IsFlagged(EMobFlag::kSentinel)
		  && ch->GetPosition() == EPosition::kStand
		  && (door >= 0 && door < EDirection::kMaxDirNum)
		  && EXIT(ch, door)
		  && EXIT(ch, door)->to_room() != kNowhere
		  && IsCorrectDirection(ch.get(), door, true, false)
		  && (!IsRoomForbidden(world[EXIT(ch, door)->to_room()]) || ch->IsFlagged(EMobFlag::kIgnoreForbidden))
		  && (!ch->IsFlagged(EMobFlag::kStayZone)
			  || world[EXIT(ch, door)->to_room()]->zone_rn == world[ch->in_room]->zone_rn)
		  && allow_enter(world[EXIT(ch, door)->to_room()], ch.get())) {
		  // После хода нпц уже может не быть, т.к. ушел в дт, я не знаю почему
		  // оно не валится на муд.ру, но на цигвине у меня падало стабильно,
		  // т.к. в ch уже местами мусор после фри-чара // Krodo
		  if (npc_move(ch.get(), door, 1)) {
			  npc_group(ch.get());
			  npc_groupbattle(ch.get());
		  } else {
			  continue;
		  }
	  }
	  npc_light(ch.get());
	  // *****************  Mob Memory
	  if (ch->IsFlagged(EMobFlag::kMemory)
		  && MEMORY(ch)
		  && ch->GetPosition() > EPosition::kSleep
		  && !AFF_FLAGGED(ch, EAffect::kBlind)
		  && !ch->GetEnemy()) {
		  // Find memory in world
		  for (auto names = MEMORY(ch); names && (GET_SPELL_MEM(ch, ESpell::kSummon) > 0
			  || GET_SPELL_MEM(ch, ESpell::kRelocate) > 0); names = names->next) {
			  for (const auto &vict : character_list) {
				  if (names->id == vict->get_uid()
					  && sight::CanSee(ch, vict) && !vict->IsFlagged(EPrf::kNohassle)) {
					  if (GET_SPELL_MEM(ch, ESpell::kSummon) > 0) {
						  CastSpell(ch.get(), vict.get(), nullptr, nullptr, ESpell::kSummon, ESpell::kSummon);
						  break;
					  } else if (GET_SPELL_MEM(ch, ESpell::kRelocate) > 0) {
						  CastSpell(ch.get(), vict.get(), nullptr, nullptr, ESpell::kRelocate, ESpell::kRelocate);
						  break;
					  }
				  }
			  }
		  }
	  }
	  // Add new mobile actions here
	  if (was_in != ch->in_room) {
		  do_aggressive_room(ch.get(), false);
	  }
	}
	double mobact_time = mobact_timer.delta().count();

	// Поиск драки для помощников считаем отдельно: с флагом kGreatHelper моб смотрит на
	// три клетки вокруг, и надо видеть, во что это обходится на весь обход character_list.
	observability::OtelMetrics::RecordHistogram("mob.helper.search.duration", helper_search_time);
	observability::OtelMetrics::RecordHistogram("mob.helper.search.rooms", helper_search_rooms);
	observability::OtelMetrics::RecordHistogram("mob.helper.search.calls", helper_search_calls);

	if (mobact_time > 0.005) {
		log("mobile_activity: processed=%d time=%f helpers=%d help_rooms=%d help_time=%f",
			processed_mobs, mobact_time, helper_search_calls, helper_search_rooms, helper_search_time);
	}
}
ObjData *create_charmice_box(CharData *ch) {
	const auto obj = world_objects.create_blank();

	obj->set_aliases("узелок вещами");
	const std::string descr = std::string("узелок с вещами ") + ch->get_pad(1);
	obj->set_short_description(descr);
	obj->set_description("Туго набитый узел лежит тут.");
	obj->set_ex_description(descr.c_str(), "Кто-то сильно торопился, когда набивал этот узелок.");
	obj->set_PName(grammar::ECase::kNom, "узелок");
	obj->set_PName(grammar::ECase::kGen, "узелка");
	obj->set_PName(grammar::ECase::kDat, "узелку");
	obj->set_PName(grammar::ECase::kAcc, "узелок");
	obj->set_PName(grammar::ECase::kIns, "узелком");
	obj->set_PName(grammar::ECase::kPre, "узелке");
	obj->set_sex(EGender::kMale);
	obj->set_type(EObjType::kContainer);
	obj->set_wear_flags(to_underlying(EWearFlag::kTake));
	obj->set_weight(1);
	obj->set_cost(1);
	obj->set_rent_off(1);
	obj->set_rent_on(1);
	obj->set_timer(9999);

	obj->set_extra_flag(EObjFlag::kNosell);
	obj->set_extra_flag(EObjFlag::kNolocate);
	obj->set_extra_flag(EObjFlag::kNodecay);
	obj->set_extra_flag(EObjFlag::kSwimming);
	obj->set_extra_flag(EObjFlag::kFlying);

	return obj.get();
}

bool drop_mob_objects_to_box(CharData *ch)
{
	std::vector<ObjData *> objects;

	for (int i = 0; i < EEquipPos::kNumEquipPos; ++i)
	{
		if (GET_EQ(ch, i))
		{
			ObjData *obj = UnequipChar(ch, i, CharEquipFlags());
			if (obj)
			{
				remove_otrigger(obj, ch);
				objects.push_back(obj);
			}
		}
	}

	while (ch->carrying)
	{
		ObjData *obj = ch->carrying;
		RemoveObjFromChar(obj);
		objects.push_back(obj);
	}

	if (objects.empty())
	{
		return false;
	}

	ObjData *charmice_box = create_charmice_box(ch);
	for (auto &object : objects)
	{
		// kTicktimer выставляется в PlaceObjToInventory (handler.cpp), когда
		// вещь поднял игрок или его чармис -- "таймер запущен" = вещь игрока.
		// Такое сохраняем в узелок. Интринзик-экипировка моба (флага нет) --
		// уничтожаем, незачем плодить дубли при каждом межсезонье.
		if (object->has_flag(EObjFlag::kTicktimer))
		{
			PlaceObjIntoObj(object, charmice_box);
		}
		else
		{
			ExtractObjFromWorld(object);
		}
	}

	// Если игроцких вещей не было (только мобовский шмот) -- узелок пустой.
	// Пустышку не бросаем и не логируем.
	if (!charmice_box->get_contains())
	{
		ExtractObjFromWorld(charmice_box);
		return false;
	}

	DropObjOnZoneReset(ch, charmice_box, true, false);

	return true;
}

void extract_charmice(CharData *ch, bool on_ground) {
	std::vector<ObjData *> objects;
	for (int i = 0; i < EEquipPos::kNumEquipPos; ++i) {
		if (GET_EQ(ch, i)) {
			ObjData *obj = UnequipChar(ch, i, CharEquipFlags());
			if (obj) {
				remove_otrigger(obj, ch);
				objects.push_back(obj);
			}
		}
	}

	while (ch->carrying) {
		ObjData *obj = ch->carrying;
		RemoveObjFromChar(obj);
		objects.push_back(obj);
	}

	if (!objects.empty()) {
		ObjData *charmice_box = create_charmice_box(ch);
		for (auto &object : objects) {
			PlaceObjIntoObj(object, charmice_box);
		}
		if (on_ground || !ch->get_master()) {
			DropObjOnZoneReset(ch, charmice_box, true, false);
		} else {
			SendMsgToChar(ch->get_master(), "&YВолшебный узелок с вещами появился у вас в инвентаре.&n\r\n");
			PlaceObjToInventory(charmice_box, ch->get_master());
		}
	}
	character_list.AddToExtractedList(ch);
}

} // namespace mob_ai

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
