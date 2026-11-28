/**
 \file group_formation.cpp - a part of the Bylins engine.
 \brief Строй: емкость, равное покрытие тех, кто за спиной, и выбор принимающего удар.
*/

#include "group_formation.h"

#include "gameplay/abilities/ability_chance.h"

#include <algorithm>

namespace group_formation {

namespace {

int Capacity(const Member &member) {
	return member.is_guard ? kGuardCoverCapacity : kOtherCoverCapacity;
}

} // namespace

double CalcLeaderBonus(double leader_strength) {
	const double quality = std::clamp(abilities::chance::CalcRawChance(leader_strength, kLeaderDifficulty),
		static_cast<double>(abilities::chance::kMinChance), static_cast<double>(abilities::chance::kMaxChance));
	return (quality - kLeaderPivot) / kLeaderDivider;
}

double CalcFormationBonus(int skirmishers) {
	if (skirmishers <= 0) {
		return 0.0;
	}
	return kFormationChanceBonus + kFormationStepBonus * (skirmishers - 1);
}

bool IsBehind(const Member &member) {
	return !member.excluded && !member.in_formation && !member.personally_protected;
}

Formation Summarize(const std::vector<Member> &members) {
	Formation formation;
	for (int i = 0; i < static_cast<int>(members.size()); ++i) {
		const auto &member = members[i];
		if (member.excluded) {
			continue;
		}
		if (member.in_formation) {
			formation.skirmishers.push_back(i);
			formation.capacity += Capacity(member);
		} else if (IsBehind(member)) {
			++formation.behind;
		}
	}
	return formation;
}

int CalcCoverage(const Formation &formation) {
	if (formation.behind == 0 || formation.capacity == 0) {
		return 0;
	}
	return std::min(100, formation.capacity * 100 / formation.behind);
}

int PickSkirmisher(const std::vector<Member> &members, const Formation &formation, int roll) {
	for (const int skirmisher : formation.skirmishers) {
		roll -= Capacity(members[skirmisher]);
		if (roll <= 0) {
			return skirmisher;
		}
	}
	return formation.skirmishers.empty() ? -1 : formation.skirmishers.back();
}

} // namespace group_formation

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
