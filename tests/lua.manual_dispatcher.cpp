#include "gtest/gtest.h"

#include "gameplay/magic/lua_manual_dispatcher.h"
#include "gameplay/magic/magic.h"
#include "gameplay/magic/magic_internal.h"
#include "gameplay/mechanics/condition.h"
#include "gameplay/mechanics/liquid.h"

#include "engine/db/obj_prototypes.h"
#include "engine/db/world_objects.h"
#include "engine/db/world_characters.h"
#include "engine/entities/obj_data.h"
#include "engine/scripting/lua/lua_script_engine.h"
#include "gameplay/mechanics/inventory.h"
#include "simulator/character_builder.h"
#include "utils/utils.h"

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
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellCreateWater.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellIdentify.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellFullIdentify.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellFear.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellEnergydrain.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellTeleport.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellRecall.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellRelocate.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellControlWeather.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellPortal.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellSummon.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellLocateObject.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellAnimateDead.lua"));
	EXPECT_TRUE(std::filesystem::exists("small/cfg/spells/lua/SpellResurrection.lua"));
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
		for (const auto &object : objects_) {
			if (object->get_carried_by()) {
				RemoveObjFromChar(object.get());
			}
			world_objects.remove(object);
		}
		objects_.clear();
		world_objects.purge();
		for (const auto &character : characters_) {
			character_list.remove(character);
		}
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

	CharData *MakeCharacter(long uid, const std::string &name) {
		simulator::CharacterBuilder builder;
		builder.create_new();
		auto character = builder.get();
		character->SetNpcAttribute(false);
		character->set_uid(uid);
		character->set_name(name.c_str());
		character_list.push_front(character);
		characters_.push_back(character);
		return character.get();
	}

	ObjData *MakeObject() {
		if (obj_proto.size() == 0) {
			auto prototype = std::make_shared<CObjectPrototype>(1);
			obj_proto.add(prototype, 1);
			obj_proto.zone(0, static_cast<std::size_t>(-1));
		}
		auto object = world_objects.create_from_prototype_by_rnum(0);
		objects_.push_back(object);
		return object.get();
	}

	std::filesystem::path PilotDirectory() const {
		return std::filesystem::path(__FILE__).parent_path().parent_path()
				/ "lib.template/cfg/spells/lua";
	}

	std::filesystem::path directory_;
	std::vector<CharData::shared_ptr> characters_;
	std::vector<ObjData::shared_ptr> objects_;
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

TEST_F(LuaManualRegistryTest, PilotCanBeHotReloadedAndRemovedForFallback) {
	Write("SpellCreateWater.lua", "return function(ctx) return false end\n");
	auto first = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(first.success) << first.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(first.candidate));
	ActionContext ctx(nullptr, ESpell::kCreateWater, 0, {});
	auto result = LuaManualDispatcher::Run("SpellCreateWater", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kBreak, result.stage_result);

	Write("SpellCreateWater.lua", "return function(ctx) return true end\n");
	auto second = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(second.success) << second.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(second.candidate));
	result = LuaManualDispatcher::Run("SpellCreateWater", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kSuccess, result.stage_result);

	std::filesystem::remove(directory_ / "SpellCreateWater.lua");
	auto empty = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(empty.success) << empty.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(empty.candidate));
	result = LuaManualDispatcher::Run("SpellCreateWater", ctx);
	EXPECT_EQ(ELuaManualStatus::kNotFound, result.status);
	EXPECT_EQ(EStageResult::kSuccess, RunCppManualHandler("SpellCreateWater", ctx));
}

TEST_F(LuaManualRegistryTest, ExposesSpellContextAndReturnsValidatedOutputs) {
	Write("ContextAbi.lua", R"(
return function(ctx)
	if ctx.spellId ~= 17 or ctx.level ~= 23 or ctx.baseLevel ~= 19 then return false end
	if ctx.argument ~= "test argument" or ctx.potency ~= 42.5 then return false end
	if ctx.areaCoefficient ~= 0.75 or ctx.isEntryAction ~= false then return false end
	if not ctx.event.valid or ctx.event.trigger ~= 4 or ctx.event.amount ~= 91 then return false end
	if ctx.event.skill ~= 8 or ctx.event.pointsCategory ~= 3 then return false end
	if ctx.caster ~= nil or ctx.cvict ~= nil or ctx.ovict ~= nil or ctx.rvict ~= nil then return false end
	ctx.tickDuration = 7
	ctx.triggerReturn = 0
	return "success"
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	lua_scripting::LuaSpellContext ctx;
	ctx.spell_id = 17;
	ctx.level = 23;
	ctx.base_level = 19;
	ctx.argument = "test argument";
	ctx.potency = 42.5;
	ctx.area_coefficient = 0.75;
	ctx.is_entry_action = false;
	ctx.event = {true, 4, 91, 0, 8, 0, 3};
	ctx.tick_duration = 2;
	ctx.trigger_return = 1;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("ContextAbi", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(7, result.tick_duration);
	ASSERT_TRUE(result.trigger_return);
	EXPECT_EQ(0, *result.trigger_return);
}

TEST_F(LuaManualRegistryTest, AppliesSpellContextOutputsBackToActionContext) {
	Write("ContextOutputs.lua", R"(
return function(ctx)
	if ctx.argument ~= "dispatcher argument" then return false end
	if ctx.caster.uid ~= 73011 or ctx.cvict.uid ~= 73012 then return false end
	if ctx.spellId ~= 17 or ctx.level ~= 23 or ctx.baseLevel ~= 19 then return false end
	if ctx.potency ~= 12.5 or ctx.areaCoefficient ~= 0.75 or ctx.isEntryAction ~= false then return false end
	if not ctx.event.valid or ctx.event.amount ~= 91 or ctx.event.actor.uid ~= 73012 then return false end
	ctx.tickDuration = 9
	ctx.triggerReturn = nil
	return "break"
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(73011, "DispatcherCaster");
	auto *target = MakeCharacter(73012, "DispatcherTarget");
	RollResult potency;
	potency.skill_coeff = 10.0;
	potency.stat_coeff = 2.5;
	ActionContext ctx(caster, static_cast<ESpell>(17), 19, potency);
	ctx.cvict = target;
	ctx.level = 23;
	ctx.area_coeff = 0.75;
	ctx.is_entry_action = false;
	ctx.SetArgument("dispatcher argument");
	ctx.SetTickDuration(2);
	ctx.SetTriggerReturn(1);
	EventContext event;
	event.trigger = talents_actions::EActionTrigger::kPostHit;
	event.amount = 91;
	event.actor = target;
	ctx.SetEvent(event);
	const auto result = LuaManualDispatcher::Run("ContextOutputs", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kBreak, result.stage_result);
	EXPECT_EQ(9, ctx.GetTickDuration());
	EXPECT_FALSE(ctx.GetTriggerReturn());
}

TEST_F(LuaManualRegistryTest, PreservesZeroTriggerReturnThroughDispatcher) {
	Write("ZeroTriggerReturn.lua", R"(
return function(ctx)
	ctx.triggerReturn = 0
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	ActionContext ctx(nullptr, ESpell::kUndefined, 5, {});
	const auto result = LuaManualDispatcher::Run("ZeroTriggerReturn", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	ASSERT_TRUE(ctx.GetTriggerReturn());
	EXPECT_EQ(0, *ctx.GetTriggerReturn());
}

TEST_F(LuaManualRegistryTest, RuntimeErrorDoesNotApplyPartialOutputs) {
	Write("PartialOutputs.lua", R"(
return function(ctx)
	ctx.tickDuration = 7
	ctx.triggerReturn = 0
	error("after outputs")
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	ActionContext ctx(nullptr, ESpell::kUndefined, 5, {});
	ctx.SetTickDuration(2);
	ctx.SetTriggerReturn(1);
	const auto result = LuaManualDispatcher::Run("PartialOutputs", ctx);
	EXPECT_EQ(ELuaManualStatus::kRuntimeError, result.status);
	EXPECT_EQ(2, ctx.GetTickDuration());
	ASSERT_TRUE(ctx.GetTriggerReturn());
	EXPECT_EQ(1, *ctx.GetTriggerReturn());
}

TEST_F(LuaManualRegistryTest, RetainedContextDoesNotReferenceExpiredStackState) {
	Write("RetainedContext.lua", R"(
local saved
return function(ctx)
	if saved then
		saved.tickDuration = 12
	end
	saved = ctx
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	lua_scripting::LuaSpellContext first_ctx;
	first_ctx.tick_duration = 3;
	const auto first = lua_scripting::LuaScriptEngine::RunSpellHandler("RetainedContext", first_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, first.status);
	EXPECT_EQ(3, first.tick_duration);

	lua_scripting::LuaSpellContext second_ctx;
	second_ctx.tick_duration = 4;
	const auto second = lua_scripting::LuaScriptEngine::RunSpellHandler("RetainedContext", second_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, second.status);
	EXPECT_EQ(4, second.tick_duration);
}

TEST_F(LuaManualRegistryTest, RunsSpellStagesInLuaOrderAndMapsBreak) {
	Write("StageOrder.lua", R"(
return function(ctx)
	if ctx:runDamage() ~= "success" then return false end
	if ctx:runUnaffects() ~= "success" then return false end
	if ctx:runAffects() == "break" then
		ctx:setStageResult("break")
		ctx:setStageResult("success")
		return "success"
	end
	ctx:runPoints()
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	std::vector<lua_scripting::ELuaSpellStage> stages;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->run_stage = [&stages](lua_scripting::ELuaSpellStage stage, long uid) {
		EXPECT_EQ(75001, uid);
		stages.push_back(stage);
		return stage == lua_scripting::ELuaSpellStage::kAffects
				? std::optional{lua_scripting::ELuaSpellStageResult::kBreak}
				: std::optional{lua_scripting::ELuaSpellStageResult::kSuccess};
	};
	lua_scripting::LuaSpellContext ctx;
	ctx.cvict_uid = 75001;
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("StageOrder", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_FALSE(result.success);
	EXPECT_EQ((std::vector<lua_scripting::ELuaSpellStage>{
			lua_scripting::ELuaSpellStage::kDamage,
			lua_scripting::ELuaSpellStage::kUnaffects,
			lua_scripting::ELuaSpellStage::kAffects}), stages);
}

TEST_F(LuaManualRegistryTest, ExposesMessagingSavingAndPkPrimitives) {
	Write("CommonApis.lua", R"(
return function(ctx)
	if not ctx:sendSpellMessage("kCustomMsgOne", "caster") then return false end
	if not ctx:spellAct("kItemCreatedToChar", "caster", "cvict", nil) then return false end
	if not ctx:saving("cvict", "kWill", 7) then return false end
	return ctx:pkActionType("cvict") == "revenge"
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->send_spell_message = [](std::string_view key, long uid) {
		return key == "kCustomMsgOne" && uid == 75011;
	};
	operations->spell_act = [](std::string_view key, long actor, long target, std::uint64_t object, bool, bool,
			std::string_view) {
		return key == "kItemCreatedToChar" && actor == 75011 && target == 75012 && object == 0;
	};
	operations->saving = [](long uid, std::string_view saving, int modifier) -> std::optional<bool> {
		return uid == 75012 && saving == "kWill" && modifier == 7 ? std::optional{true} : std::nullopt;
	};
	operations->pk_action_type = [](long uid) -> std::optional<int> {
		return uid == 75012 ? std::optional{2} : std::nullopt;
	};
	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = 75011;
	ctx.cvict_uid = 75012;
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("CommonApis", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, PilotCreateWaterMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	ASSERT_EQ((std::vector<std::string>{
			"SpellAnimateDead", "SpellControlWeather", "SpellCreateWater", "SpellEnergydrain", "SpellFear",
			"SpellFullIdentify", "SpellIdentify", "SpellLocateObject", "SpellPortal", "SpellRecall",
			"SpellRelocate", "SpellResurrection", "SpellSummon", "SpellTeleport"}),
			loaded.handler_names);
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75101, "PilotCaster");
	auto *target = MakeCharacter(75102, "PilotTarget");
	auto *object = MakeObject();
	object->set_type(EObjType::kLiquidContainer);
	object->set_val(0, 10);
	object->set_val(1, 3);
	object->set_val(2, LIQ_WATER);
	object->set_weight(4);
	GET_COND(target, condition::kThirst) = 31;

	int lua_amount = 3;
	int lua_liquid = LIQ_WATER;
	int lua_weight = 4;
	int lua_thirst = 31;
	bool filled = false;
	bool thirst_reset = false;
	bool fill_message = false;
	bool thirst_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->drink_container = [object, &lua_amount, &lua_liquid](std::uint64_t id)
			-> std::optional<lua_scripting::LuaDrinkContainerState> {
		EXPECT_EQ(static_cast<std::uint64_t>(object->get_id()), id);
		return lua_scripting::LuaDrinkContainerState{10, lua_amount, lua_liquid, lua_liquid == LIQ_WATER};
	};
	operations->fill_drink_container = [object, &filled, &lua_amount, &lua_liquid, &lua_weight](
			std::uint64_t id, std::string_view liquid, int amount) {
		filled = id == static_cast<std::uint64_t>(object->get_id())
				&& liquid == "water" && amount == 7;
		if (filled) {
			lua_amount += amount;
			lua_liquid = LIQ_WATER;
			lua_weight += amount;
		}
		return filled;
	};
	operations->spell_act = [caster, target, object, &fill_message](
			std::string_view key, long actor, long victim, std::uint64_t object_id, bool, bool, std::string_view) {
		fill_message = key == "kItemCreatedToChar" && actor == caster->get_uid()
				&& victim == target->get_uid()
				&& object_id == static_cast<std::uint64_t>(object->get_id());
		return fill_message;
	};
	operations->set_thirst = [target, &thirst_reset, &lua_thirst](long uid, int value) {
		thirst_reset = uid == target->get_uid() && value == 0;
		if (thirst_reset) lua_thirst = value;
		return thirst_reset;
	};
	operations->send_spell_message = [caster, target, &thirst_message](std::string_view key, long uid) {
		if (key == "kThirstToVict" && uid == target->get_uid()) {
			thirst_message = true;
			return true;
		}
		return key == "kItemCreationFailToChar" && uid == caster->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = target->get_uid();
	ctx.ovict_id = object->get_id();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellCreateWater", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(filled);
	EXPECT_TRUE(fill_message);
	EXPECT_TRUE(thirst_reset);
	EXPECT_TRUE(thirst_message);
	EXPECT_EQ(10, lua_amount);
	EXPECT_EQ(LIQ_WATER, lua_liquid);
	EXPECT_EQ(11, lua_weight);
	EXPECT_EQ(0, lua_thirst);
}

TEST_F(LuaManualRegistryTest, PilotCreateWaterRejectsMixedLiquidBeforeThirst) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75121, "MixedLiquidCaster");
	auto *target = MakeCharacter(75122, "MixedLiquidTarget");
	auto *object = MakeObject();
	bool failure_message = false;
	bool mutated = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->drink_container = [](std::uint64_t)
			-> std::optional<lua_scripting::LuaDrinkContainerState> {
		return lua_scripting::LuaDrinkContainerState{10, 2, LIQ_BEER, false};
	};
	operations->send_spell_message = [caster, &failure_message](std::string_view key, long uid) {
		failure_message = key == "kItemCreationFailToChar" && uid == caster->get_uid();
		return failure_message;
	};
	operations->fill_drink_container = [&mutated](std::uint64_t, std::string_view, int) {
		mutated = true;
		return true;
	};
	operations->set_thirst = [&mutated](long, int) {
		mutated = true;
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = target->get_uid();
	ctx.ovict_id = object->get_id();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellCreateWater", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(failure_message);
	EXPECT_FALSE(mutated);
}

TEST_F(LuaManualRegistryTest, ManualHandlersCanBeHotReloadedAndRemoved) {
	for (const auto *name : {"SpellIdentify", "SpellFullIdentify", "SpellFear", "SpellEnergydrain",
			"SpellTeleport", "SpellRecall", "SpellRelocate", "SpellControlWeather", "SpellPortal",
			"SpellSummon", "SpellLocateObject", "SpellAnimateDead", "SpellResurrection"}) {
		const auto file = std::string(name) + ".lua";
		Write(file, "return function(ctx) return false end\n");
		auto first = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
		ASSERT_TRUE(first.success) << first.error;
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(first.candidate));
		auto result = lua_scripting::LuaScriptEngine::RunSpellHandler(name, {});
		EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status) << name;
		EXPECT_FALSE(result.success) << name;

		Write(file, "return function(ctx) return true end\n");
		auto second = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
		ASSERT_TRUE(second.success) << second.error;
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(second.candidate));
		result = lua_scripting::LuaScriptEngine::RunSpellHandler(name, {});
		EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status) << name;
		EXPECT_TRUE(result.success) << name;

		std::filesystem::remove(directory_ / file);
		auto removed = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
		ASSERT_TRUE(removed.success) << removed.error;
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(removed.candidate));
		result = lua_scripting::LuaScriptEngine::RunSpellHandler(name, {});
		EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kNotFound, result.status) << name;
	}
}

TEST_F(LuaManualRegistryTest, IdentifyHandlersMatchCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75201, "IdentifyCaster");
	caster->set_level(3);
	auto *object = MakeObject();
	int object_power = 0;
	int character_power = 0;
	bool wrong_target = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->identify_object = [object, &object_power](std::uint64_t id, int power) {
		object_power = id == static_cast<std::uint64_t>(object->get_id()) ? power : -1;
		return object_power >= 0;
	};
	operations->identify_character = [caster, &character_power](long uid, int power) {
		character_power = uid == caster->get_uid() ? power : -1;
		return character_power >= 0;
	};
	operations->tester_identify_character = [](long) -> std::optional<bool> { return false; };
	operations->send_spell_message = [caster, &wrong_target](std::string_view key, long uid) {
		wrong_target = key == "kWrongTarget" && uid == caster->get_uid();
		return wrong_target;
	};

	lua_scripting::LuaSpellContext object_ctx;
	object_ctx.caster_uid = caster->get_uid();
	object_ctx.ovict_id = object->get_id();
	object_ctx.operations = operations;
	auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellIdentify", object_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(100, object_power);

	result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellFullIdentify", object_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(400, object_power);

	lua_scripting::LuaSpellContext character_ctx;
	character_ctx.caster_uid = caster->get_uid();
	character_ctx.cvict_uid = caster->get_uid();
	character_ctx.operations = operations;
	result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellIdentify", character_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(100, character_power);

	result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellFullIdentify", character_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(wrong_target);
}

TEST_F(LuaManualRegistryTest, FearMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75211, "FearCaster");
	auto *target = MakeCharacter(75212, "FearTarget");
	bool pk_checked = false;
	bool fled = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->pk_agro_action = [target, &pk_checked](long uid) -> std::optional<bool> {
		pk_checked = uid == target->get_uid();
		return pk_checked;
	};
	operations->anti_saving_modifier = [target](long uid) -> std::optional<int> {
		return uid == target->get_uid() ? std::optional{37} : std::nullopt;
	};
	operations->fear_immune = [target](long uid) -> std::optional<bool> {
		return uid == target->get_uid() ? std::optional{false} : std::nullopt;
	};
	operations->saving = [target](long uid, std::string_view saving, int modifier) -> std::optional<bool> {
		return uid == target->get_uid() && saving == "kWill" && modifier == 37
				? std::optional{false} : std::nullopt;
	};
	operations->flee = [target, &fled](long uid) {
		fled = uid == target->get_uid();
		return fled;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = target->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellFear", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(pk_checked);
	EXPECT_TRUE(fled);
}

TEST_F(LuaManualRegistryTest, EnergyDrainMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75221, "DrainCaster");
	auto *target = MakeCharacter(75222, "DrainTarget");
	bool forgotten = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->pk_agro_action = [target](long uid) -> std::optional<bool> {
		return uid == target->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->anti_saving_modifier = [target](long uid) -> std::optional<int> {
		return uid == target->get_uid() ? std::optional{19} : std::nullopt;
	};
	operations->saving = [target](long uid, std::string_view saving, int modifier) -> std::optional<bool> {
		return uid == target->get_uid() && saving == "kWill" && modifier == 19
				? std::optional{false} : std::nullopt;
	};
	operations->forget_spells = [target, &forgotten](long uid) {
		forgotten = uid == target->get_uid();
		return forgotten;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = target->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellEnergydrain", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(forgotten);
}

TEST_F(LuaManualRegistryTest, SpellActForwardsHideAndArenaFlagsPastNilPlaceholders) {
	// Regression test: sol::optional<sol::object> mis-tracks the Lua stack position when an
	// explicit nil is passed for target/object, which used to shift the trailing hide/arena
	// bool arguments off by two. actor/target/object are now plain sol::object parameters
	// specifically so this nil,nil,true,true call shape resolves correctly.
	Write("SpellActProbe.lua",
			"return function(ctx)\n\tctx:spellAct(\"kCastDisappearToRoom\", ctx.caster, nil, nil, true, true)\n\treturn true\nend\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75999, "SpellActProbeCaster");
	bool captured_hide = false, captured_arena = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->spell_act = [&](std::string_view, long, long, std::uint64_t, bool hide, bool arena, std::string_view) {
		captured_hide = hide;
		captured_arena = arena;
		return true;
	};
	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellActProbe", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(captured_hide);
	EXPECT_TRUE(captured_arena);
}

TEST_F(LuaManualRegistryTest, TeleportMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75301, "TeleportCaster");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->random_zone_room = [caster, &sequence](long uid, int) -> std::optional<int> {
		sequence.emplace_back("randomZoneRoom");
		return uid == caster->get_uid() ? std::optional{9950} : std::nullopt;
	};
	operations->enter_room_allowed = [caster, &sequence](long uid, int room) -> std::optional<bool> {
		sequence.emplace_back("enterRoomAllowed");
		return uid == caster->get_uid() && room == 9950 ? std::optional{true} : std::nullopt;
	};
	operations->spell_act = [caster, &sequence](std::string_view key, long actor, long, std::uint64_t,
			bool hide_invisible, bool arena_listen, std::string_view) {
		if (actor == caster->get_uid()) {
			EXPECT_FALSE(hide_invisible) << key;
			EXPECT_FALSE(arena_listen) << key;
			sequence.emplace_back(key);
		}
		return true;
	};
	operations->move_character = [caster, &sequence](long uid, int room) -> std::optional<bool> {
		sequence.emplace_back("moveCharacter");
		return uid == caster->get_uid() && room == 9950 ? std::optional{true} : std::nullopt;
	};
	operations->look_at_room = [caster, &sequence](long uid) {
		sequence.emplace_back("lookAtRoom");
		return uid == caster->get_uid();
	};
	operations->run_greet_triggers = [caster, &sequence](long uid) {
		sequence.emplace_back("runGreetTriggers");
		return uid == caster->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellTeleport", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"randomZoneRoom", "enterRoomAllowed", "kCastDisappearToRoom",
			"moveCharacter", "kCastAppearToRoom", "lookAtRoom", "runGreetTriggers"}), sequence);
}

TEST_F(LuaManualRegistryTest, TeleportStopsWhenEnterTriggerRefuses) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75302, "TeleportBlockedCaster");
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->random_zone_room = [caster](long uid, int) -> std::optional<int> {
		return uid == caster->get_uid() ? std::optional{9951} : std::nullopt;
	};
	operations->enter_room_allowed = [](long, int) -> std::optional<bool> {
		return false;
	};
	// No spellAct/moveCharacter/lookAtRoom/runGreetTriggers stubs: any call would surface
	// as a runtime error (missing operation), proving the script stopped after the refusal.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellTeleport", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, RecallSelfCastMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75311, "RecallSelfCaster");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_at_least_immortal_level = [caster, &sequence](long uid) -> std::optional<bool> {
		sequence.emplace_back("isAtLeastImmortalLevel");
		return uid == caster->get_uid() ? std::optional{false} : std::nullopt;
	};
	operations->recall_load_room = [caster, &sequence](long uid) -> std::optional<int> {
		sequence.emplace_back("recallLoadRoom");
		return uid == caster->get_uid() ? std::optional{3001} : std::nullopt;
	};
	operations->random_zone_room = [caster, &sequence](long uid, int room) -> std::optional<int> {
		sequence.emplace_back("randomZoneRoom");
		return uid == caster->get_uid() && room == 3001 ? std::optional{3002} : std::nullopt;
	};
	operations->recall_enemy_agro_allowed = [caster, &sequence](long uid) -> std::optional<bool> {
		sequence.emplace_back("recallEnemyAgroAllowed");
		return uid == caster->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->enter_room_allowed = [caster, &sequence](long uid, int room) -> std::optional<bool> {
		sequence.emplace_back("enterRoomAllowed");
		return uid == caster->get_uid() && room == 3002 ? std::optional{true} : std::nullopt;
	};
	operations->spell_act = [caster, &sequence](std::string_view key, long actor, long, std::uint64_t,
			bool hide_invisible, bool arena_listen, std::string_view) {
		if (actor == caster->get_uid()) {
			EXPECT_TRUE(hide_invisible) << key;
			EXPECT_EQ(key == "kCastDisappearToRoom", arena_listen) << key;
			sequence.emplace_back(key);
		}
		return true;
	};
	operations->move_character = [caster, &sequence](long uid, int room) -> std::optional<bool> {
		sequence.emplace_back("moveCharacter");
		return uid == caster->get_uid() && room == 3002 ? std::optional{true} : std::nullopt;
	};
	operations->look_at_room = [caster, &sequence](long uid) {
		sequence.emplace_back("lookAtRoom");
		return uid == caster->get_uid();
	};
	operations->run_greet_triggers = [caster, &sequence](long uid) {
		sequence.emplace_back("runGreetTriggers");
		return uid == caster->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellRecall", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"isAtLeastImmortalLevel", "recallLoadRoom", "randomZoneRoom",
			"recallEnemyAgroAllowed", "enterRoomAllowed", "kCastDisappearToRoom", "moveCharacter",
			"kCastAppearToRoom", "lookAtRoom", "runGreetTriggers"}), sequence);
}

TEST_F(LuaManualRegistryTest, RecallRejectsNonGroupPlayerCaster) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75312, "RecallOutsiderCaster");
	auto *victim = MakeCharacter(75313, "RecallOutsiderVictim");
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_at_least_immortal_level = [](long) -> std::optional<bool> {
		return false;
	};
	operations->same_group = [](long, long) -> std::optional<bool> {
		return false;
	};
	operations->is_autonomous_npc = [caster](long uid) -> std::optional<bool> {
		return uid == caster->get_uid() ? std::optional{false} : std::nullopt;
	};
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kSummonFail" && uid == caster->get_uid();
		return fail_message;
	};
	// No recallLoadRoom/etc. stubs: reaching them would surface as a runtime error,
	// proving the group-bypass rejection stopped the handler before any room lookup.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellRecall", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

TEST_F(LuaManualRegistryTest, RelocateMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75321, "RelocateCaster");
	auto *victim = MakeCharacter(75322, "RelocateVictim");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->relocate_target_room = [victim, &sequence](long uid) -> std::optional<int> {
		sequence.emplace_back("relocateTargetRoom");
		return uid == victim->get_uid() ? std::optional{4002} : std::nullopt;
	};
	operations->enter_room_allowed = [caster, &sequence](long uid, int room) -> std::optional<bool> {
		sequence.emplace_back("enterRoomAllowed");
		return uid == caster->get_uid() && room == 4002 ? std::optional{true} : std::nullopt;
	};
	operations->spell_act = [caster, &sequence](std::string_view key, long actor, long, std::uint64_t,
			bool hide_invisible, bool arena_listen, std::string_view) {
		if (actor == caster->get_uid()) {
			EXPECT_TRUE(hide_invisible) << key;
			EXPECT_FALSE(arena_listen) << key;
			sequence.emplace_back(key);
		}
		return true;
	};
	operations->send_spell_message = [caster, &sequence](std::string_view key, long uid) {
		if (key == "kCustomMsgOne" && uid == caster->get_uid()) sequence.emplace_back(key);
		return true;
	};
	operations->move_character = [caster, &sequence](long uid, int room) -> std::optional<bool> {
		sequence.emplace_back("moveCharacter");
		return uid == caster->get_uid() && room == 4002 ? std::optional{true} : std::nullopt;
	};
	operations->look_at_room = [caster, &sequence](long uid) {
		sequence.emplace_back("lookAtRoom");
		return uid == caster->get_uid();
	};
	operations->set_battle_lag = [caster, &sequence](long uid, int pulses) {
		sequence.emplace_back("setBattleLag");
		return uid == caster->get_uid() && pulses == 2;
	};
	operations->run_greet_triggers = [caster, &sequence](long uid) {
		sequence.emplace_back("runGreetTriggers");
		return uid == caster->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellRelocate", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"relocateTargetRoom", "enterRoomAllowed", "kCastDisappearToRoom",
			"kCustomMsgOne", "moveCharacter", "lookAtRoom", "kCastAppearToRoom", "setBattleLag",
			"runGreetTriggers"}), sequence);
}

TEST_F(LuaManualRegistryTest, RelocateSilentlyStopsWithoutVictim) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75323, "RelocateNoVictimCaster");
	// No operations stubbed at all: any call would surface as a runtime error,
	// proving the missing-victim guard returns before touching any primitive.
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellRelocate", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, ControlWeatherMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75331, "WeatherCaster");
	caster->set_level(40);
	const int expected_duration = std::max(GetRealLevel(caster) / 8, 2);
	bool zone_weather_applied = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->resolve_sky_argument = [](std::string_view argument) -> std::optional<int> {
		return argument.empty() ? std::optional{2} : std::nullopt;
	};
	operations->current_month = [] { return 6; };
	operations->roll_precipitation = [](std::string_view flag, int, int, int) {
		return flag == "kWeatherLightrain" ? 4 : 0;
	};
	operations->apply_zone_weather = [&zone_weather_applied, expected_duration](
			int sky_type, int weather_type, int duration, std::string_view message) {
		zone_weather_applied = sky_type == 2 && weather_type == 4 && duration == expected_duration
				&& !message.empty();
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellControlWeather", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(zone_weather_applied);
}

TEST_F(LuaManualRegistryTest, ControlWeatherRejectsUnknownArgument) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75332, "WeatherBadArgCaster");
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->resolve_sky_argument = [](std::string_view) -> std::optional<int> {
		return std::nullopt;
	};
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kNoTarget" && uid == caster->get_uid();
		return fail_message;
	};
	// No currentMonth/rollPrecipitation/applyZoneWeather stubs: reaching them would
	// surface as a runtime error, proving the invalid-argument branch stops first.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.argument = "bogus";
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellControlWeather", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

TEST_F(LuaManualRegistryTest, PortalOpensGateForGroupMemberMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75341, "PortalCaster");
	auto *victim = MakeCharacter(75342, "PortalVictim");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_summonable = [](long) -> std::optional<bool> { return false; };
	operations->same_group = [caster, victim, &sequence](long a, long b) -> std::optional<bool> {
		sequence.emplace_back("sameGroup");
		return a == caster->get_uid() && b == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->remort = [](long) -> std::optional<int> { return 9; };
	operations->portal_target_room = [victim, &sequence](long uid) -> std::optional<int> {
		sequence.emplace_back("portalTargetRoom");
		return uid == victim->get_uid() ? std::optional{5002} : std::nullopt;
	};
	operations->pk_action_type_summon = [victim, &sequence](long uid) -> std::optional<std::string> {
		sequence.emplace_back("pkActionTypeSummon");
		return uid == victim->get_uid() ? std::optional<std::string>{"none"} : std::nullopt;
	};
	operations->is_godscursed = [](long) -> std::optional<bool> { return false; };
	operations->is_charmice = [](long) -> std::optional<bool> { return false; };
	operations->open_portal = [victim, &sequence](long uid, bool pk_portal) -> std::optional<bool> {
		sequence.emplace_back("openPortal");
		return uid == victim->get_uid() && !pk_portal ? std::optional{true} : std::nullopt;
	};
	// No incrementPkRevenge stub: reaching it would surface as a runtime error,
	// proving the non-pk group-member path never triggers PK revenge accounting.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellPortal", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"portalTargetRoom", "pkActionTypeSummon", "sameGroup", "openPortal"}),
			sequence);
}

TEST_F(LuaManualRegistryTest, PortalRejectsHigherLevelNonSummonableSoloVictim) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75343, "PortalLowCaster");
	auto *victim = MakeCharacter(75344, "PortalHighVictim");
	victim->set_level(50);
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_summonable = [](long) -> std::optional<bool> { return false; };
	operations->same_group = [](long, long) -> std::optional<bool> { return false; };
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kSummonFail" && uid == caster->get_uid();
		return fail_message;
	};
	// No portalTargetRoom/pkActionTypeSummon/openPortal stubs: reaching them would
	// surface as a runtime error, proving the level/summonable/group gate stops first.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellPortal", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

TEST_F(LuaManualRegistryTest, PortalIncrementsPkRevengeBeforeOpeningOnFightAction) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75345, "PortalPkCaster");
	auto *victim = MakeCharacter(75346, "PortalPkVictim");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_summonable = [](long) -> std::optional<bool> { return true; };
	operations->same_group = [](long, long) -> std::optional<bool> { return false; };
	operations->remort = [](long) -> std::optional<int> { return 9; };
	operations->portal_target_room = [victim](long uid) -> std::optional<int> {
		return uid == victim->get_uid() ? std::optional{5010} : std::nullopt;
	};
	operations->pk_action_type_summon = [victim](long uid) -> std::optional<std::string> {
		return uid == victim->get_uid() ? std::optional<std::string>{"fight"} : std::nullopt;
	};
	operations->is_godscursed = [](long) -> std::optional<bool> { return false; };
	operations->is_charmice = [](long) -> std::optional<bool> { return false; };
	operations->increment_pk_revenge = [victim, &sequence](long uid) -> std::optional<bool> {
		sequence.emplace_back("incrementPkRevenge");
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->open_portal = [victim, &sequence](long uid, bool pk_portal) -> std::optional<bool> {
		sequence.emplace_back("openPortal");
		return uid == victim->get_uid() && pk_portal ? std::optional{true} : std::nullopt;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellPortal", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"incrementPkRevenge", "openPortal"}), sequence);
}

TEST_F(LuaManualRegistryTest, PortalSendsRawTextWhenTargetingOwnRoom) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75347, "PortalSelfCaster");
	auto *victim = MakeCharacter(75348, "PortalSelfVictim");
	bool sent_raw = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_summonable = [](long) -> std::optional<bool> { return false; };
	operations->same_group = [](long, long) -> std::optional<bool> { return true; };
	operations->remort = [](long) -> std::optional<int> { return 9; };
	operations->portal_target_room = [](long) -> std::optional<int> {
		// A freshly created test character has no valid in_room, so ch.roomVnum
		// resolves to 0 (GetCharRoomVnum's kNowhere fallback) -- match that here
		// to exercise the "casting a portal to your own room" short-circuit.
		return std::optional{0};
	};
	operations->send_raw_text = [caster, &sent_raw](std::string_view text, long uid) {
		sent_raw = uid == caster->get_uid() && !text.empty();
		return sent_raw;
	};
	// No pkActionTypeSummon/openPortal stubs: reaching them would surface as a
	// runtime error, proving the "same room" short-circuit stops before opening a gate.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellPortal", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(sent_raw);
}

TEST_F(LuaManualRegistryTest, SummonMovesVictimForGroupMemberMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75351, "SummonCaster");
	auto *victim = MakeCharacter(75352, "SummonVictim");
	victim->SetPosition(EPosition::kStand);
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->has_descriptor = [victim](long uid) -> std::optional<bool> {
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->has_valid_room = [](long) -> std::optional<bool> { return true; };
	operations->is_summonable = [](long) -> std::optional<bool> { return false; };
	operations->same_group = [](long, long) -> std::optional<bool> { return true; };
	operations->is_no_rentable = [](long) -> std::optional<bool> { return false; };
	operations->has_enemy = [](long) -> std::optional<bool> { return false; };
	operations->get_wait = [](long) -> std::optional<int> { return 0; };
	operations->summon_rooms_check = [caster, victim, &sequence](long a, long b) -> std::optional<std::string> {
		sequence.emplace_back("summonRoomsCheck");
		return a == caster->get_uid() && b == victim->get_uid()
				? std::optional<std::string>{"ok"} : std::nullopt;
	};
	operations->enter_room_allowed = [caster, &sequence](long uid, int) -> std::optional<bool> {
		sequence.emplace_back("enterRoomAllowed");
		return uid == caster->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->spell_act = [caster, victim, &sequence](std::string_view key, long actor, long, std::uint64_t,
			bool, bool, std::string_view) {
		if (actor == caster->get_uid() || actor == victim->get_uid()) sequence.emplace_back(key);
		return true;
	};
	operations->move_character = [victim, &sequence](long uid, int) -> std::optional<bool> {
		sequence.emplace_back("moveCharacter");
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->prepare_summon_arrival = [victim, &sequence](long uid) -> std::optional<bool> {
		sequence.emplace_back("prepareSummonArrival");
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->finish_summon_arrival = [victim, &sequence](long uid, int) -> std::optional<bool> {
		sequence.emplace_back("finishSummonArrival");
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->run_greet_triggers = [victim, &sequence](long uid) {
		sequence.emplace_back("runGreetTriggers");
		return uid == victim->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellSummon", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"summonRoomsCheck", "enterRoomAllowed", "kCastDisappearToRoom",
			"moveCharacter", "prepareSummonArrival", "kCastAppearToRoom", "kCustomMsgTwo",
			"finishSummonArrival", "runGreetTriggers"}), sequence);
}

TEST_F(LuaManualRegistryTest, SummonRejectsWhenBothCasterAndVictimAreNpcs) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75353, "SummonNpcCaster");
	caster->SetNpcAttribute(true);
	auto *victim = MakeCharacter(75354, "SummonNpcVictim");
	victim->SetNpcAttribute(true);
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->has_descriptor = [](long) -> std::optional<bool> { return true; };
	operations->has_valid_room = [](long) -> std::optional<bool> { return true; };
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kSummonFail" && uid == caster->get_uid();
		return fail_message;
	};
	// No further stubs: reaching them would surface as a runtime error, proving the
	// NPC-vs-NPC rejection stops the handler immediately.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellSummon", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

TEST_F(LuaManualRegistryTest, SummonRejectsCharmieNotMasteredByCaster) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75355, "SummonOutsiderCaster");
	auto *victim = MakeCharacter(75356, "SummonUnownedCharmie");
	victim->SetNpcAttribute(true);
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->has_descriptor = [](long) -> std::optional<bool> { return true; };
	operations->has_valid_room = [](long) -> std::optional<bool> { return true; };
	operations->master_uid = [](long) -> std::optional<long> { return std::nullopt; };
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kSummonFail" && uid == caster->get_uid();
		return fail_message;
	};
	// No further stubs: reaching them would surface as a runtime error, proving the
	// master-mismatch rejection stops the handler before any room/state checks.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellSummon", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

TEST_F(LuaManualRegistryTest, SummonSendsNoticeForNpcCasterBlockedRoom) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75357, "SummonNoticeNpcCaster");
	caster->SetNpcAttribute(true);
	auto *victim = MakeCharacter(75358, "SummonNoticeVictim");
	bool notice_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->has_descriptor = [](long) -> std::optional<bool> { return true; };
	operations->has_valid_room = [](long) -> std::optional<bool> { return true; };
	operations->is_charmice = [](long) -> std::optional<bool> { return false; };
	operations->get_wait = [](long) -> std::optional<int> { return 0; };
	operations->summon_rooms_check = [](long, long) -> std::optional<std::string> {
		return std::optional<std::string>{"notice"};
	};
	operations->send_spell_message = [caster, &notice_message](std::string_view key, long uid) {
		notice_message = key == "kCustomMsgOne" && uid == caster->get_uid();
		return notice_message;
	};
	// No enterRoomAllowed/moveCharacter stubs: reaching them would surface as a
	// runtime error, proving the "notice" room outcome stops the handler first.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellSummon", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(notice_message);
}

TEST_F(LuaManualRegistryTest, LocateObjectSendsMatchesAndConsultsClanChestWithLeftoverBudget) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75401, "LocateCaster");
	auto *object = MakeObject();
	std::vector<std::string> sent;
	bool clan_chest_called = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->locate_object_candidates = [](std::string_view, int, int)
			-> std::optional<lua_scripting::LuaLocateObjectResult> {
		lua_scripting::LuaLocateObjectResult out;
		out.candidates = {{"first item found\r\n", false, false}, {"second item found\r\n", false, false}};
		out.remaining_budget = 3;
		return out;
	};
	operations->locate_clan_chest_candidates = [&clan_chest_called](std::string_view, int, int budget)
			-> std::optional<lua_scripting::LuaLocateChestResult> {
		clan_chest_called = true;
		lua_scripting::LuaLocateChestResult out;
		out.remaining_budget = budget;
		return out;
	};
	operations->send_raw_text = [caster, &sent](std::string_view text, long uid) {
		if (uid == caster->get_uid()) sent.emplace_back(text);
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = object->get_id();
	ctx.level = 5;
	ctx.argument = "sword";
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellLocateObject", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"first item found\r\n", "second item found\r\n"}), sent);
	EXPECT_TRUE(clan_chest_called);
}

TEST_F(LuaManualRegistryTest, LocateObjectStillConsultsClanChestWhenWorldQuotaExactlyFilled) {
	// Legacy quirk (world_objects.cpp:279, find_if_and_dec_number): once the world walk finds
	// exactly as many matches as the budget allows, the decrement loop's `number > 1` guard
	// leaves the caller's count at 1, not 0 -- so spell_locate_object.cpp:172's `if (j > 0)`
	// still probes the clan chests once more even though the world quota was fully spent. This
	// pins that behavior down: with tmp_lvl == 3 and exactly three world matches found, the
	// remaining budget must come back as 1 (not 0), and the clan-chest phase must still run
	// with that leftover budget of 1.
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75402, "LocateExhaustCaster");
	auto *object = MakeObject();
	std::vector<std::string> sent;
	bool clan_chest_called = false;
	int clan_chest_budget_seen = -1;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->locate_object_candidates = [](std::string_view, int, int)
			-> std::optional<lua_scripting::LuaLocateObjectResult> {
		lua_scripting::LuaLocateObjectResult out;
		out.candidates = {{"first item found\r\n", false, false},
				{"second item found\r\n", false, false},
				{"third item found\r\n", false, false}};
		out.remaining_budget = 1;
		return out;
	};
	operations->locate_clan_chest_candidates = [&clan_chest_called, &clan_chest_budget_seen](
			std::string_view, int, int budget) -> std::optional<lua_scripting::LuaLocateChestResult> {
		clan_chest_called = true;
		clan_chest_budget_seen = budget;
		lua_scripting::LuaLocateChestResult out;
		out.remaining_budget = budget;
		return out;
	};
	operations->send_raw_text = [caster, &sent](std::string_view text, long uid) {
		if (uid == caster->get_uid()) sent.emplace_back(text);
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = object->get_id();
	ctx.level = 3;
	ctx.argument = "sword";
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellLocateObject", ctx);
	EXPECT_TRUE(clan_chest_called);
	EXPECT_EQ(1, clan_chest_budget_seen);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"first item found\r\n", "second item found\r\n", "third item found\r\n"}),
			sent);
}

TEST_F(LuaManualRegistryTest, LocateObjectSendsCustomMsgOneWhenNothingFound) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75403, "LocateNothingCaster");
	auto *object = MakeObject();
	bool nothing_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->locate_object_candidates = [](std::string_view, int, int budget)
			-> std::optional<lua_scripting::LuaLocateObjectResult> {
		lua_scripting::LuaLocateObjectResult out;
		out.remaining_budget = budget;
		return out;
	};
	operations->locate_clan_chest_candidates = [](std::string_view, int, int budget)
			-> std::optional<lua_scripting::LuaLocateChestResult> {
		lua_scripting::LuaLocateChestResult out;
		out.remaining_budget = budget;
		return out;
	};
	operations->send_spell_message = [caster, &nothing_message](std::string_view key, long uid) {
		nothing_message = key == "kCustomMsgOne" && uid == caster->get_uid();
		return nothing_message;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = object->get_id();
	ctx.level = 5;
	ctx.argument = "nothing";
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellLocateObject", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(nothing_message);
}

TEST_F(LuaManualRegistryTest, LocateObjectReturnsImmediatelyWithoutOvict) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75404, "LocateNoObjectCaster");
	// No operations stubbed at all: any call would surface as a runtime error,
	// proving the missing-ovict guard returns before touching any primitive.
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellLocateObject", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, AnimateDeadSpawnsSkeletonFromEmptyCorpseMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75501, "AnimateCaster");
	auto *corpse = MakeObject();
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->roll = [](int, int) { return 50; };
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 0; };
	operations->create_necro_mob = [&sequence](int vnum) -> std::optional<std::uint64_t> {
		sequence.emplace_back("createNecroMob");
		return vnum == 3001 ? std::optional<std::uint64_t>{42} : std::nullopt;
	};
	operations->check_summon_protection = [&sequence](std::uint64_t handle) -> std::optional<bool> {
		sequence.emplace_back("checkSummonProtection");
		return handle == 42 ? std::optional{false} : std::nullopt;
	};
	operations->check_charmice_limit = [&sequence](std::uint64_t handle) -> std::optional<bool> {
		sequence.emplace_back("checkCharmiceLimit");
		return handle == 42 ? std::optional{true} : std::nullopt;
	};
	operations->finalize_necro_mob = [&sequence](std::uint64_t handle) -> std::optional<int> {
		sequence.emplace_back("finalizeSummonedMob");
		return handle == 42 ? std::optional{15} : std::nullopt;
	};
	operations->enhance_animate_dead = [&sequence](std::uint64_t handle, int mob_num, int duration) {
		sequence.emplace_back("enhanceAnimateDead");
		return handle == 42 && mob_num == 3001 && duration == 15;
	};
	operations->finish_necro_mob = [&sequence](std::uint64_t handle, std::uint64_t) {
		sequence.emplace_back("finishNecroMob");
		return handle == 42;
	};
	// No boostNecroDamage stub: kMobSkeleton (3001) is outside the necrodamager..lastNecroMob
	// range, so reaching it would surface as a runtime error.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_id();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellAnimateDead", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"createNecroMob", "checkSummonProtection", "checkCharmiceLimit",
			"finalizeSummonedMob", "enhanceAnimateDead", "finishNecroMob"}), sequence);
}

TEST_F(LuaManualRegistryTest, AnimateDeadAbortsWhenCharmiceLimitFails) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75502, "AnimateAbortCaster");
	auto *corpse = MakeObject();
	bool aborted = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->roll = [](int, int) { return 50; };
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 0; };
	operations->create_necro_mob = [](int vnum) -> std::optional<std::uint64_t> {
		return vnum == 3001 ? std::optional<std::uint64_t>{7} : std::nullopt;
	};
	operations->check_summon_protection = [](std::uint64_t handle) -> std::optional<bool> {
		return handle == 7 ? std::optional{false} : std::nullopt;
	};
	operations->check_charmice_limit = [](std::uint64_t handle) -> std::optional<bool> {
		return handle == 7 ? std::optional{false} : std::nullopt;
	};
	operations->abort_necro_mob = [&aborted](std::uint64_t handle, std::uint64_t) {
		aborted = handle == 7;
		return aborted;
	};
	// No finalizeSummonedMob/enhanceAnimateDead/finishNecroMob stubs: reaching them would
	// surface as a runtime error, proving the charmice-limit failure aborts first.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_id();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellAnimateDead", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(aborted);
}

TEST_F(LuaManualRegistryTest, ResurrectionRejectsCorpseWithoutMobVnum) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75503, "ResurrectBadCorpseCaster");
	auto *corpse = MakeObject();
	bool bad_corpse_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 0; };
	operations->send_spell_message = [caster, &bad_corpse_message](std::string_view key, long uid) {
		bad_corpse_message = key == "kResurrectBadCorpse" && uid == caster->get_uid();
		return bad_corpse_message;
	};
	// No further stubs: reaching them would surface as a runtime error, proving the
	// missing-mob-vnum rejection stops the handler immediately.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_id();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellResurrection", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(bad_corpse_message);
}

TEST_F(LuaManualRegistryTest, ResurrectionHappyPathMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75504, "ResurrectCaster");
	auto *corpse = MakeObject();
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	// pfail = 10 + con*2 - roll(1, level) - castSuccess - remort*5 = 10 + 30 - 1 = 39 (below
	// the fail-check roll below, so the pfail branch is never taken).
	operations->roll = [](int, int max) { return max == 101 ? 100 : 1; };
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 100; };
	operations->mob_prototype_stats = [](int vnum) -> std::optional<lua_scripting::LuaMobPrototypeStats> {
		return vnum == 100 ? std::optional<lua_scripting::LuaMobPrototypeStats>{{20, 15}} : std::nullopt;
	};
	operations->cast_success = [](long) -> std::optional<int> { return 0; };
	operations->remort = [](long) -> std::optional<int> { return 0; };
	operations->create_necro_mob = [&sequence](int vnum) -> std::optional<std::uint64_t> {
		sequence.emplace_back("createNecroMob");
		return vnum == 100 ? std::optional<std::uint64_t>{9} : std::nullopt;
	};
	operations->rename_as_undead = [&sequence](std::uint64_t handle) {
		sequence.emplace_back("renameAsUndead");
		return handle == 9;
	};
	operations->check_summon_protection = [&sequence](std::uint64_t handle) -> std::optional<bool> {
		sequence.emplace_back("checkSummonProtection");
		return handle == 9 ? std::optional{false} : std::nullopt;
	};
	operations->check_charmice_limit = [&sequence](std::uint64_t handle) -> std::optional<bool> {
		sequence.emplace_back("checkCharmiceLimit");
		return handle == 9 ? std::optional{true} : std::nullopt;
	};
	operations->finalize_necro_mob = [&sequence](std::uint64_t handle) -> std::optional<int> {
		sequence.emplace_back("finalizeSummonedMob");
		return handle == 9 ? std::optional{10} : std::nullopt;
	};
	operations->finish_necro_mob = [&sequence](std::uint64_t handle, std::uint64_t) {
		sequence.emplace_back("finishNecroMob");
		return handle == 9;
	};
	// No boostNecroDamage/enhanceAnimateDead stubs: resurrection never calls either
	// (they're animate-dead-only), so reaching them would surface as a runtime error.

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_id();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellResurrection", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"createNecroMob", "renameAsUndead", "checkSummonProtection",
			"checkCharmiceLimit", "finalizeSummonedMob", "finishNecroMob"}), sequence);
}

TEST_F(LuaManualRegistryTest, DispatcherClearsSpellMemoryAndCasterLevel) {
	Write("ForgetSpells.lua", R"(
return function(ctx)
	ctx:forgetSpells(ctx.cvict)
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75231, "ForgetCaster");
	auto *target = MakeCharacter(75232, "ForgetTarget");
	GET_SPELL_MEM(target, ESpell::kFear) = 3;
	GET_SPELL_MEM(target, ESpell::kEnergyDrain) = 2;
	target->caster_level = 17;
	ActionContext ctx(caster, ESpell::kEnergyDrain, 1, {});
	ctx.cvict = target;
	const auto result = LuaManualDispatcher::Run("ForgetSpells", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kSuccess, result.stage_result);
	EXPECT_EQ(0, GET_SPELL_MEM(target, ESpell::kFear));
	EXPECT_EQ(0, GET_SPELL_MEM(target, ESpell::kEnergyDrain));
	EXPECT_EQ(0, target->caster_level);
}

TEST_F(LuaManualRegistryTest, DispatcherMutatesDrinkContainerAndThirst) {
	Write("DomainPrimitives.lua", R"(
return function(ctx)
	local container = ctx:drinkContainer(ctx.ovict)
	if container == nil or not container.isWater then return false end
	ctx:fillDrinkContainer(ctx.ovict, "water", container.capacity - container.amount)
	ctx:setThirst(ctx.cvict, 0)
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75111, "DomainCaster");
	auto *target = MakeCharacter(75112, "DomainTarget");
	GET_COND(target, condition::kThirst) = 31;
	auto *object = MakeObject();
	object->set_type(EObjType::kLiquidContainer);
	object->set_val(0, 10);
	object->set_val(1, 3);
	object->set_val(2, LIQ_WATER);
	object->set_weight(4);
	PlaceObjToInventory(object, caster);

	ActionContext ctx(caster, ESpell::kCreateWater, 1, {});
	ctx.cvict = target;
	ctx.ovict = object;
	const auto result = LuaManualDispatcher::Run("DomainPrimitives", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kSuccess, result.stage_result);
	EXPECT_EQ(10, object->get_val(1));
	EXPECT_EQ(LIQ_WATER, object->get_val(2));
	EXPECT_EQ(11, object->get_weight());
	EXPECT_EQ(0, GET_COND(target, condition::kThirst));
}

TEST_F(LuaManualRegistryTest, RetainedSpellApiRejectsInactiveRuntime) {
	Write("RetainedApi.lua", R"(
local saved
return function(ctx)
	if saved then saved:sendSpellMessage("kCustomMsgOne", "caster") end
	saved = ctx
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75021, "RetainedApiCaster");
	ActionContext ctx(caster, ESpell::kUndefined, 1, {});
	const auto first = LuaManualDispatcher::Run("RetainedApi", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, first.status);
	const auto second = LuaManualDispatcher::Run("RetainedApi", ctx);
	EXPECT_EQ(ELuaManualStatus::kRuntimeError, second.status);
}

TEST_F(LuaManualRegistryTest, NestedSpellHandlerRestoresOuterInstructionBudget) {
	Write("InnerBudget.lua", "return function(ctx) return true end\n");
	Write("OuterBudget.lua", R"(
return function(ctx)
	ctx:runDamage()
	while true do end
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->run_stage = [](lua_scripting::ELuaSpellStage, long) {
		const auto nested = lua_scripting::LuaScriptEngine::RunSpellHandler("InnerBudget", {});
		return nested.status == lua_scripting::ELuaSpellHandlerStatus::kExecuted
				? std::optional{lua_scripting::ELuaSpellStageResult::kSuccess}
				: std::optional{lua_scripting::ELuaSpellStageResult::kFail};
	};
	lua_scripting::LuaSpellContext ctx;
	ctx.cvict_uid = 75031;
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("OuterBudget", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, NestedSpellHandlerHonorsRecursionLimit) {
	Write("RecursiveStage.lua", "return function(ctx) ctx:runDamage() return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	lua_scripting::LuaSpellContext ctx;
	ctx.cvict_uid = 75041;
	ctx.operations = operations;
	operations->run_stage = [&ctx](lua_scripting::ELuaSpellStage, long)
			-> std::optional<lua_scripting::ELuaSpellStageResult> {
		const auto nested = lua_scripting::LuaScriptEngine::RunSpellHandler("RecursiveStage", ctx);
		return nested.status == lua_scripting::ELuaSpellHandlerStatus::kExecuted
				? std::optional{lua_scripting::ELuaSpellStageResult::kSuccess}
				: std::nullopt;
	};
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("RecursiveStage", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, EntityViewsExposeOnlySafeLiveSurface) {
	auto *caster = MakeCharacter(73001, "StageThreeCaster");
	Write("SafeView.lua", R"(
return function(ctx)
	if not (ctx.caster.name == "StageThreeCaster"
		and ctx.caster.uid == 73001
		and ctx.caster:isValid()
		and ctx.caster.send ~= nil
		and ctx.caster.teleport == nil
		and ctx.caster.purge == nil
		and getmetatable(ctx.caster) == "locked") then return false end
	ctx.caster:send("stage three message smoke")
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SafeView", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, RejectsWritesToReadOnlyContextFields) {
	Write("ReadonlyContext.lua", "return function(ctx) ctx.level = 1 return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("ReadonlyContext", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, RejectsInvalidTickDuration) {
	Write("InvalidTick.lua", "return function(ctx) ctx.tickDuration = -2 return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("InvalidTick", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
	EXPECT_EQ(-1, result.tick_duration);
}

TEST_F(LuaManualRegistryTest, MudWaitIsUnavailable) {
	Write("NoWait.lua", R"(
return function(ctx)
	if type(mud) ~= "table" or getmetatable(mud) ~= "locked" then return false end
	return mud.wait(1)
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("NoWait", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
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
