#include "engine/scripting/lua/lua_internal.h"
#include "engine/scripting/lua/lua_trigger_exec.h"

#include "engine/scripting/dg_scripts.h"
#include "utils/logger.h"

#include "engine/db/world_characters.h"
#include "engine/db/world_objects.h"
#include "engine/entities/obj_data.h"
#include "engine/scripting/dg_event.h"

#include <algorithm>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace lua_scripting {

#if defined(WITH_LUAJIT_PROTOTYPE)

namespace {

struct LuaWaitState {
	lua_State *thread = nullptr;
	int thread_ref = LUA_NOREF;
	int entrypoint_ref = LUA_NOREF;
	int ctx_ref = LUA_NOREF;
	TriggerEvent event;
	TriggerEventObserver::shared_ptr trigger_observer;
	LuaTriggerContext ctx;
	LuaRuntimeContext runtime;
	LuaProcedureFrame procedure;
	long owner_uid = 0;
	object_id_t owner_obj_id = 0;
	long actor_uid = 0;
	long victim_uid = 0;
	object_id_t object_id = 0;
	bool is_exec_clone = false;
	Trigger *exec_clone = nullptr;
	LuaTriggerOwnerType exec_owner_type = LuaTriggerOwnerType::Mob;
	RoomVnum exec_owner_room_vnum = 0;
	bool waiting = false;
	bool finished = false;
	bool cancelled = false;
};

struct LuaWaitEventData {
	wait_event_data dg;
	unsigned long long wait_id = 0;
};

struct DeferredExecCloneCleanup {
	Trigger *clone = nullptr;
	LuaTriggerOwnerType owner_type = LuaTriggerOwnerType::Mob;
	long owner_uid = 0;
	object_id_t owner_obj_id = 0;
	RoomVnum owner_room_vnum = 0;
};

class LuaWaitTriggerObserver : public TriggerEventObserver {
 public:
	explicit LuaWaitTriggerObserver(unsigned long long wait_id) : m_wait_id(wait_id) {}
	void notify(Trigger *trigger) override;

 private:
	unsigned long long m_wait_id;
};

CharData *ResolveCharacterByUid(long uid);
ObjData *ResolveObjectById(object_id_t id);
RoomRnum ResolveObjectRoom(ObjData *obj, int depth = 0);
RoomRnum ResolveOwnerRoom(const LuaTriggerContext &ctx);
Script *ResolveExecCloneOwner(const DeferredExecCloneCleanup &cleanup);
void RemoveExecClone(const std::shared_ptr<LuaWaitState> &state);
void RemoveExecClone(const DeferredExecCloneCleanup &cleanup);
void MarkLuaTriggerFinished(Trigger *trigger);

sol::state &LuaVm()
{
	static auto *lua = []() {
		auto *state = new sol::state();
		state->open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
		HardenLuaState(*state);
		ConfigureLuaGc(*state);
		return state;
	}();
	return *lua;
}

std::string GetLuaTriggerChunkName(Trigger *trigger)
{
	return "trigger:" + std::to_string(GetTriggerVnum(trigger));
}

sol::object BuildLuaEntrypoint(sol::state &lua, sol::protected_function chunk, LuaRuntimeContext runtime)
{
	const sol::load_result load_result = lua.load(R"(
		return function(chunk)
			return function(ctx)
				local result = chunk()
				if type(result) == "function" then
					return result(ctx)
				end
				return result
			end
		end
	)", "lua_trigger_entrypoint_factory");
	if (!load_result.valid())
	{
		const sol::error err = load_result;
		LogLuaError(runtime, "entrypoint", err);
		return sol::make_object(lua, sol::lua_nil);
	}

	sol::protected_function factory_chunk = load_result;
	const auto factory_result = factory_chunk();
	if (!factory_result.valid())
	{
		const sol::error err = factory_result;
		LogLuaError(runtime, "entrypoint", err);
		return sol::make_object(lua, sol::lua_nil);
	}

	sol::protected_function factory = factory_result.get<sol::object>(0);
	const auto entrypoint_result = factory(chunk);
	if (!entrypoint_result.valid())
	{
		const sol::error err = entrypoint_result;
		LogLuaError(runtime, "entrypoint", err);
		return sol::make_object(lua, sol::lua_nil);
	}
	if (entrypoint_result.return_count() == 0)
	{
		sol::error err("Lua trigger entrypoint factory returned no value");
		LogLuaError(runtime, "entrypoint", err);
		return sol::make_object(lua, sol::lua_nil);
	}

	const sol::object entrypoint = entrypoint_result.get<sol::object>(0);
	if (entrypoint.get_type() != sol::type::function)
	{
		sol::error err("Lua trigger entrypoint factory did not return a function");
		LogLuaError(runtime, "entrypoint", err);
		return sol::make_object(lua, sol::lua_nil);
	}

	return entrypoint;
}

std::shared_ptr<LuaWaitState> MakeLuaState()
{
	return std::make_shared<LuaWaitState>();
}

void RetireLuaState(const std::shared_ptr<LuaWaitState> &state)
{
	if (!state)
	{
		return;
	}

	state->ctx.trigger = nullptr;
	state->ctx.owner = nullptr;
	state->ctx.actor = nullptr;
	state->ctx.victim = nullptr;
	state->ctx.owner_obj = nullptr;
	state->ctx.object = nullptr;
	state->ctx.owner_room = nullptr;
	state->runtime = LuaRuntimeContext{};
}

void ReleaseLuaReferences(const std::shared_ptr<LuaWaitState> &state)
{
	if (state->thread_ref != LUA_NOREF)
	{
		if (state->thread)
		{
			lua_settop(state->thread, 0);
		}
		luaL_unref(LuaVm().lua_state(), LUA_REGISTRYINDEX, state->thread_ref);
		state->thread_ref = LUA_NOREF;
		state->thread = nullptr;
	}
	if (state->entrypoint_ref != LUA_NOREF)
	{
		luaL_unref(LuaVm().lua_state(), LUA_REGISTRYINDEX, state->entrypoint_ref);
		state->entrypoint_ref = LUA_NOREF;
	}
	if (state->ctx_ref != LUA_NOREF)
	{
		luaL_unref(LuaVm().lua_state(), LUA_REGISTRYINDEX, state->ctx_ref);
		state->ctx_ref = LUA_NOREF;
	}
}

void FinishUnregisteredLuaState(const std::shared_ptr<LuaWaitState> &state)
{
	if (!state)
	{
		return;
	}

	MarkLuaTriggerFinished(state->runtime.trigger);
	RetireLuaState(state);
	RemoveExecClone(state);
}

void MarkLuaTriggerFinished(Trigger *trigger)
{
	if (trigger)
	{
		GET_TRIG_DEPTH(trigger) = 0;
	}
}

class LuaWaitRegistry {
 public:
	static LuaWaitRegistry &Instance()
	{
		static LuaWaitRegistry registry;
		return registry;
	}

	void Add(const std::shared_ptr<LuaWaitState> &state)
	{
		const auto id = ++m_next_id;
		m_waits[id] = state;
		m_state_ids[state.get()] = id;
		state->trigger_observer = std::make_shared<LuaWaitTriggerObserver>(id);
		trigger_list.register_remove_observer(state->runtime.trigger, state->trigger_observer);
	}

	unsigned long long FindId(const LuaWaitState *state) const
	{
		const auto it = m_state_ids.find(state);
		return it == m_state_ids.end() ? 0 : it->second;
	}

	void Remove(unsigned long long id,
		bool unregister_trigger_observer = true,
		bool remove_exec_clone = true)
	{
		auto it = m_waits.find(id);
		if (it == m_waits.end())
		{
			return;
		}

		auto state = it->second;
		if (state->event.time_remaining > 0)
		{
			auto *event_data = static_cast<LuaWaitEventData *>(state->event.info);
			remove_event(state->event);
			delete event_data;
		}
		state->event.time_remaining = 0;
		state->event.info = nullptr;
		MarkLuaTriggerFinished(state->runtime.trigger);
		if (unregister_trigger_observer && state->trigger_observer && state->runtime.trigger)
		{
			trigger_list.unregister_remove_observer(state->runtime.trigger, state->trigger_observer);
		}
		state->trigger_observer.reset();
		ReleaseLuaReferences(state);
		state->finished = true;
		m_state_ids.erase(state.get());
		m_waits.erase(it);
		RetireLuaState(state);
		if (remove_exec_clone)
		{
			RemoveExecClone(state);
		}
	}

	void Cancel(unsigned long long id,
		bool unregister_trigger_observer = true,
		bool remove_exec_clone = false)
	{
		auto it = m_waits.find(id);
		if (it == m_waits.end())
		{
			return;
		}
		it->second->cancelled = true;
		Remove(id, unregister_trigger_observer, remove_exec_clone);
	}

	void CancelForOwner(CharData *owner)
	{
		if (!owner)
		{
			return;
		}

		std::vector<unsigned long long> ids;
		const auto owner_uid = owner->get_uid();
		for (const auto &[id, state] : m_waits)
		{
			if (state->owner_uid == owner_uid)
			{
				ids.push_back(id);
			}
		}
		for (const auto id : ids)
		{
			Cancel(id, true, false);
		}
	}

	void CancelForTrigger(Trigger *trigger)
	{
		std::vector<unsigned long long> ids;
		for (const auto &[id, state] : m_waits)
		{
			if (state->runtime.trigger == trigger)
			{
				ids.push_back(id);
			}
		}
		for (const auto id : ids)
		{
			Cancel(id, true, false);
		}
	}

	void CancelForObject(ObjData *obj)
	{
		if (!obj)
		{
			return;
		}

		std::vector<unsigned long long> ids;
		const auto owner_obj_id = obj->get_id();
		for (const auto &[id, state] : m_waits)
		{
			if (state->owner_obj_id == owner_obj_id)
			{
				ids.push_back(id);
			}
		}
		for (const auto id : ids)
		{
			Cancel(id, true, false);
		}
	}

	void CancelForTemporaryTriggerRemoval(unsigned long long id)
	{
		auto it = m_waits.find(id);
		if (it == m_waits.end())
		{
			return;
		}

		const auto &state = it->second;
		if (state->is_exec_clone && state->exec_clone)
		{
			// GlobalTriggersStorage may remove and immediately re-add the same instance
			// during OLC updates or rnum rebinding. Deleting it from this observer would
			// recursively enter GlobalTriggersStorage::remove, so defer owner-list cleanup.
			const auto already_queued = std::find_if(m_deferred_exec_clones.begin(),
				m_deferred_exec_clones.end(),
				[clone = state->exec_clone](const auto &cleanup) { return cleanup.clone == clone; });
			if (already_queued == m_deferred_exec_clones.end())
			{
				m_deferred_exec_clones.push_back({state->exec_clone,
					state->exec_owner_type,
					state->owner_uid,
					state->owner_obj_id,
					state->exec_owner_room_vnum});
			}
		}

		Cancel(id, false, false);
	}

	void CleanupDeferredExecClones()
	{
		std::vector<DeferredExecCloneCleanup> pending;
		pending.swap(m_deferred_exec_clones);
		for (const auto &cleanup : pending)
		{
			RemoveExecClone(cleanup);
		}
	}

	void Resume(unsigned long long id)
	{
		auto it = m_waits.find(id);
		if (it == m_waits.end())
		{
			return;
		}

		auto state = it->second;
		state->event.time_remaining = 0;
		state->event.info = nullptr;
		if (!CanResume(*state))
		{
			Remove(id);
			return;
		}
		if (state->ctx_ref != LUA_NOREF)
		{
			auto &lua = LuaVm();
			lua_State *main_state = lua.lua_state();
			lua_rawgeti(main_state, LUA_REGISTRYINDEX, state->ctx_ref);
			sol::table lua_ctx(sol::stack_object(main_state, -1));
			RefreshLuaContext(lua, lua_ctx, state->ctx, state->runtime);
			lua_pop(main_state, 1);
		}

		LuaExecutionBudget budget;
		int status = 0;
		{
			LuaRuntimeLimitsScope limits(state->thread, budget);
			state->waiting = false;
			status = (lua_resume)(state->thread, 0);
		}
		HandleResumeResult(id, *state, status);
	}

	bool Schedule(LuaRuntimeContext runtime, int pulses)
	{
		auto *state = static_cast<LuaWaitState *>(runtime.wait_state);
		if (!state || pulses <= 0 || state->waiting)
		{
			return false;
		}

		const auto id = FindId(state);
		if (id == 0)
		{
			return false;
		}

		auto *event_data = new LuaWaitEventData;
		event_data->dg.trigger = runtime.trigger;
		event_data->dg.go = runtime.owner;
		event_data->dg.type = state->ctx.trigger_type;
		event_data->wait_id = id;
		state->event = add_event(pulses, LuaWaitEvent, event_data);
		state->waiting = true;
		return true;
	}

 private:
	static EVENT(LuaWaitEvent)
	{
		auto *event_data = static_cast<LuaWaitEventData *>(info);
		const auto id = event_data->wait_id;
		delete event_data;
		Instance().Resume(id);
	}

	static bool CanResume(LuaWaitState &state)
	{
		if (state.cancelled || !state.runtime.trigger)
		{
			return false;
		}
		if (state.owner_uid != 0)
		{
			auto *owner = ResolveCharacterByUid(state.owner_uid);
			if (!owner)
			{
				return false;
			}
			state.ctx.owner = owner;
			state.runtime.owner = owner;
		}
		if (state.owner_obj_id != 0 && !ResolveObjectById(state.owner_obj_id))
		{
			return false;
		}
		if (state.owner_obj_id != 0)
		{
			state.ctx.owner_obj = ResolveObjectById(state.owner_obj_id);
		}
		state.ctx.actor = state.actor_uid != 0 ? ResolveCharacterByUid(state.actor_uid) : nullptr;
		state.ctx.victim = state.victim_uid != 0 ? ResolveCharacterByUid(state.victim_uid) : nullptr;
		state.ctx.object = state.object_id != 0 ? ResolveObjectById(state.object_id) : nullptr;
		state.runtime.owner_obj = state.ctx.owner_obj;
		state.runtime.owner_room = ResolveOwnerRoom(state.ctx);
		return true;
	}

	static void HandleResumeResult(unsigned long long id, LuaWaitState &state, int status)
	{
		if (status == LUA_YIELD)
		{
			if (!state.waiting)
			{
				Instance().Remove(id);
			}
			return;
		}

		if (status != 0)
		{
			const char *message = lua_tostring(state.thread, -1);
			sol::error err(message ? message : "Lua resume failed");
			LogLuaError(state.runtime, "resume", err);
		}
		Instance().Remove(id);
	}

	unsigned long long m_next_id = 0;
	std::unordered_map<unsigned long long, std::shared_ptr<LuaWaitState>> m_waits;
	std::unordered_map<const LuaWaitState *, unsigned long long> m_state_ids;
	std::vector<DeferredExecCloneCleanup> m_deferred_exec_clones;
};

CharData *ResolveCharacterByUid(long uid)
{
	CharData *result = nullptr;
	character_list.foreach([uid, &result](const CharData::shared_ptr &ch) {
		if (!result && ch && ch->get_uid() == uid && !ch->purged())
		{
			result = ch.get();
		}
	});
	return result;
}

ObjData *ResolveObjectById(object_id_t id)
{
	if (id == 0)
	{
		return nullptr;
	}

	auto obj = world_objects.find_by_id(id);
	return obj && !obj->get_extracted_list() ? obj.get() : nullptr;
}

RoomRnum ResolveObjectRoom(ObjData *obj, int depth)
{
	if (!obj || depth > 16)
	{
		return kNowhere;
	}
	if (obj->get_in_room() != kNowhere)
	{
		return obj->get_in_room();
	}
	if (obj->get_carried_by())
	{
		return obj->get_carried_by()->in_room;
	}
	if (obj->get_worn_by())
	{
		return obj->get_worn_by()->in_room;
	}
	return ResolveObjectRoom(obj->get_in_obj(), depth + 1);
}

RoomRnum ResolveOwnerRoom(const LuaTriggerContext &ctx)
{
	if (ctx.owner && ctx.owner->in_room != kNowhere)
	{
		return ctx.owner->in_room;
	}
	if (ctx.owner_obj)
	{
		return ResolveObjectRoom(ctx.owner_obj);
	}
	if (ctx.owner_room)
	{
		return GetRoomRnum(ctx.owner_room->vnum);
	}
	return kNowhere;
}

Script *ResolveExecCloneOwner(const DeferredExecCloneCleanup &cleanup)
{
	switch (cleanup.owner_type)
	{
		case LuaTriggerOwnerType::Mob:
		{
			auto *owner = ResolveCharacterByUid(cleanup.owner_uid);
			return owner && owner->script && !owner->script->is_purged() ? owner->script.get() : nullptr;
		}
		case LuaTriggerOwnerType::Object:
		{
			auto *owner = ResolveObjectById(cleanup.owner_obj_id);
			auto script = owner ? owner->get_script() : nullptr;
			return script && !script->is_purged() ? script.get() : nullptr;
		}
		case LuaTriggerOwnerType::Room:
		{
			const auto room = GetRoomRnum(cleanup.owner_room_vnum);
			if (!IsValidRoom(LuaRoomView{room}) || !world[room]->script || world[room]->script->is_purged())
			{
				return nullptr;
			}
			return world[room]->script.get();
		}
	}

	return nullptr;
}

void RemoveExecClone(const std::shared_ptr<LuaWaitState> &state)
{
	if (!state || !state->is_exec_clone || !state->exec_clone)
	{
		return;
	}

	const DeferredExecCloneCleanup cleanup{state->exec_clone,
		state->exec_owner_type,
		state->owner_uid,
		state->owner_obj_id,
		state->exec_owner_room_vnum};
	state->is_exec_clone = false;
	state->exec_clone = nullptr;
	RemoveExecClone(cleanup);
}

void RemoveExecClone(const DeferredExecCloneCleanup &cleanup)
{
	if (!cleanup.clone)
	{
		return;
	}

	auto *script = ResolveExecCloneOwner(cleanup);
	if (!script)
	{
		return;
	}

	bool attached = false;
	for (auto *trigger : script->script_trig_list)
	{
		if (trigger == cleanup.clone)
		{
			attached = true;
			break;
		}
	}
	if (attached)
	{
		script->script_trig_list.remove(cleanup.clone);
	}
}

void LuaWaitTriggerObserver::notify(Trigger *)
{
	LuaWaitRegistry::Instance().CancelForTemporaryTriggerRemoval(m_wait_id);
}

int StartCoroutine(const std::shared_ptr<LuaWaitState> &state)
{
	auto &lua = LuaVm();
	lua_State *main_state = lua.lua_state();
	state->thread = lua_newthread(main_state);
	state->thread_ref = luaL_ref(main_state, LUA_REGISTRYINDEX);
	lua_rawgeti(main_state, LUA_REGISTRYINDEX, state->entrypoint_ref);
	lua_xmove(main_state, state->thread, 1);
	lua_rawgeti(main_state, LUA_REGISTRYINDEX, state->ctx_ref);
	lua_xmove(main_state, state->thread, 1);

	LuaExecutionBudget budget;
	LuaRuntimeLimitsScope limits(state->thread, budget);
	const auto status = (lua_resume)(state->thread, 1);
	if (status == LUA_YIELD)
	{
		return state->runtime.default_result;
	}
	if (status != 0)
	{
		const char *message = lua_tostring(state->thread, -1);
		sol::error err(message ? message : "Lua coroutine failed");
		LogLuaError(state->runtime, "return_function", err);
		return 1;
	}
	if (lua_gettop(state->thread) == 0)
	{
		return state->runtime.default_result;
	}

	sol::object first(sol::stack_object(state->thread, 1));
	if (first.get_type() == sol::type::lua_nil)
	{
		return state->runtime.default_result;
	}
	if (first.is<bool>())
	{
		return first.as<bool>() ? 1 : 0;
	}
	if (first.get_type() == sol::type::number)
	{
		return first.as<int>();
	}
	LogLuaReturnDiagnostic(state->runtime, first);
	return 1;
}

} // namespace

bool CanLuaTriggerWait(Trigger *trigger)
{
	return trigger
		&& !(trigger->get_attach_type() == MOB_TRIGGER && IS_SET(GET_TRIG_TYPE(trigger), MTRIG_DEATH))
		&& !(trigger->get_attach_type() == OBJ_TRIGGER && IS_SET(GET_TRIG_TYPE(trigger), OTRIG_PURGE));
}

bool LuaWaitRegistrySchedule(LuaRuntimeContext runtime, int pulses)
{
	return LuaWaitRegistry::Instance().Schedule(runtime, pulses);
}

#endif // WITH_LUAJIT_PROTOTYPE

int LuaScriptEngine::RunTrigger(Trigger *trigger, const LuaTriggerContext &ctx, int exec_depth, LuaProcedureFrame *procedure)
{
	if (!trigger)
	{
		return 1;
	}

#if defined(WITH_LUAJIT_PROTOTYPE)
	if (GET_TRIG_DEPTH(trigger))
	{
		return 1;
	}

	auto &lua = LuaVm();
	auto state = MakeLuaState();
	state->ctx = ctx;
	if (procedure)
	{
		state->procedure = *procedure;
	}
	state->runtime.procedure = &state->procedure;
	state->owner_uid = ctx.owner ? ctx.owner->get_uid() : 0;
	state->owner_obj_id = ctx.owner_obj ? ctx.owner_obj->get_id() : 0;
	state->actor_uid = ctx.actor ? ctx.actor->get_uid() : 0;
	state->victim_uid = ctx.victim ? ctx.victim->get_uid() : 0;
	state->object_id = ctx.object ? ctx.object->get_id() : 0;
	state->is_exec_clone = trigger->is_runned && exec_depth > 1;
	state->exec_clone = state->is_exec_clone ? trigger : nullptr;
	if (state->is_exec_clone)
	{
		if (ctx.owner_obj)
		{
			state->exec_owner_type = LuaTriggerOwnerType::Object;
		}
		else if (ctx.owner_room)
		{
			state->exec_owner_type = LuaTriggerOwnerType::Room;
			state->exec_owner_room_vnum = ctx.owner_room->vnum;
		}
		else
		{
			state->exec_owner_type = LuaTriggerOwnerType::Mob;
		}
	}
	state->runtime.trigger = trigger;
	state->runtime.owner = ctx.owner;
	state->runtime.owner_obj = ctx.owner_obj;
	state->runtime.owner_room = ResolveOwnerRoom(ctx);
	state->runtime.trigger_context = &state->ctx;
	state->runtime.exec_depth = exec_depth > 0 ? exec_depth : 1;
	state->runtime.wait_state = state.get();
	GET_TRIG_DEPTH(trigger) = 1;

	sol::table lua_ctx = BuildLuaContext(lua, ctx, state->runtime);
	lua_ctx["args"] = BuildProcedureValuesView(lua, state->procedure.args);
	lua_ctx["out"] = BuildProcedureValuesView(lua, state->procedure.out);
	sol::environment environment(lua, sol::create, lua.globals());
	InstallLuaContextGlobals(lua, environment, lua_ctx);
	environment["ctx"] = lua_ctx;
	environment["mud"] = BuildMudNamespace(lua, &state->runtime);
	sol::object entrypoint_object = sol::make_object(lua, sol::lua_nil);
	{
		LuaExecutionBudget budget;
		LuaRuntimeLimitsScope limits(lua, budget);
		const sol::load_result load_result = lua.load(trigger->get_lua_script_source(), GetLuaTriggerChunkName(trigger));
		if (!load_result.valid())
		{
			const sol::error err = load_result;
			LogLuaError(state->runtime, "script", err);
		}
		else
		{
			sol::protected_function chunk = load_result;
			sol::set_environment(environment, chunk);
			entrypoint_object = BuildLuaEntrypoint(lua, chunk, state->runtime);
		}
	}
	if (entrypoint_object.get_type() != sol::type::function)
	{
		FinishUnregisteredLuaState(state);
		return 1;
	}
	sol::protected_function entrypoint = entrypoint_object;
	entrypoint.push();
	state->entrypoint_ref = luaL_ref(lua.lua_state(), LUA_REGISTRYINDEX);
	lua_ctx.push();
	state->ctx_ref = luaL_ref(lua.lua_state(), LUA_REGISTRYINDEX);

	// Death and purge callbacks finish synchronously. Keep them out of the
	// wait registry while still allowing run() to terminate their coroutine.
	if (!CanLuaTriggerWait(trigger))
	{
		const auto result = StartCoroutine(state);
		ReleaseLuaReferences(state);
		FinishUnregisteredLuaState(state);
		return result;
	}

	LuaWaitRegistry::Instance().Add(state);
	const auto result = StartCoroutine(state);
	if (!state->waiting)
	{
		const auto wait_id = LuaWaitRegistry::Instance().FindId(state.get());
		LuaWaitRegistry::Instance().Remove(wait_id);
	}
	return result;
#else
	(void) ctx;
	(void) exec_depth;
	(void) procedure;
	const auto trigger_rnum = trigger->get_rnum();
	const auto trigger_vnum = trigger_rnum >= 0 && trigger_rnum < top_of_trigt && trig_index && trig_index[trigger_rnum]
		? trig_index[trigger_rnum]->vnum
		: 0;
	char buf[kMaxStringLength];
	snprintf(buf,
		sizeof(buf),
		"ERROR: Lua trigger skipped because binary was built without LuaJIT support: name='%s', vnum=%d",
		GET_TRIG_NAME(trigger),
		trigger_vnum);
	mudlog(buf, BRF, kLvlBuilder, ERRLOG, true);
	return 1;
#endif
}

void LuaScriptEngine::CancelWaitsForOwner(CharData *owner)
{
#if defined(WITH_LUAJIT_PROTOTYPE)
	LuaWaitRegistry::Instance().CancelForOwner(owner);
#else
	(void) owner;
#endif
}

void LuaScriptEngine::CancelWaitsForObject(ObjData *obj)
{
#if defined(WITH_LUAJIT_PROTOTYPE)
	LuaWaitRegistry::Instance().CancelForObject(obj);
#else
	(void) obj;
#endif
}

void LuaScriptEngine::CancelWaitsForTrigger(Trigger *trigger)
{
#if defined(WITH_LUAJIT_PROTOTYPE)
	LuaWaitRegistry::Instance().CancelForTrigger(trigger);
#else
	(void) trigger;
#endif
}

void LuaScriptEngine::HeartbeatCleanup()
{
#if defined(WITH_LUAJIT_PROTOTYPE)
	LuaWaitRegistry::Instance().CleanupDeferredExecClones();
#endif
}

} // namespace lua_scripting

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
