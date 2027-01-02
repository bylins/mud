/**
\file timed_abilities.h - a part of the Bylins engine.
\brief Per-character timers for feats and skills (timed talents).
\details issue.handler-cleaning (Bucket 5): relocated from handler.h/handler.cpp. The feat
 and skill variants remain duplicated on purpose -- they are meant to collapse once the
 unified abilities system lands; not reworked here.
*/

#ifndef BYLINS_SRC_GAMEPLAY_ABILITIES_TIMED_ABILITIES_H_
#define BYLINS_SRC_GAMEPLAY_ABILITIES_TIMED_ABILITIES_H_

#include <ctime>

#include "gameplay/abilities/feats.h"   // TimedFeat, EFeat
#include "gameplay/skills/skills.h"     // TimedSkill, ESkill

class CharData;

const int kSecsPerPlayerTimed = 1;

void ImposeTimedFeat(CharData *ch, TimedFeat *timed);
// The delay comes from the feat's <timed base> in feats.xml. Without one it is a mistake in the file:
// logged, and the longest delay (kHoursPerDay) is imposed so the feat cannot be spammed.
void ImposeTimedFeat(CharData *ch, EFeat feat);
int IsTimedByFeat(CharData *ch, EFeat feat);
void ImposeTimedSkill(CharData *ch, TimedSkill *timed);
int IsTimedBySkill(CharData *ch, ESkill id);

// При просмотре книги не удаляем истёкшие таймеры персонажа.
[[nodiscard]] int PreviewFeatTime(const CharData* ch, EFeat feat, std::time_t now);
[[nodiscard]] int PreviewSkillCharges(CharData* ch, ESkill skill, std::time_t now);

// issue.magus-veil: charge-based skills (Warcry, Turn Undead) share one daily timer: each use adds
// SkillChargeHours to it and is refused once the timer would pass kHoursPerDay. Returns the hours one use
// costs `ch`, or 0 if `skill` is not charge-based.
[[nodiscard]] int SkillChargeHours(CharData *ch, ESkill skill);
// Uses of a charge-based skill `ch` has left right now (0 for a skill that is not charge-based).
[[nodiscard]] int SkillChargesLeft(CharData *ch, ESkill skill);
// Gives back `count` uses of a charge-based skill: moves its timer back by count uses, clearing it when it
// would end in the past. Returns how many charges became available (0 if the skill is not charge-based or
// nothing was spent).
int RestoreSkillCharges(CharData *ch, ESkill skill, int count);

// issue.magus-veil: a feat with <timed base= charges="N"/> in feats.xml can be used N times in a row (see
// feat_timer.h). Uses left now; 0 for a feat without a <timed base>. A plain timed feat has one charge.
[[nodiscard]] int FeatChargesLeft(CharData *ch, EFeat feat);
// Spends one use: adds the feat's delay to its timer. Returns false and changes nothing if none is left.
bool SpendFeatCharge(CharData *ch, EFeat feat);
// #4520: minutes until the next use of a charge-based feat comes back; 0 when all are there.
[[nodiscard]] int FeatNextChargeIn(CharData *ch, EFeat feat);
// Gives back up to `count` uses of a charge-based feat (moves its timer back by count delays); returns how
// many uses actually came back.
int RestoreFeatCharges(CharData *ch, EFeat feat, int count);

#endif // BYLINS_SRC_GAMEPLAY_ABILITIES_TIMED_ABILITIES_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
