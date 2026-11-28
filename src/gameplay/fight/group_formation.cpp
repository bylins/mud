/**
 \file group_formation.cpp - a part of the Bylins engine.
 \brief Строй: кривая силы, шанс перехвата и раздача мест по пирамиде.
*/

#include "group_formation.h"

#include <algorithm>
#include <cmath>

namespace group_formation {

double ApplySkillCurve(double strength) {
	if (strength < kKnee) {
		return kKnee - (kKnee - strength) * kBelowKneeFactor;
	}
	return kKnee + (strength - kKnee) * kAboveKneeFactor;
}

double CalcDefence(int saving) {
	return std::abs(saving) / 2.0;
}

double CalcRawChance(double strength, double defence) {
	return kEvenChance + (ApplySkillCurve(strength) - defence) / kPointsPerPercent;
}

double CalcLeaderBonus(double leader_strength) {
	const double quality = std::clamp(CalcRawChance(leader_strength, kLeaderDifficulty),
		static_cast<double>(kMinChance), static_cast<double>(kMaxChance));
	return (quality - kLeaderPivot) / kLeaderDivider;
}

int CalcChance(double strength, double defence, double leader_bonus) {
	const double chance = CalcRawChance(strength, defence) + leader_bonus;
	return std::clamp(static_cast<int>(std::lround(chance)), kMinChance, kMaxChance);
}

std::vector<int> AssignCover(const std::vector<Member> &members) {
	const int amount = static_cast<int>(members.size());
	std::vector<int> cover(amount, kNoCover);

	std::vector<int> formation;
	std::vector<int> behind;
	for (int i = 0; i < amount; ++i) {
		const auto &member = members[i];
		if (member.excluded) {
			continue;
		}
		if (member.in_formation) {
			formation.push_back(i);
		} else if (!member.personally_protected) {
			behind.push_back(i);
		}
	}

	// Пирамида: дружинники раньше прочих, внутри -- по "спасти", затем по запасу жизни.
	std::stable_sort(formation.begin(), formation.end(), [&members](int a, int b) {
		const auto &lhs = members[a];
		const auto &rhs = members[b];
		if (lhs.is_guard != rhs.is_guard) {
			return lhs.is_guard;
		}
		if (lhs.rescue != rhs.rescue) {
			return lhs.rescue > rhs.rescue;
		}
		return lhs.max_hp > rhs.max_hp;
	});
	// За спиной первыми закрывают самых хрупких: не хватит мест -- без строя останутся
	// самые крепкие.
	std::stable_sort(behind.begin(), behind.end(), [&members](int a, int b) {
		return members[a].max_hp < members[b].max_hp;
	});

	auto next = behind.begin();
	for (const int skirmisher : formation) {
		const int capacity = members[skirmisher].is_guard ? kGuardCoverCapacity : kOtherCoverCapacity;
		for (int taken = 0; taken < capacity && next != behind.end(); ++taken, ++next) {
			cover[*next] = skirmisher;
		}
	}
	return cover;
}

} // namespace group_formation

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
