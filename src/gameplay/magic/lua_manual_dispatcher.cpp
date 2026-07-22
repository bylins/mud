#include "lua_manual_dispatcher.h"

#include "engine/scripting/lua/lua_script_engine.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/room_data.h"
#include "gameplay/magic/magic.h"
#include "gameplay/magic/magic_utils.h"

namespace {

lua_scripting::LuaSpellContext BuildLuaSpellContext(const ActionContext &ctx) {
	lua_scripting::LuaSpellContext result;
	result.caster_uid = ctx.caster() ? ctx.caster()->get_uid() : 0;
	result.cvict_uid = ctx.cvict ? ctx.cvict->get_uid() : 0;
	result.ovict_id = ctx.ovict ? static_cast<std::uint64_t>(ctx.ovict->get_id()) : 0;
	result.rvict_vnum = ctx.rvict ? static_cast<int>(ctx.rvict->vnum) : -1;
	result.spell_id = static_cast<int>(ctx.spell_id());
	result.level = ctx.level;
	result.base_level = ctx.base_level();
	result.argument = ctx.argument();
	result.potency = CalcCastPotency(ctx.potency());
	result.area_coefficient = ctx.area_coeff;
	result.is_entry_action = ctx.is_entry_action;
	result.tick_duration = ctx.GetTickDuration();
	result.trigger_return = ctx.GetTriggerReturn();

	const auto &event = ctx.Event();
	result.event.valid = event.valid();
	result.event.trigger = static_cast<int>(event.trigger);
	result.event.amount = event.amount;
	result.event.weapon_id = event.weapon ? static_cast<std::uint64_t>(event.weapon->get_id()) : 0;
	result.event.skill = static_cast<int>(event.skill);
	result.event.actor_uid = event.actor ? event.actor->get_uid() : 0;
	result.event.points_category = event.points_category;
	return result;
}

void ApplyLuaSpellOutputs(ActionContext &ctx, const lua_scripting::LuaSpellHandlerResult &result) {
	ctx.SetTickDuration(result.tick_duration);
	if (result.trigger_return) {
		ctx.SetTriggerReturn(*result.trigger_return);
	} else {
		ctx.ClearTriggerReturn();
	}
}

} // namespace

LuaManualResult LuaManualDispatcher::Run(std::string_view handler_name, ActionContext &ctx) {
	const auto spell_ctx = BuildLuaSpellContext(ctx);
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler(handler_name, spell_ctx);

	switch (result.status) {
		case lua_scripting::ELuaSpellHandlerStatus::kExecuted:
			ApplyLuaSpellOutputs(ctx, result);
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
