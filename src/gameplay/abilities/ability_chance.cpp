/**
 \file ability_chance.cpp - a part of the Bylins engine.
 \brief Шанс броска способности против защиты цели.
*/

#include "ability_chance.h"

#include <algorithm>
#include <cmath>

namespace abilities::chance {

double ApplySkillCurve(double strength) {
	if (strength < kKnee) {
		return kKnee - (kKnee - strength) * kBelowKneeFactor;
	}
	return kKnee + (strength - kKnee) * kAboveKneeFactor;
}

int CalcDefence(int saving) {
	return std::max(0, -saving) / 2;
}

double CalcRawChance(double strength, double defence) {
	return kEvenChance + (ApplySkillCurve(strength) - defence) / kPointsPerPercent;
}

int CalcChance(double strength, double defence, double bonus) {
	const double chance = CalcRawChance(strength, defence) + bonus;
	return std::clamp(static_cast<int>(std::lround(chance)), kMinChance, kMaxChance);
}

} // namespace abilities::chance

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
