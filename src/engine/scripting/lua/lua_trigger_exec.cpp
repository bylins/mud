#include "engine/scripting/lua/lua_trigger_exec.h"

#if defined(WITH_LUAJIT_PROTOTYPE)

#include "engine/entities/room_data.h"
#include "engine/scripting/dg_scripts.h"

#include <cmath>
#include <limits>
#include <memory>

namespace lua_scripting {

namespace {

constexpr int kMaxLuaProcedureDepth = 512;
bool g_fail_next_global_registration_for_testing = false;

bool IsValidTriggerRnum(int rnum)
{
	return rnum >= 0 && rnum < top_of_trigt && trig_index && trig_index[rnum] && trig_index[rnum]->proto;
}

bool GetTriggerVnumArgument(const sol::object &value, int &result)
{
	if (value.get_type() != sol::type::number)
	{
		return false;
	}

	const auto numeric_value = value.as<double>();
	if (!std::isfinite(numeric_value)
		|| std::floor(numeric_value) != numeric_value
		|| numeric_value <= 0
		|| numeric_value > std::numeric_limits<int>::max())
	{
		return false;
	}

	result = static_cast<int>(numeric_value);
	return true;
}

void SetExecOwnerContext(LuaTriggerContext &ctx, const LuaTriggerTarget &target)
{
	ctx.owner = nullptr;
	ctx.owner_obj = nullptr;
	ctx.owner_room = nullptr;

	switch (target.type)
	{
		case LuaTriggerOwnerType::Mob:
			ctx.owner = target.mob;
			ctx.trigger_type = MOB_TRIGGER;
			break;
		case LuaTriggerOwnerType::Object:
			ctx.owner_obj = target.object;
			ctx.trigger_type = OBJ_TRIGGER;
			break;
		case LuaTriggerOwnerType::Room:
			ctx.owner_room = world[target.room];
			ctx.trigger_type = WLD_TRIGGER;
			break;
	}
}

} // namespace

void FailNextMudExecGlobalRegistrationForTesting()
{
	g_fail_next_global_registration_for_testing = true;
}

namespace {

bool StoreArgument(LuaProcedureValues &values, const std::string &key, const sol::object &value)
{
	switch (value.get_type())
	{
		case sol::type::lua_nil: values.erase(key); break;
		case sol::type::boolean: values[key] = value.as<bool>(); break;
		case sol::type::number: values[key] = value.as<double>(); break;
		case sol::type::string: values[key] = value.as<std::string>(); break;
		default: return false;
	}
	return true;
}

bool StartProcedure(LuaRuntimeContext runtime, const sol::object &vnum, const sol::object &target_object,
	sol::optional<sol::object> args, LuaProcedureFrame &frame, int &result)
{
	int trigger_vnum = 0;
	if (!GetTriggerVnumArgument(vnum, trigger_vnum))
	{
		return LogLuaApiError(runtime, "Lua procedure: invalid trigger vnum");
	}

	const auto target = ResolveLuaTriggerTarget(target_object);
	if (!target || !target->script)
	{
		return LogLuaApiError(runtime, "Lua procedure: invalid or stale target");
	}

	auto *original = target->script->script_trig_list.find_by_vnum(trigger_vnum);
	if (!original || original->is_runned)
	{
		return LogLuaApiError(runtime, "Lua procedure: trigger is not attached to target");
	}

	if (original->get_script_language() != TriggerScriptLanguage::Lua)
	{
		return LogLuaApiError(runtime, "Lua procedure: attached trigger is not Lua");
	}

	if (!runtime.trigger_context || !runtime.procedure)
	{
		return LogLuaApiError(runtime, "Lua procedure: current trigger context is unavailable");
	}

	if (runtime.exec_depth >= kMaxLuaProcedureDepth)
	{
		return LogLuaApiError(runtime, "Lua procedure: recursion limit exceeded");
	}

	const auto rnum = original->get_rnum();
	if (!IsValidTriggerRnum(rnum))
	{
		return LogLuaApiError(runtime, "Lua procedure: attached trigger prototype is unavailable");
	}

	*frame.args = *runtime.procedure->args;
	if (args && args->valid())
	{
		if (!args->is<sol::table>())
		{
			return LogLuaApiError(runtime, "procedure arguments must be a table");
		}
		for (const auto &entry : args->as<sol::table>())
		{
			if (entry.first.get_type() != sol::type::string
				|| !StoreArgument(*frame.args, entry.first.as<std::string>(), entry.second))
			{
				return LogLuaApiError(runtime, "procedure arguments require string keys and scalar values");
			}
		}
	}

	auto clone = std::make_unique<Trigger>(*trig_index[rnum]->proto);
	clone->is_runned = true;
	if (!target->script->script_trig_list.add(clone.get(), false))
	{
		return LogLuaApiError(runtime, "Lua procedure: clone registration failed");
	}

	++trig_index[rnum]->total_online;
	const bool force_registration_failure = g_fail_next_global_registration_for_testing;
	g_fail_next_global_registration_for_testing = false;
	if (force_registration_failure || !trigger_list.add(clone.get()))
	{
		auto *failed_clone = clone.release();
		target->script->script_trig_list.remove(failed_clone);
		return LogLuaApiError(runtime, "Lua procedure: clone registration failed");
	}

	auto child_context = *runtime.trigger_context;
	child_context.trigger = clone.get();
	SetExecOwnerContext(child_context, *target);

	auto *child_trigger = clone.release();
	result = LuaScriptEngine::RunTrigger(child_trigger, child_context, runtime.exec_depth + 1, &frame);
	return true;
}

// Yield the caller without scheduling a wakeup. The engine retires the caller
// at this boundary, even when run() was invoked in a nested Lua function.
int RunProcedure(lua_State *state)
{
	const int nargs = lua_gettop(state);
	lua_pushvalue(state, lua_upvalueindex(1));
	lua_insert(state, 1);
	lua_call(state, nargs, 3);
	if (lua_tointeger(state, -1) != 0)
	{
		return lua_yield(state, 1);
	}
	lua_pop(state, 1);
	return 2;
}

} // namespace

sol::table BuildProcedureValuesView(sol::state &lua, std::shared_ptr<LuaProcedureValues> values)
{
	auto view = lua.create_table();
	auto meta = lua.create_table();
	meta[sol::meta_function::index] = [&lua, values](sol::object, const std::string &key) -> sol::object {
		const auto it = values->find(key);
		if (it == values->end())
		{
			return sol::make_object(lua, sol::lua_nil);
		}
		return std::visit([&lua](const auto &value) { return sol::make_object(lua, value); }, it->second);
	};
	meta[sol::meta_function::new_index] = [values](sol::object, const std::string &key, const sol::object &value) {
		if (!StoreArgument(*values, key, value))
		{
			throw sol::error("procedure variables require a string, number or boolean");
		}
	};
	view[sol::metatable_key] = meta;
	return view;
}

void BindLuaProcedures(sol::state &lua, sol::table mud, LuaRuntimeContext *runtime)
{
	auto call = [&lua, runtime](bool run, sol::object vnum, sol::object target, sol::optional<sol::object> args) {
		LuaProcedureFrame frame;
		int result = runtime->default_result;
		const bool started = StartProcedure(*runtime, vnum, target, args, frame, result);
		if (run && started)
		{
			runtime->default_result = result;
		}
		auto output = started ? sol::make_object(lua, BuildProcedureValuesView(lua, frame.out))
		                      : sol::make_object(lua, sol::lua_nil);
		return std::make_tuple(started, output, result);
	};
	mud["exec"] = [call](sol::object vnum, sol::object target, sol::optional<sol::object> args) {
		auto [started, output, result] = call(false, vnum, target, args);
		return std::make_tuple(started, output);
	};
	sol::function start_run = sol::make_object(lua, sol::as_function(
		[call](sol::object vnum, sol::object target, sol::optional<sol::object> args) {
			return call(true, vnum, target, args);
		}));
	start_run.push();
	lua_pushcclosure(lua.lua_state(), RunProcedure, 1);
	mud["run"] = sol::stack_object(lua.lua_state(), -1);
	lua_pop(lua.lua_state(), 1);
}

} // namespace lua_scripting

#endif // WITH_LUAJIT_PROTOTYPE

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
