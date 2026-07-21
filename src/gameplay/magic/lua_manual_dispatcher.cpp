#include "lua_manual_dispatcher.h"

#include "engine/scripting/lua/lua_script_engine.h"
#include "gameplay/magic/magic.h"

LuaManualResult LuaManualDispatcher::Run(std::string_view handler_name, ActionContext &ctx) {
	// Stage 3 populates this safe projection from ActionContext. The stage-1 registry
	// is intentionally empty, so no cast state needs to cross the runtime boundary yet.
	(void)ctx;
	const lua_scripting::LuaSpellContext spell_ctx;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler(handler_name, spell_ctx);

	switch (result.status) {
		case lua_scripting::ELuaSpellHandlerStatus::kExecuted:
			return {ELuaManualStatus::kExecuted,
					result.success ? EStageResult::kSuccess : EStageResult::kBreak};
		case lua_scripting::ELuaSpellHandlerStatus::kNotFound:
			return {ELuaManualStatus::kNotFound, EStageResult::kSuccess};
		case lua_scripting::ELuaSpellHandlerStatus::kUnavailable:
			return {ELuaManualStatus::kUnavailable, EStageResult::kSuccess};
		case lua_scripting::ELuaSpellHandlerStatus::kRuntimeError:
			return {ELuaManualStatus::kRuntimeError, EStageResult::kSuccess};
	}

	return {ELuaManualStatus::kRuntimeError, EStageResult::kSuccess};
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
