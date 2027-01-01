/**
\file timed_abilities.cpp - a part of the Bylins engine.
\brief Per-character timers for feats and skills (timed talents).
\details issue.handler-cleaning (Bucket 5): moved verbatim from handler.cpp. The feat and
 skill variants are still duplicated; that duplication is intended to disappear when the
 unified abilities system replaces separate feats/skills -- not reworked here to keep the
 handler cleanup separate from a mechanics change.
*/

#include "timed_abilities.h"

#include "engine/entities/char_data.h"
#include "engine/db/global_objects.h"       // MUD::Feats()
#include "gameplay/abilities/feats.h"
#include "gameplay/core/remort.h"
#include "gameplay/mechanics/weather.h"     // kHoursPerDay
#include "gameplay/skills/skills.h"
#include "gameplay/magic/spells.h"        // kHoursPerWarcry, kHoursPerTurnUndead
#include "utils/utils.h"

#include <ctime>

template <class TalentId>
int GetTalentTimerMod(CharData *ch, TalentId id) {
	// ABYRVALG Тут нужен цикл по способностям _персонажа_, но в настоящий момнет это невозможно из-за особенностей
	// реализации конйтенера способносткй у персонажа.
	int mod{0};
	for (const auto &feat : MUD::Feats()) {
		if (CanUseFeat(ch, feat.GetId())) {
			mod += feat.effects.GetTimerMod(id);
		}
	}
	return mod;
}

void ImposeTimedFeat(CharData *ch, TimedFeat *timed) {
	ch->timed_feat[timed->feat] = std::max(time(0) + 60, time(0) + timed->time * 60 + GetTalentTimerMod(ch, timed->feat) * kSecsPerMudHour / kSecsPerPlayerTimed);
}

void ImposeTimedFeat(CharData *ch, EFeat feat) {
	TimedFeat timed;
	timed.feat = feat;
	const auto *timer = MUD::Feat(feat).GetTimer();
	if (timer && timer->has_base) {
		timed.time = static_cast<ubyte>(timer->CalcDelay(remort::GetRealRemort(ch)));
	} else {
		err_log("Feat [%s] has no <timed base> in feats.xml, imposing %d hours.",
				NAME_BY_ITEM<EFeat>(feat).c_str(), kHoursPerDay);
		timed.time = kHoursPerDay;
	}
	ImposeTimedFeat(ch, &timed);
}

void ExpireTimedFeat(CharData *ch, EFeat feat) {
	if (ch->timed_feat.empty()) {
		log("SYSERR: timed_feat_from_char(%s) when no timed...", GET_NAME(ch));
		return;
	}

	ch->timed_feat.erase(feat);
}

namespace {
// Неполная минута тоже стоит одного игрового часа.
int TimerHoursLeft(std::time_t until, std::time_t now)
{
	return until <= now ? 0 : static_cast<int>((until - now - 1) / 60 + 1);
}

template <typename Timers, typename Id>
int PreviewTimer(const Timers& timers, Id id, std::time_t now)
{
	const auto it = timers.find(id);
	return it == timers.end() ? 0 : TimerHoursLeft(it->second, now);
}
}  // namespace

int PreviewFeatTime(const CharData* ch, EFeat feat, std::time_t now)
{
	return PreviewTimer(ch->timed_feat, feat, now);
}

int IsTimedByFeat(CharData *ch, EFeat feat) {
	const auto it = ch->timed_feat.find(feat);
	if (it == ch->timed_feat.end())
	{
		return 0;
	}
	const int left = TimerHoursLeft(it->second, time(nullptr));
	if (!left)
	{
		ch->timed_feat.erase(it);
	}
	return left;
}

/**
 * Insert an TimedSkill in a char_data structure
 */
void ImposeTimedSkill(CharData *ch, struct TimedSkill *timed) {
	ch->timed_skill[timed->skill] = std::max(time(0) + 60, time(0) + timed->time * 60 + GetTalentTimerMod(ch, timed->skill) * kSecsPerMudHour / kSecsPerPlayerTimed);
//	mudlog(fmt::format("Время установлено {} count {}", ch->timed_skill[timed->skill], timed->time));
}

void ExpireTimedSkill(CharData *ch, ESkill skill) {
	if (ch->timed_skill.empty()) {
		log("SYSERR: ExpireTimedSkill(%s) when no timed...", GET_NAME(ch));
		// core_dump();
		return;
	}

	ch->timed_skill.erase(skill);
}

int IsTimedBySkill(CharData *ch, ESkill id) {
	const auto it = ch->timed_skill.find(id);
	if (it == ch->timed_skill.end())
	{
		return 0;
	}
	const int left = TimerHoursLeft(it->second, time(nullptr));
	if (!left)
	{
		ch->timed_skill.erase(it);
	}
	return left;
}

namespace {

// The delay one use of `feat` costs `ch`, or 0 if the feat has no <timed base>.
int FeatChargeDelay(CharData *ch, EFeat feat) {
	const auto *timer = MUD::Feat(feat).GetTimer();
	if (!timer || !timer->has_base) {
		return 0;
	}
	return timer->CalcDelay(remort::GetRealRemort(ch));
}

}  // namespace

int FeatChargesLeft(CharData *ch, EFeat feat) {
	const auto *timer = MUD::Feat(feat).GetTimer();
	if (!timer) {
		return 0;
	}
	return timer->ChargesLeft(remort::GetRealRemort(ch), IsTimedByFeat(ch, feat));
}

int FeatNextChargeIn(CharData *ch, EFeat feat) {
	const auto *timer = MUD::Feat(feat).GetTimer();
	if (!timer) {
		return 0;
	}
	return timer->NextChargeIn(remort::GetRealRemort(ch), IsTimedByFeat(ch, feat));
}

bool SpendFeatCharge(CharData *ch, EFeat feat) {
	if (FeatChargesLeft(ch, feat) <= 0) {
		return false;
	}
	TimedFeat timed;
	timed.feat = feat;
	timed.time = static_cast<ubyte>(IsTimedByFeat(ch, feat) + FeatChargeDelay(ch, feat));
	ImposeTimedFeat(ch, &timed);
	return true;
}

int RestoreFeatCharges(CharData *ch, EFeat feat, int count) {
	const int delay = FeatChargeDelay(ch, feat);
	if (delay <= 0 || count <= 0) {
		return 0;
	}
	const auto it = ch->timed_feat.find(feat);
	if (it == ch->timed_feat.end()) {
		return 0;
	}
	const int before = FeatChargesLeft(ch, feat);
	// One "hour" of the feat timer is 60 real seconds (see ImposeTimedFeat / IsTimedByFeat).
	const time_t back = static_cast<time_t>(count) * delay * 60;
	if (it->second - back <= time(0)) {
		ch->timed_feat.erase(it);
	} else {
		it->second -= back;
	}
	return FeatChargesLeft(ch, feat) - before;
}

int SkillChargeHours(CharData *ch, ESkill skill) {
	switch (skill) {
		case ESkill::kWarcry:
			return kHoursPerWarcry;
		case ESkill::kTurnUndead:
			return std::max(1, kHoursPerTurnUndead - (CanUseFeat(ch, EFeat::kExorcist) ? 2 : 0));
		default:
			return 0;
	}
}

static int ChargesForHours(int per_use, int hours)
{
	return per_use > 0 ? std::max(0, kHoursPerDay - hours) / per_use : 0;
}

int PreviewSkillCharges(CharData* ch, ESkill skill, std::time_t now)
{
	return ChargesForHours(SkillChargeHours(ch, skill), PreviewTimer(ch->timed_skill, skill, now));
}

int SkillChargesLeft(CharData* ch, ESkill skill)
{
	const int per_use = SkillChargeHours(ch, skill);
	if (per_use <= 0)
	{
		return 0;
	}
	return ChargesForHours(per_use, IsTimedBySkill(ch, skill));
}

int RestoreSkillCharges(CharData *ch, ESkill skill, int count) {
	const int per_use = SkillChargeHours(ch, skill);
	if (per_use <= 0 || count <= 0) {
		return 0;
	}
	const auto it = ch->timed_skill.find(skill);
	if (it == ch->timed_skill.end()) {
		return 0;
	}
	const int before = SkillChargesLeft(ch, skill);
	// One "hour" of the skill timer is 60 real seconds (see ImposeTimedSkill / IsTimedBySkill).
	const time_t back = static_cast<time_t>(count) * per_use * 60;
	if (it->second - back <= time(0)) {
		ch->timed_skill.erase(it);
	} else {
		it->second -= back;
	}
	return SkillChargesLeft(ch, skill) - before;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
