/**
\file luck.cpp - a part of the Bylins engine.
\brief Удача: ее величина, состязание удачи и проверка удачи при умении.
*/

#include "luck.h"

#include "engine/entities/char_data.h"
#include "utils/random.h"

namespace luck {

int Value(const CharData *ch) {
	return GetRealCha(ch) / 2 + GET_MORALE(ch);
}

bool Contest(const CharData *actor, const CharData *rival) {
	return Contest(Value(actor), Value(rival));
}

bool Contest(const int actor_luck, const int rival_luck) {
	const int forced = number(1, 100);
	if (forced <= kContestForcedPercent) {
		return true;
	}
	if (forced > 100 - kContestForcedPercent) {
		return false;
	}
	if (actor_luck > 0 && rival_luck > 0) {
		return (number(0, actor_luck) - number(0, rival_luck)) >= 0;
	}
	if (actor_luck <= 0 && rival_luck <= 0) {
		return actor_luck >= rival_luck;
	}
	return actor_luck > 0;
}

ESkillTestResult SkillTest(const CharData *ch, const CharData *vict) {
	const int roll = number(1, 100);
	const bool critical_success = roll <= kSkillTestCriticalPercent;
	const bool critical_fail = roll > 100 - kSkillTestCriticalPercent;
	if (!critical_success && !critical_fail) {
		return ESkillTestResult::kSuccess;
	}
	const bool actor_wins = Contest(Value(ch), vict ? Value(vict) : 0);
	if (critical_success && actor_wins) {
		return ESkillTestResult::kCriticalSuccess;
	}
	if (critical_fail && !actor_wins) {
		return ESkillTestResult::kFail;
	}
	return ESkillTestResult::kSuccess;
}

} // namespace luck

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
