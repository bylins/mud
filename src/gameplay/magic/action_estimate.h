/**
 \file action_estimate.h - a part of the Bylins engine.
 \brief What a spell's or an affect's actions would do, for a few typical casters.
 \details Shown by the Vedun editor so a builder sees the effect of the numbers they type. Every
          amount comes from the same functions the cast stages use (DamageAmount, PointsAmount,
          ComputeApplyModifier, CalcDurationForSkill, DispelThreshold, Area::TargetsForDice), so the
          estimate follows any change of the formulas. What depends on the target (saves, element
          resistance, magic resist, sanctuary and other wards) or on the caster's gear is left out,
          and so is whatever a code handler does.
*/

#ifndef BYLINS_SRC_GAMEPLAY_MAGIC_ACTION_ESTIMATE_H_
#define BYLINS_SRC_GAMEPLAY_MAGIC_ACTION_ESTIMATE_H_

#include "gameplay/abilities/talents_actions.h"
#include "utils/parser_wrapper.h"

#include <string>
#include <vector>

namespace action_estimate {

struct Caster {
	int stat{0};
	int skill{0};
};

struct Inputs {
	std::vector<Caster> casters;
	// The typical range is mean -/+ spread standard deviations of the noise.
	double spread{1.0};
	// Assumed inputs of a chained action (base= an earlier action's result): amounts for
	// damage/points/tag, affect counts for affects/dispelled.
	std::vector<int> chain_amounts;
	std::vector<int> chain_affects;
	// The roll of an affect that has no spell of its own name.
	const talents_actions::Roll *fallback_roll{nullptr};
};

// Whether `element` (a <spell>, or an <affect> of affects.xml/room_affects.xml/obj_affects.xml) has
// anything to estimate: actions or stat applies.
[[nodiscard]] bool HasEstimate(parser_wrapper::DataNode element);

// The estimate as text for the editor (with colour codes), read from `element` as it is now, so
// unsaved edits count.
[[nodiscard]] std::string Estimate(parser_wrapper::DataNode element, const Inputs &inputs);

} // namespace action_estimate

#endif // BYLINS_SRC_GAMEPLAY_MAGIC_ACTION_ESTIMATE_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
