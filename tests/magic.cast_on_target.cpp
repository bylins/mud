#include "char.utilities.hpp"

#include "gameplay/magic/magic.h"
#include "gameplay/magic/magic_internal.h"

#include <gtest/gtest.h>

#include <algorithm>

// One ActionContext walks every target of an area cast. CastDamage marks a kill in
// ctx.is_vict_dead and nobody cleared it, so once the first target died every later target of
// the same cast was treated as dead too: no alter-obj stage, no end-of-cast reaction, and the
// cast reported kTargetDied. CastOnTarget must judge each target on its own.
TEST(CastOnTarget, PreviousTargetDeathDoesNotMarkNextTargetDead) {
	test_utils::CharacterBuilder builder;
	builder.create_new();
	auto caster = builder.get();
	builder.create_new();
	auto next_target = builder.get();

	ActionContext ctx(caster.get(), ESpell::kUndefined, 1, {});
	ctx.is_vict_dead = true;   // left over from the previous target of this cast
	ctx.cvict = next_target.get();

	const auto result = CastOnTarget(ctx, /*is_entry=*/false);

	EXPECT_EQ(ECastResult::kSuccess, result);
	EXPECT_FALSE(ctx.is_vict_dead);
	EXPECT_NE(ctx.reactions.end(), std::find(ctx.reactions.begin(), ctx.reactions.end(), next_target.get()))
		<< "a live target must still answer the cast";
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
