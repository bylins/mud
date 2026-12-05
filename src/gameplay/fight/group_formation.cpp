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

int CalcCatchCapacity(const std::vector<Member> &members, const Formation &formation) {
	int capacity = 0;
	for (const int skirmisher : formation.skirmishers) {
		if (members[skirmisher].takes_grip) {
			capacity += Capacity(members[skirmisher]);
		}
	}
	return capacity;
}

int PickSkirmisher(const std::vector<Member> &members, const Formation &formation, int roll) {
	int last = -1;
	for (const int skirmisher : formation.skirmishers) {
		if (!members[skirmisher].takes_grip) {
			continue;
		}
		last = skirmisher;
		roll -= Capacity(members[skirmisher]);
		if (roll <= 0) {
			return skirmisher;
		}
	}
	return last;
}

int CalcGripCapacity(const GripHolder &holder) {
	if (!holder.able) {
		return 0;
	}
	if (!holder.in_formation) {
		return kOutsideGripCapacity;
	}
	return holder.is_guard ? kGuardGripCapacity : kOtherGripCapacity;
}

int CalcGripWeight(bool is_boss, bool is_tank) {
	if (is_boss) {
		return kBossGripWeight;
	}
	return is_tank ? kTankGripWeight : kNormalGripWeight;
}

std::vector<bool> AssignGrip(const std::vector<int> &weights, const GripHolder &holder) {
	std::vector<bool> held(weights.size(), false);
	const int capacity = CalcGripCapacity(holder);
	if (capacity <= 0) {
		return held;
	}
	if (!holder.in_formation) {
		if (!held.empty()) {
			held[0] = true;
		}
		return held;
	}
	int used = 0;
	for (std::size_t i = 0; i < weights.size(); ++i) {
		if (used + weights[i] <= capacity) {
			held[i] = true;
			used += weights[i];
		}
	}
	return held;
}

int CalcGripUsed(const std::vector<int> &weights, const std::vector<bool> &held) {
	int used = 0;
	for (std::size_t i = 0; i < weights.size() && i < held.size(); ++i) {
		if (held[i]) {
			used += weights[i];
		}
	}
	return used;
}

int CalcHeldSwitchChance(int intelligence) {
	if (intelligence < 10) {
		return 10;
	}
	if (intelligence < 30) {
		return 15;
	}
	if (intelligence < 40) {
		return 20;
	}
	return 25;
}

int CalcGripLoadPenalty(int attackers) {
	return std::min(100, kGripLoadPenalty * std::max(0, attackers - 1));
}

bool HoldsUnderLoad(int attackers, int roll) {
	return roll > CalcGripLoadPenalty(attackers);
}

double CalcHolderKeepChance(int roll_chance, int attackers) {
	return roll_chance * (100 - CalcGripLoadPenalty(attackers)) / 100.0;
}

int SwitchOptions::TotalWeight() const {
	int total = 0;
	for (const int weight : weights) {
		total += weight;
	}
	return total;
}

int SwitchOptions::Pick(int roll) const {
	for (std::size_t i = 0; i < candidates.size(); ++i) {
		roll -= weights[i];
		if (roll <= 0) {
			return candidates[i];
		}
	}
	return candidates.empty() ? -1 : candidates.back();
}

int CalcSwitchWeight(ECharClass char_class) {
	switch (char_class) {
		case ECharClass::kGuard: return kGuardSwitchWeight;
		case ECharClass::kWarrior:
		case ECharClass::kPaladine: return kHeavySwitchWeight;
		case ECharClass::kRanger:
		case ECharClass::kVigilant: return kLineSwitchWeight;
		case ECharClass::kAssasine:
		case ECharClass::kThief:
		case ECharClass::kMerchant:
		case ECharClass::kMagus: return kLightFighterSwitchWeight;
		default: return kCasterSwitchWeight;
	}
}

SwitchOptions ChooseSwitchOptions(const std::vector<SwitchCandidate> &candidates, int here, bool held) {
	SwitchOptions options;
	const int count = static_cast<int>(candidates.size());
	for (int i = 0; i < count; ++i) {
		if (candidates[i].attackers == 0) {
			options.candidates.push_back(i);
			options.weights.push_back(candidates[i].weight);
		}
	}
	if (!options.candidates.empty()) {
		options.step = ESwitchStep::kUnattacked;
		return options;
	}
	for (int i = 0; i < count; ++i) {
		if (candidates[i].takes_grip) {
			options.candidates.push_back(i);
			options.weights.push_back(1);
		}
	}
	if (!options.candidates.empty()) {
		options.step = ESwitchStep::kFreeGrip;
		return options;
	}
	if (held) {
		return options;
	}
	for (int i = 0; i < count; ++i) {
		if (!candidates[i].caster && candidates[i].attackers <= here - kLessCrowdedMargin) {
			options.candidates.push_back(i);
			options.weights.push_back(1);
		}
	}
	if (!options.candidates.empty()) {
		options.step = ESwitchStep::kLessCrowded;
	}
	return options;
}

} // namespace group_formation

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
