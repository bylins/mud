#include "gtest/gtest.h"

#include "gameplay/magic/lua_manual_dispatcher.h"
#include "gameplay/magic/magic.h"

TEST(LuaManualDispatcher, EmptyRegistrySelectsCppFallback) {
	ActionContext ctx(nullptr, ESpell::kUndefined, 0, {});
	const auto result = LuaManualDispatcher::Run("SpellCreateWater", ctx);

#if defined(WITH_LUAJIT_PROTOTYPE)
	EXPECT_EQ(ELuaManualStatus::kNotFound, result.status);
#else
	EXPECT_EQ(ELuaManualStatus::kUnavailable, result.status);
#endif
	EXPECT_EQ(EStageResult::kSuccess, result.stage_result);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
