#include "gtest/gtest.h"

#include "gameplay/magic/lua_manual_dispatcher.h"
#include "gameplay/magic/magic.h"

#include "engine/scripting/lua/lua_script_engine.h"

#include <chrono>
#include <filesystem>
#include <fstream>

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

TEST(LuaManualRegistry, MesonSmallWorldIncludesHandlerDirectory) {
	if (!std::filesystem::exists("small")) {
		GTEST_SKIP() << "small world was not requested for this build";
	}
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/README.md"));
}

#if defined(WITH_LUAJIT_PROTOTYPE)

class LuaManualRegistryTest : public testing::Test {
 protected:
	void SetUp() override {
		const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
		directory_ = std::filesystem::temp_directory_path()
				/ ("bylins-lua-manual-registry-" + std::to_string(unique));
		std::filesystem::create_directories(directory_);
	}

	void TearDown() override {
		std::filesystem::remove_all(directory_);
		auto empty = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
		ASSERT_TRUE(empty.success) << empty.error;
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(empty.candidate));
	}

	void Write(const std::string &name, const std::string &source) const {
		std::ofstream output(directory_ / name, std::ios::binary);
		ASSERT_TRUE(output) << name;
		output << source;
		ASSERT_TRUE(output) << name;
	}

	std::filesystem::path directory_;
};

TEST_F(LuaManualRegistryTest, CompilesCachesAndExecutesHandler) {
	Write("TestSuccess.lua", "return function(ctx) return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	ASSERT_EQ(std::vector<std::string>{"TestSuccess"}, loaded.handler_names);
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));
	EXPECT_EQ(std::vector<std::string>{"TestSuccess"},
			lua_scripting::LuaScriptEngine::SpellHandlerNames());
	EXPECT_TRUE(IsManualHandlerRegistered("TestSuccess"));
	EXPECT_TRUE(IsManualHandlerRegistered("SpellCreateWater"));
	std::filesystem::remove(directory_ / "TestSuccess.lua");

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("TestSuccess", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, LuaHandlerTakesPriorityOverSameNamedCppHandler) {
	Write("SpellCreateWater.lua", "return function(ctx) return false end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	ActionContext ctx(nullptr, ESpell::kUndefined, 0, {});
	const auto result = LuaManualDispatcher::Run("SpellCreateWater", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kBreak, result.stage_result);
}

TEST_F(LuaManualRegistryTest, MapsBreakResult) {
	Write("TestBreak.lua", "return function(ctx) return 'break' end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("TestBreak", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_FALSE(result.success);
}

TEST_F(LuaManualRegistryTest, RuntimeErrorDoesNotBecomeNotFound) {
	Write("TestError.lua", "return function(ctx) error('stage2 runtime failure') end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("TestError", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, InstructionBudgetStopsHandler) {
	Write("TestBudget.lua", "return function(ctx) while true do end end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("TestBudget", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, InvalidReloadPreservesPreviousRegistry) {
	Write("Working.lua", "return function(ctx) return true end\n");
	auto working = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(working.success) << working.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(working.candidate));

	Write("Broken.lua", "return function(\n");
	const auto broken = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	EXPECT_FALSE(broken.success);
	EXPECT_NE(std::string::npos, broken.error.find("Broken.lua"));
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("Working", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
}

TEST_F(LuaManualRegistryTest, RejectsCaseInsensitiveDuplicateNames) {
	Write("Duplicate.lua", "return function(ctx) return true end\n");
	Write("duplicate.lua", "return function(ctx) return true end\n");
	std::error_code error;
	if (std::filesystem::equivalent(directory_ / "Duplicate.lua", directory_ / "duplicate.lua", error)) {
		GTEST_SKIP() << "filesystem is case-insensitive";
	}
	ASSERT_FALSE(error) << error.message();
	const auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	EXPECT_FALSE(loaded.success);
	EXPECT_NE(std::string::npos, loaded.error.find("case-insensitive"));
}

TEST_F(LuaManualRegistryTest, RejectsInvalidHandlerName) {
	Write("invalid-name.lua", "return function(ctx) return true end\n");
	const auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	EXPECT_FALSE(loaded.success);
	EXPECT_NE(std::string::npos, loaded.error.find("invalid Lua manual handler name"));
}

TEST_F(LuaManualRegistryTest, RejectsMissingEntrypoint) {
	Write("NoEntrypoint.lua", "return true\n");
	const auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	EXPECT_FALSE(loaded.success);
	EXPECT_NE(std::string::npos, loaded.error.find("must return a function"));
}

#endif // WITH_LUAJIT_PROTOTYPE

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
