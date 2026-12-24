#include "engine/scripting/lua/lua_internal.h"
#include "engine/scripting/lua/lua_trigger_exec.h"

#include "engine/scripting/dg_scripts.h"
#include "utils/logger.h"

#include "engine/db/world_characters.h"
#include "engine/db/world_objects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/room_data.h"
#include "engine/scripting/dg_event.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace lua_scripting {

namespace {

// Compiled unconditionally (no LuaJIT dependency), unlike actually running a handler.
std::string ReadLuaFile(const std::filesystem::path &path, std::string &error)
{
	std::ifstream input(path, std::ios::binary);
	if (!input)
	{
		error = "cannot open file '" + path.string() + "'";
		return {};
	}
	std::ostringstream buffer;
	buffer << input.rdbuf();
	if (input.bad())
	{
		error = "cannot read file '" + path.string() + "'";
		return {};
	}
	return buffer.str();
}

} // namespace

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
	object_id_t target_id = 0;
	std::weak_ptr<Script> owner_script;
	bool waiting = false;
	bool finished = false;
	bool cancelled = false;
	// Корутина сейчас внутри lua_resume: ее поток освобождает тот, кто ее запустил.
	bool running = false;
};

struct LuaSpellHandlerEntry {
	sol::protected_function function;
	std::filesystem::path source_path;
};

struct LuaSpellRegistryState {
	std::unordered_map<std::string, LuaSpellHandlerEntry> handlers;
	std::vector<std::string> handler_names;
};

struct LuaWaitEventData {
	wait_event_data dg;
	unsigned long long wait_id = 0;
};

struct DeferredExecCloneCleanup {
	Trigger *clone = nullptr;
	std::weak_ptr<Script> owner_script;
};

class LuaWaitTriggerObserver : public TriggerEventObserver {
 public:
	explicit LuaWaitTriggerObserver(unsigned long long wait_id) : m_wait_id(wait_id) {}
	void notify(Trigger *trigger) override;

 private:
	unsigned long long m_wait_id;
};

ObjData *ResolveObjectById(object_id_t id);
RoomRnum ResolveObjectRoom(ObjData *obj, int depth = 0);
RoomRnum ResolveOwnerRoom(const LuaTriggerContext &ctx);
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

std::shared_ptr<LuaSpellRegistryState> &LiveSpellRegistry()
{
	static auto registry = std::make_shared<LuaSpellRegistryState>();
	return registry;
}

std::string AsciiLower(std::string value)
{
	std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
		return static_cast<char>(std::tolower(ch));
	});
	return value;
}

std::string LuaErrorText(const std::filesystem::path &path, std::string_view phase, const sol::error &error)
{
	return "Lua manual handler " + std::string(phase) + " failed in '" + path.string() + "': " + error.what();
}

enum class ESpellViewKind {
	kChar,
	kObj,
	kRoom
};

bool IsSpellViewFieldAllowed(ESpellViewKind kind, std::string_view key)
{
	switch (kind)
	{
		case ESpellViewKind::kChar:
			return key == "name" || key == "uid" || key == "vnum" || key == "hp" || key == "maxHp"
					|| key == "mana" || key == "move" || key == "roomVnum" || key == "isNpc"
					|| key == "isPc" || key == "isImmortal" || key == "isGod" || key == "level"
					|| key == "intellect" || key == "position"
					|| key == "class" || key == "sex" || key == "hasAffect" || key == "isValid"
					|| key == "send";
		case ESpellViewKind::kObj:
			return key == "name" || key == "iname" || key == "rname" || key == "dname"
					|| key == "vname" || key == "tname" || key == "pname" || key == "id"
					|| key == "vnum" || key == "roomVnum" || key == "timer" || key == "isValid";
		case ESpellViewKind::kRoom:
			return key == "vnum" || key == "name" || key == "echo";
	}
	return false;
}

sol::object BuildRestrictedSpellView(sol::state &lua,
		std::function<sol::object()> full_view_builder,
		ESpellViewKind kind,
		const char *view_name)
{
	if (full_view_builder().get_type() == sol::type::lua_nil)
	{
		return sol::make_object(lua, sol::lua_nil);
	}

	sol::table view = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [full_view_builder = std::move(full_view_builder), kind](
			sol::this_state state, sol::object, const std::string &key) -> sol::object {
		sol::state_view lua(state);
		if (!IsSpellViewFieldAllowed(kind, key)) return sol::make_object(lua, sol::lua_nil);
		const auto full_view = full_view_builder();
		if (full_view.get_type() == sol::type::lua_nil) return sol::make_object(lua, sol::lua_nil);
		return full_view.as<sol::table>().get<sol::object>(key);
	};
	metatable[sol::meta_function::new_index] = [view_name](sol::this_state state) {
		return luaL_error(state, "%s spell view is read-only", view_name);
	};
	metatable["__metatable"] = "locked";
	view[sol::metatable_key] = metatable;
	return sol::make_object(lua, view);
}

sol::object BuildSpellCharView(sol::state &lua, long uid)
{
	return BuildRestrictedSpellView(lua, [&lua, uid] {
		return BuildCharView(lua, ResolveCharacterByUid(uid), {});
	}, ESpellViewKind::kChar, "character");
}

sol::object BuildSpellObjView(sol::state &lua, std::uint64_t id)
{
	return BuildRestrictedSpellView(lua, [&lua, id] {
		return BuildObjView(lua, ResolveObjectById(static_cast<object_id_t>(id)), {});
	}, ESpellViewKind::kObj, "object");
}

sol::object BuildSpellRoomView(sol::state &lua, int vnum)
{
	return BuildRestrictedSpellView(lua, [&lua, vnum] {
		const auto room = vnum >= 0 ? GetRoomRnum(static_cast<RoomVnum>(vnum)) : kNowhere;
		return BuildRoomView(lua, LuaRoomView{room}, {});
	}, ESpellViewKind::kRoom, "room");
}

sol::object BuildSpellEventView(sol::state &lua, const LuaSpellEventContext &event)
{
	sol::table view = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, event](
			sol::this_state state, sol::object, const std::string &key) -> sol::object {
		sol::state_view call_lua(state);
		if (key == "valid") return sol::make_object(call_lua, event.valid);
		if (key == "trigger") return sol::make_object(call_lua, event.trigger);
		if (key == "amount") return sol::make_object(call_lua, event.amount);
		if (key == "weapon") return BuildSpellObjView(lua, event.weapon_id);
		if (key == "skill") return sol::make_object(call_lua, event.skill);
		if (key == "actor") return BuildSpellCharView(lua, event.actor_uid);
		if (key == "pointsCategory") return sol::make_object(call_lua, event.points_category);
		return sol::make_object(call_lua, sol::lua_nil);
	};
	metatable[sol::meta_function::new_index] = [](sol::this_state state) {
		return luaL_error(state, "spell event view is read-only");
	};
	metatable["__metatable"] = "locked";
	view[sol::metatable_key] = metatable;
	return sol::make_object(lua, view);
}

std::optional<long> ResolveSpellCharArgument(const sol::object &value,
		const LuaSpellContext &source,
		long default_uid)
{
	if (value.get_type() == sol::type::lua_nil)
	{
		return default_uid != 0 ? std::optional<long>{default_uid} : std::nullopt;
	}
	if (value.is<std::string>())
	{
		const auto name = value.as<std::string>();
		if (name == "caster" && source.caster_uid != 0) return source.caster_uid;
		if (name == "cvict" && source.cvict_uid != 0) return source.cvict_uid;
		return std::nullopt;
	}
	if (value.get_type() == sol::type::table)
	{
		const auto uid = value.as<sol::table>().get<sol::optional<long>>("uid");
		if (uid && (*uid == source.caster_uid || *uid == source.cvict_uid)) return *uid;
	}
	return std::nullopt;
}

// Unlike ResolveSpellCharArgument, accepts any live uid, not just caster/cvict -- safe for
// read-only accessors; mutating operations independently re-check room co-location themselves.
std::optional<long> ResolveAnyCharArgument(const sol::object &value,
		const LuaSpellContext &source,
		long default_uid)
{
	if (value.get_type() == sol::type::lua_nil)
	{
		return default_uid != 0 ? std::optional<long>{default_uid} : std::nullopt;
	}
	if (value.is<long>())
	{
		return value.as<long>();
	}
	if (value.is<std::string>())
	{
		const auto name = value.as<std::string>();
		if (name == "caster" && source.caster_uid != 0) return source.caster_uid;
		if (name == "cvict" && source.cvict_uid != 0) return source.cvict_uid;
		return std::nullopt;
	}
	if (value.get_type() == sol::type::table)
	{
		const auto uid = value.as<sol::table>().get<sol::optional<long>>("uid");
		if (uid) return *uid;
	}
	return std::nullopt;
}

std::optional<std::uint64_t> ResolveSpellObjArgument(const sol::object &value,
		const LuaSpellContext &source)
{
	if (value.get_type() == sol::type::lua_nil)
	{
		return source.ovict_id != 0 ? std::optional<std::uint64_t>{source.ovict_id} : std::optional<std::uint64_t>{0};
	}
	if (value.is<std::string>())
	{
		return value.as<std::string>() == "ovict" && source.ovict_id != 0
				? std::optional<std::uint64_t>{source.ovict_id}
				: std::nullopt;
	}
	if (value.get_type() == sol::type::table)
	{
		// GCC false positive: sol2's getter for this key is misread as an out-of-bounds array
		// access (-Warray-bounds); the actual lua_getfield call is fine. MSVC lacks this pragma.
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
#endif
		const auto id = value.as<sol::table>().get<sol::optional<std::uint64_t>>("id");
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
		if (id && *id == source.ovict_id) return *id;
	}
	return std::nullopt;
}

const char *LuaSpellStageResultName(ELuaSpellStageResult result)
{
	switch (result)
	{
		case ELuaSpellStageResult::kBreak: return "break";
		case ELuaSpellStageResult::kContinue: return "continue";
		case ELuaSpellStageResult::kFail: return "fail";
		case ELuaSpellStageResult::kSuccess: return "success";
	}
	return "fail";
}

const char *LuaSpellPkActionName(int action)
{
	switch (action)
	{
		case 0: return "none";
		case 1: return "fight";
		case 2: return "revenge";
		case 3: return "kill";
	}
	return "none";
}

// A missing/mistyped key reads as an empty string; set_mob_identity rejects empty required
// fields, so a typo surfaces as a runtime error instead of a mis-configured mob.
LuaMobIdentity ParseMobIdentity(const sol::table &t)
{
	LuaMobIdentity identity;
	identity.sex = t.get_or("sex", std::string());
	identity.aliases = t.get_or("aliases", std::string());
	identity.nominative = t.get_or("nom", std::string());
	identity.genitive = t.get_or("gen", std::string());
	identity.dative = t.get_or("dat", std::string());
	identity.accusative = t.get_or("acc", std::string());
	identity.instrumental = t.get_or("ins", std::string());
	identity.prepositional = t.get_or("pre", std::string());
	identity.npc_name = t.get_or("npcName", std::string());
	identity.long_descr = t.get_or("longDescr", std::string());
	identity.description = t.get_or("description", std::string());
	return identity;
}

// sol2 keys a callable's Lua finalizer by its type name. GCC can give lambdas
// with different captures the same printed name. Use one concrete callable
// type per signature so every userdata sharing a finalizer has the same layout.
template <typename F>
sol::object BindSpellMethod(sol::state &lua, F method)
{
	return sol::make_object(lua, sol::as_function(std::function(std::move(method))));
}

sol::table BuildSpellLuaContext(sol::state &lua, std::shared_ptr<LuaSpellContext> source)
{
	sol::table ctx = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, source](
			sol::this_state, sol::object, const std::string &key) -> sol::object {
		if (key == "sendSpellMessage") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object message_key,
					sol::optional<sol::object> recipient) -> bool {
				if (!source->operations || !source->operations->send_spell_message || !message_key.is<std::string>()) {
					return luaL_error(call_state, "sendSpellMessage: unavailable API or invalid key");
				}
				sol::state_view call_lua(call_state);
				const auto uid = ResolveSpellCharArgument(recipient.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!uid || !source->operations->send_spell_message(message_key.as<std::string>(), *uid)) {
					return luaL_error(call_state, "sendSpellMessage: invalid recipient or message key");
				}
				return true;
			});
		}
		if (key == "spellAct") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object message_key,
					sol::object actor_arg, sol::object target_arg, sol::object object_arg,
					sol::optional<bool> hide_invisible, sol::optional<bool> arena_listen,
					sol::optional<std::string> recipient) -> bool {
				if (!source->operations || !source->operations->spell_act || !message_key.is<std::string>()) {
					return luaL_error(call_state, "spellAct: unavailable API or invalid key");
				}
				const auto actor = ResolveSpellCharArgument(actor_arg, *source, source->caster_uid);
				const auto target = ResolveSpellCharArgument(target_arg, *source, source->cvict_uid);
				const auto object = ResolveSpellObjArgument(object_arg, *source);
				if (!actor || !object || !source->operations->spell_act(
						message_key.as<std::string>(), *actor, target.value_or(0), *object,
						hide_invisible.value_or(false), arena_listen.value_or(false),
						recipient.value_or(std::string()))) {
					return luaL_error(call_state, "spellAct: invalid arguments or message key");
				}
				return true;
			});
		}
		auto build_stage = [&lua, source](ELuaSpellStage stage) {
			return BindSpellMethod(lua, [source, stage](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> std::string {
				if (!source->operations || !source->operations->run_stage) {
					luaL_error(call_state, "spell stage API is unavailable");
					return "fail";
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target) {
					luaL_error(call_state, "spell stage target must be ctx.caster or ctx.cvict");
					return "fail";
				}
				const auto result = source->operations->run_stage(stage, *target);
				if (!result) {
					luaL_error(call_state, "spell stage failed: context is inactive or target is invalid");
					return "fail";
				}
				return LuaSpellStageResultName(*result);
			});
		};
		if (key == "runDamage") return build_stage(ELuaSpellStage::kDamage);
		if (key == "runAffects") return build_stage(ELuaSpellStage::kAffects);
		if (key == "runUnaffects") return build_stage(ELuaSpellStage::kUnaffects);
		if (key == "runPoints") return build_stage(ELuaSpellStage::kPoints);
		if (key == "saving") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					sol::object saving_name, sol::optional<int> modifier) -> bool {
				if (!source->operations || !source->operations->saving || !saving_name.is<std::string>()) {
					return luaL_error(call_state, "saving: unavailable API or invalid saving name");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->saving(
						*target, saving_name.as<std::string>(), modifier.value_or(0)) : std::nullopt;
				if (!result) return luaL_error(call_state, "saving: invalid target or saving name");
				return *result;
			});
		}
		if (key == "pkActionType") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> std::string {
				if (!source->operations || !source->operations->pk_action_type) {
					luaL_error(call_state, "pkActionType: API is unavailable");
					return "none";
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->pk_action_type(*target) : std::nullopt;
				if (!result) {
					luaL_error(call_state, "pkActionType: invalid target");
					return "none";
				}
				return LuaSpellPkActionName(*result);
			});
		}
		if (key == "pkAgroAction") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->pk_agro_action) {
					return luaL_error(call_state, "pkAgroAction: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->pk_agro_action(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "pkAgroAction: invalid target");
				return *result;
			});
		}
		if (key == "antiSavingModifier") {
			return BindSpellMethod(lua, [source](sol::this_state call_state, sol::object,
					sol::optional<sol::object> target_arg) -> int {
				if (!source->operations || !source->operations->anti_saving_modifier) {
					luaL_error(call_state, "antiSavingModifier: API is unavailable");
					return 0;
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->anti_saving_modifier(*target) : std::nullopt;
				if (!result) {
					luaL_error(call_state, "antiSavingModifier: inactive spell context");
					return 0;
				}
				return *result;
			});
		}
		if (key == "isFearImmune") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->fear_immune) {
					return luaL_error(call_state, "isFearImmune: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->fear_immune(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "isFearImmune: invalid target");
				return *result;
			});
		}
		if (key == "flee") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->flee) {
					return luaL_error(call_state, "flee: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->flee(*target)) {
					return luaL_error(call_state, "flee: invalid target");
				}
				return true;
			});
		}
		if (key == "forgetSpells") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->forget_spells) {
					return luaL_error(call_state, "forgetSpells: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->forget_spells(*target)) {
					return luaL_error(call_state, "forgetSpells: invalid target");
				}
				return true;
			});
		}
		if (key == "identifyObject") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> object_arg, int power) -> bool {
				if (!source->operations || !source->operations->identify_object) {
					return luaL_error(call_state, "identifyObject: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto object = ResolveSpellObjArgument(object_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source);
				if (!object || *object == 0 || !source->operations->identify_object(*object, power)) {
					return luaL_error(call_state, "identifyObject: invalid object or power");
				}
				return true;
			});
		}
		if (key == "identifyCharacter" || key == "testerIdentifyCharacter") {
			const bool tester = key == "testerIdentifyCharacter";
			return BindSpellMethod(lua, [source, tester](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					sol::optional<int> power) -> bool {
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target) return luaL_error(call_state, "identifyCharacter: invalid target");
				if (tester) {
					if (!source->operations || !source->operations->tester_identify_character) {
						return luaL_error(call_state, "testerIdentifyCharacter: API is unavailable");
					}
					const auto result = source->operations->tester_identify_character(*target);
					if (!result) return luaL_error(call_state, "testerIdentifyCharacter: invalid target");
					return *result;
				}
				if (!source->operations || !source->operations->identify_character || !power
						|| !source->operations->identify_character(*target, *power)) {
					return luaL_error(call_state, "identifyCharacter: invalid target or power");
				}
				return true;
			});
		}
		if (key == "drinkContainer") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> object_arg) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->drink_container) {
					luaL_error(call_state, "drinkContainer: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				if (source->operations->is_active && !source->operations->is_active()) {
					luaL_error(call_state, "drinkContainer: spell context is inactive");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto object = ResolveSpellObjArgument(object_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source);
				if (!object || *object == 0) {
					luaL_error(call_state, "drinkContainer: invalid object");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->drink_container(*object);
				if (!result) return sol::make_object(call_lua, sol::lua_nil);
				sol::table view = call_lua.create_table();
				view["capacity"] = result->capacity;
				view["amount"] = result->amount;
				view["liquid"] = result->liquid;
				view["isWater"] = result->is_water;
				return sol::make_object(call_lua, view);
			});
		}
		if (key == "fillDrinkContainer") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> object_arg,
					const std::string &liquid, int amount, sol::optional<bool> announce) -> bool {
				if (!source->operations || !source->operations->fill_drink_container) {
					return luaL_error(call_state, "fillDrinkContainer: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto object = ResolveSpellObjArgument(object_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source);
				if (!object || *object == 0
						|| !source->operations->fill_drink_container(*object, liquid, amount, announce.value_or(false))) {
					return luaL_error(call_state, "fillDrinkContainer: invalid arguments");
				}
				return true;
			});
		}
		if (key == "setThirst") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					int value) -> bool {
				if (!source->operations || !source->operations->set_thirst) {
					return luaL_error(call_state, "setThirst: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->set_thirst(*target, value)) {
					return luaL_error(call_state, "setThirst: invalid target or value");
				}
				return true;
			});
		}
		if (key == "enterRoomAllowed") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> actor_arg,
					int room_vnum) -> bool {
				if (!source->operations || !source->operations->enter_room_allowed) {
					return luaL_error(call_state, "enterRoomAllowed: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto actor = ResolveSpellCharArgument(actor_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = actor ? source->operations->enter_room_allowed(*actor, room_vnum) : std::nullopt;
				if (!result) return luaL_error(call_state, "enterRoomAllowed: invalid actor or room");
				return *result;
			});
		}
		if (key == "moveCharacter") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					int room_vnum, sol::optional<bool> dismount) -> bool {
				if (!source->operations || !source->operations->move_character) {
					return luaL_error(call_state, "moveCharacter: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->move_character(*target, room_vnum, dismount.value_or(true)) : std::nullopt;
				if (!result) return luaL_error(call_state, "moveCharacter: invalid target or room");
				return *result;
			});
		}
		if (key == "lookAtRoom") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->look_at_room) {
					return luaL_error(call_state, "lookAtRoom: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->look_at_room(*target)) {
					return luaL_error(call_state, "lookAtRoom: invalid target");
				}
				return true;
			});
		}
		if (key == "runGreetTriggers") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->run_greet_triggers) {
					return luaL_error(call_state, "runGreetTriggers: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->run_greet_triggers(*target)) {
					return luaL_error(call_state, "runGreetTriggers: invalid target");
				}
				return true;
			});
		}
		if (key == "randomZoneRoom") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					int room_vnum) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->random_zone_room) {
					luaL_error(call_state, "randomZoneRoom: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->random_zone_room(*target, room_vnum) : std::nullopt;
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			});
		}
		if (key == "closeRentRoom") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, int room_vnum) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->close_rent_room) {
					luaL_error(call_state, "closeRentRoom: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->close_rent_room(room_vnum);
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			});
		}
		if (key == "recallLoadRoom") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->recall_load_room) {
					luaL_error(call_state, "recallLoadRoom: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->recall_load_room(*target) : std::nullopt;
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			});
		}
		if (key == "relocateTargetRoom") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->relocate_target_room) {
					luaL_error(call_state, "relocateTargetRoom: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->relocate_target_room(*target) : std::nullopt;
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			});
		}
		if (key == "sameGroup") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object first_arg,
					sol::object second_arg) -> bool {
				if (!source->operations || !source->operations->same_group) {
					return luaL_error(call_state, "sameGroup: API is unavailable");
				}
				const auto first = ResolveSpellCharArgument(first_arg, *source, 0);
				const auto second = ResolveSpellCharArgument(second_arg, *source, 0);
				const auto result = (first && second)
						? source->operations->same_group(*first, *second) : std::nullopt;
				if (!result) return luaL_error(call_state, "sameGroup: invalid characters");
				return *result;
			});
		}
		if (key == "recallEnemyAgroAllowed") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->recall_enemy_agro_allowed) {
					return luaL_error(call_state, "recallEnemyAgroAllowed: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target
						? source->operations->recall_enemy_agro_allowed(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "recallEnemyAgroAllowed: invalid target");
				return *result;
			});
		}
		if (key == "setBattleLag") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					int pulses) -> bool {
				if (!source->operations || !source->operations->set_battle_lag) {
					return luaL_error(call_state, "setBattleLag: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->set_battle_lag(*target, pulses)) {
					return luaL_error(call_state, "setBattleLag: invalid target");
				}
				return true;
			});
		}
		if (key == "isAutonomousNpc") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->is_autonomous_npc) {
					return luaL_error(call_state, "isAutonomousNpc: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = target ? source->operations->is_autonomous_npc(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "isAutonomousNpc: invalid target");
				return *result;
			});
		}
		if (key == "isAtLeastImmortalLevel") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->is_at_least_immortal_level) {
					return luaL_error(call_state, "isAtLeastImmortalLevel: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->is_at_least_immortal_level(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "isAtLeastImmortalLevel: invalid target");
				return *result;
			});
		}
		if (key == "floorScaled") {
			// Spell formulas use float intermediates; rounding a double instead can lose
			// a skill point or change the result of a summon roll at an integer boundary.
			return BindSpellMethod(lua, [](sol::object, float base, float coefficient,
					float stat, sol::optional<float> bonus) {
				return std::floor(base + coefficient * stat + bonus.value_or(0.0f));
			});
		}
		if (key == "roll") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, int from, int to) -> int {
				if (!source->operations || !source->operations->roll) {
					return luaL_error(call_state, "roll: API is unavailable");
				}
				return source->operations->roll(from, to);
			});
		}
		if (key == "currentMonth") {
			return BindSpellMethod(lua, [source](sol::this_state call_state, sol::object) -> int {
				if (!source->operations || !source->operations->current_month) {
					return luaL_error(call_state, "currentMonth: API is unavailable");
				}
				return source->operations->current_month();
			});
		}
		if (key == "currentTemperature") {
			return BindSpellMethod(lua, [source](sol::this_state call_state, sol::object) -> int {
				if (!source->operations || !source->operations->current_temperature) {
					return luaL_error(call_state, "currentTemperature: API is unavailable");
				}
				return source->operations->current_temperature();
			});
		}
		if (key == "resolveSkyArgument") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, const std::string &argument) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->resolve_sky_argument) {
					luaL_error(call_state, "resolveSkyArgument: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->resolve_sky_argument(argument);
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			});
		}
		if (key == "rollPrecipitation") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, const std::string &flag_name, int chance1,
					int chance2, int chance3) -> int {
				if (!source->operations || !source->operations->roll_precipitation) {
					return luaL_error(call_state, "rollPrecipitation: API is unavailable");
				}
				return source->operations->roll_precipitation(flag_name, chance1, chance2, chance3);
			});
		}
		if (key == "applyZoneWeather") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, int sky_type, int weather_type, int duration,
					sol::optional<std::string> message) -> bool {
				if (!source->operations || !source->operations->apply_zone_weather) {
					return luaL_error(call_state, "applyZoneWeather: API is unavailable");
				}
				if (!source->operations->apply_zone_weather(
						sky_type, weather_type, duration, message.value_or(std::string()))) {
					return luaL_error(call_state, "applyZoneWeather: inactive spell context");
				}
				return true;
			});
		}
		if (key == "castSelfSpell") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, const std::string &spell_name, int level) -> bool {
				if (!source->operations || !source->operations->cast_self_spell) {
					return luaL_error(call_state, "castSelfSpell: API is unavailable");
				}
				const auto result = source->operations->cast_self_spell(spell_name, level);
				if (!result) {
					return luaL_error(call_state, "castSelfSpell: unknown spell name or inactive spell context");
				}
				return *result;
			});
		}
		if (key == "castAreaInRoom") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, const std::string &spell_name, int level) -> bool {
				if (!source->operations || !source->operations->cast_area_in_room) {
					return luaL_error(call_state, "castAreaInRoom: API is unavailable");
				}
				const auto result = source->operations->cast_area_in_room(spell_name, level);
				if (!result) {
					return luaL_error(call_state, "castAreaInRoom: unknown spell name or inactive spell context");
				}
				return *result;
			});
		}
		if (key == "sendRoomAffectMessage") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, const std::string &spell_name,
					const std::string &message_key) -> bool {
				if (!source->operations || !source->operations->send_room_affect_message) {
					return luaL_error(call_state, "sendRoomAffectMessage: API is unavailable");
				}
				const auto result = source->operations->send_room_affect_message(spell_name, message_key);
				if (!result) {
					return luaL_error(call_state, "sendRoomAffectMessage: invalid spell name or message key");
				}
				return *result;
			});
		}
		if (key == "setSky") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, int value) -> bool {
				if (!source->operations || !source->operations->set_sky) {
					return luaL_error(call_state, "setSky: API is unavailable");
				}
				return source->operations->set_sky(value);
			});
		}
		if (key == "isSummonable") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->is_summonable) {
					return luaL_error(call_state, "isSummonable: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->is_summonable(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "isSummonable: invalid target");
				return *result;
			});
		}
		if (key == "isGodscursed") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->is_godscursed) {
					return luaL_error(call_state, "isGodscursed: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->is_godscursed(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "isGodscursed: invalid target");
				return *result;
			});
		}
		if (key == "isCharmice") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->is_charmice) {
					return luaL_error(call_state, "isCharmice: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = target ? source->operations->is_charmice(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "isCharmice: invalid target");
				return *result;
			});
		}
		if (key == "remort") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> int {
				if (!source->operations || !source->operations->remort) {
					return luaL_error(call_state, "remort: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = target ? source->operations->remort(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "remort: invalid target");
				return *result;
			});
		}
		if (key == "portalTargetRoom") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->portal_target_room) {
					luaL_error(call_state, "portalTargetRoom: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->portal_target_room(*target) : std::nullopt;
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			});
		}
		if (key == "pkActionTypeSummon") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> std::string {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->pk_action_type_summon) {
					luaL_error(call_state, "pkActionTypeSummon: API is unavailable");
					return "none";
				}
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->pk_action_type_summon(*target) : std::nullopt;
				if (!result) {
					luaL_error(call_state, "pkActionTypeSummon: invalid target");
					return "none";
				}
				return *result;
			});
		}
		if (key == "incrementPkRevenge") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->increment_pk_revenge) {
					return luaL_error(call_state, "incrementPkRevenge: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->increment_pk_revenge(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "incrementPkRevenge: invalid target");
				return *result;
			});
		}
		if (key == "isArenaMasterHere") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> actor_arg) -> bool {
				if (!source->operations || !source->operations->is_arena_master_here) {
					return luaL_error(call_state, "isArenaMasterHere: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto actor = ResolveSpellCharArgument(actor_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = actor ? source->operations->is_arena_master_here(*actor) : std::nullopt;
				if (!result) return luaL_error(call_state, "isArenaMasterHere: invalid actor");
				return *result;
			});
		}
		if (key == "openPortal") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object target_arg,
					sol::optional<bool> pk_portal) -> bool {
				if (!source->operations || !source->operations->open_portal) {
					return luaL_error(call_state, "openPortal: API is unavailable");
				}
				const auto target = ResolveSpellCharArgument(target_arg, *source, source->cvict_uid);
				const auto result = target
						? source->operations->open_portal(*target, pk_portal.value_or(false)) : std::nullopt;
				if (!result) return luaL_error(call_state, "openPortal: invalid target");
				return *result;
			});
		}
		if (key == "sendRawText") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, const std::string &text,
					sol::optional<sol::object> recipient_arg) -> bool {
				if (!source->operations || !source->operations->send_raw_text) {
					return luaL_error(call_state, "sendRawText: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto recipient = ResolveSpellCharArgument(recipient_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				if (!recipient || !source->operations->send_raw_text(text, *recipient)) {
					return luaL_error(call_state, "sendRawText: invalid recipient or empty text");
				}
				return true;
			});
		}
		if (key == "hasDescriptor") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->has_descriptor) {
					return luaL_error(call_state, "hasDescriptor: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->has_descriptor(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "hasDescriptor: invalid target");
				return *result;
			});
		}
		if (key == "masterUid") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->master_uid) {
					luaL_error(call_state, "masterUid: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->master_uid(*target) : std::nullopt;
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			});
		}
		if (key == "isNoRentable") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->is_no_rentable) {
					return luaL_error(call_state, "isNoRentable: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->is_no_rentable(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "isNoRentable: invalid target");
				return *result;
			});
		}
		if (key == "hasEnemy") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->has_enemy) {
					return luaL_error(call_state, "hasEnemy: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->has_enemy(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "hasEnemy: invalid target");
				return *result;
			});
		}
		if (key == "getWait") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> int {
				if (!source->operations || !source->operations->get_wait) {
					return luaL_error(call_state, "getWait: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->get_wait(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "getWait: invalid target");
				return *result;
			});
		}
		if (key == "summonRoomsCheck") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> caster_arg,
					sol::optional<sol::object> target_arg) -> std::string {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->summon_rooms_check) {
					luaL_error(call_state, "summonRoomsCheck: API is unavailable");
					return "blocked";
				}
				const auto caster = ResolveSpellCharArgument(caster_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = (caster && target)
						? source->operations->summon_rooms_check(*caster, *target) : std::nullopt;
				if (!result) {
					luaL_error(call_state, "summonRoomsCheck: invalid caster or target");
					return "blocked";
				}
				return *result;
			});
		}
		if (key == "prepareSummonArrival") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->prepare_summon_arrival) {
					return luaL_error(call_state, "prepareSummonArrival: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->prepare_summon_arrival(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "prepareSummonArrival: invalid target");
				return *result;
			});
		}
		if (key == "finishSummonArrival") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object target_arg, int old_room_vnum) -> bool {
				if (!source->operations || !source->operations->finish_summon_arrival) {
					return luaL_error(call_state, "finishSummonArrival: API is unavailable");
				}
				const auto target = ResolveSpellCharArgument(target_arg, *source, source->cvict_uid);
				const auto result = target
						? source->operations->finish_summon_arrival(*target, old_room_vnum) : std::nullopt;
				if (!result) return luaL_error(call_state, "finishSummonArrival: invalid target");
				return *result;
			});
		}
		if (key == "hasValidRoom") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->has_valid_room) {
					return luaL_error(call_state, "hasValidRoom: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->has_valid_room(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "hasValidRoom: invalid target");
				return *result;
			});
		}
		if (key == "locateObjectCandidates") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, const std::string &name, int chance, int budget) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->locate_object_candidates) {
					luaL_error(call_state, "locateObjectCandidates: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->locate_object_candidates(name, chance, budget);
				if (!result) {
					luaL_error(call_state, "locateObjectCandidates: inactive spell context");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				sol::table array = call_lua.create_table();
				int index = 1;
				for (const auto &candidate : result->candidates) {
					sol::table entry = call_lua.create_table();
					entry["message"] = candidate.message;
					entry["isCorpse"] = candidate.is_corpse;
					entry["bloody"] = candidate.bloody;
					array[index++] = entry;
				}
				sol::table out = call_lua.create_table();
				out["candidates"] = array;
				out["matched"] = result->matched;
				out["remainingBudget"] = result->remaining_budget;
				return sol::make_object(call_lua, out);
			});
		}
		if (key == "locateClanChest") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, const std::string &name, int chance, int budget) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->locate_clan_chest_candidates) {
					luaL_error(call_state, "locateClanChest: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->locate_clan_chest_candidates(name, chance, budget);
				if (!result) {
					luaL_error(call_state, "locateClanChest: inactive spell context");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				sol::table array = call_lua.create_table();
				int index = 1;
				for (const auto &message : result->candidates) {
					array[index++] = message;
				}
				sol::table out = call_lua.create_table();
				out["candidates"] = array;
				out["remainingBudget"] = result->remaining_budget;
				return sol::make_object(call_lua, out);
			});
		}
		if (key == "isCorpse") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object object_arg) -> bool {
				if (!source->operations || !source->operations->is_corpse) {
					return luaL_error(call_state, "isCorpse: API is unavailable");
				}
				const auto object = ResolveSpellObjArgument(object_arg, *source);
				const auto result = (object && *object != 0) ? source->operations->is_corpse(*object) : std::nullopt;
				if (!result) return luaL_error(call_state, "isCorpse: invalid object");
				return *result;
			});
		}
		if (key == "corpseMobVnum") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object object_arg) -> int {
				if (!source->operations || !source->operations->corpse_mob_vnum) {
					return luaL_error(call_state, "corpseMobVnum: API is unavailable");
				}
				const auto object = ResolveSpellObjArgument(object_arg, *source);
				const auto result = (object && *object != 0)
						? source->operations->corpse_mob_vnum(*object) : std::nullopt;
				if (!result) return luaL_error(call_state, "corpseMobVnum: invalid object");
				return *result;
			});
		}
		if (key == "mobPrototypeStats") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, int vnum) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->mob_prototype_stats) {
					luaL_error(call_state, "mobPrototypeStats: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->mob_prototype_stats(vnum);
				if (!result) return sol::make_object(call_lua, sol::lua_nil);
				sol::table stats = call_lua.create_table();
				stats["level"] = result->level;
				stats["con"] = result->con;
				return sol::make_object(call_lua, stats);
			});
		}
		if (key == "castSuccess") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> int {
				if (!source->operations || !source->operations->cast_success) {
					return luaL_error(call_state, "castSuccess: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = target ? source->operations->cast_success(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "castSuccess: invalid target");
				return *result;
			});
		}
		if (key == "hasFeat") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object target_arg,
					const std::string &feat_name) -> bool {
				if (!source->operations || !source->operations->has_feat) {
					return luaL_error(call_state, "hasFeat: API is unavailable");
				}
				// Read-only: resolves any live uid, not just caster/cvict.
				const auto target = ResolveAnyCharArgument(target_arg, *source, source->caster_uid);
				const auto result = target ? source->operations->has_feat(*target, feat_name) : std::nullopt;
				if (!result) return luaL_error(call_state, "hasFeat: invalid target");
				return *result;
			});
		}
		if (key == "pickUndeadTier") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, int level) -> int {
				if (!source->operations || !source->operations->pick_undead_tier) {
					return luaL_error(call_state, "pickUndeadTier: API is unavailable");
				}
				const auto result = source->operations->pick_undead_tier(level);
				if (!result) return luaL_error(call_state, "inactive spell context");
				return *result;
			});
		}
		if (key == "fitUndeadTier") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, int desired) -> int {
				if (!source->operations || !source->operations->fit_undead_tier) {
					return luaL_error(call_state, "fitUndeadTier: API is unavailable");
				}
				const auto result = source->operations->fit_undead_tier(desired);
				if (!result) return luaL_error(call_state, "inactive spell context");
				return *result;
			});
		}
		if (key == "setupUndeadStats") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->setup_undead_stats) {
					return luaL_error(call_state, "setupUndeadStats: API is unavailable");
				}
				if (!source->operations->setup_undead_stats(handle)) return luaL_error(call_state, "setupUndeadStats: invalid mob");
				return true;
			});
		}
		if (key == "applyUndeadGrants") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle, int duration) -> bool {
				if (!source->operations || !source->operations->apply_undead_grants) {
					return luaL_error(call_state, "applyUndeadGrants: API is unavailable");
				}
				if (!source->operations->apply_undead_grants(handle, duration)) return luaL_error(call_state, "applyUndeadGrants: invalid mob");
				return true;
			});
		}
		if (key == "createNecroMob") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, int vnum) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->create_necro_mob) {
					luaL_error(call_state, "createNecroMob: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->create_necro_mob(vnum);
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			});
		}
		if (key == "extractCorpseObject") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object object_arg) -> bool {
				if (!source->operations || !source->operations->extract_corpse_object) {
					return luaL_error(call_state, "extractCorpseObject: API is unavailable");
				}
				const auto object = ResolveSpellObjArgument(object_arg, *source);
				if (!object || *object == 0 || !source->operations->extract_corpse_object(*object)) {
					return luaL_error(call_state, "extractCorpseObject: invalid object");
				}
				return true;
			});
		}
		if (key == "renameAsUndead") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->rename_as_undead
						|| !source->operations->rename_as_undead(handle)) {
					return luaL_error(call_state, "renameAsUndead: invalid handle or unavailable API");
				}
				return true;
			});
		}
		if (key == "checkSummonProtection") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->check_summon_protection) {
					return luaL_error(call_state, "checkSummonProtection: API is unavailable");
				}
				const auto result = source->operations->check_summon_protection(handle);
				if (!result) return luaL_error(call_state, "checkSummonProtection: invalid handle");
				return *result;
			});
		}
		if (key == "charmPointBudget") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> caster_arg) -> int {
				if (!source->operations || !source->operations->charm_point_budget) {
					luaL_error(call_state, "charmPointBudget: API is unavailable");
					return 0;
				}
				sol::state_view call_lua(call_state);
				const auto caster = ResolveSpellCharArgument(caster_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = caster ? source->operations->charm_point_budget(*caster) : std::nullopt;
				if (!result) {
					luaL_error(call_state, "charmPointBudget: invalid caster");
					return 0;
				}
				return *result;
			});
		}
		if (key == "reformedCharmiceHp") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> int {
				if (!source->operations || !source->operations->reformed_charmice_hp) {
					luaL_error(call_state, "reformedCharmiceHp: API is unavailable");
					return 0;
				}
				const auto result = source->operations->reformed_charmice_hp(handle);
				if (!result) {
					luaL_error(call_state, "reformedCharmiceHp: invalid handle");
					return 0;
				}
				return *result;
			});
		}
		if (key == "sendToTesters") {
			return BindSpellMethod(lua, [source](
					sol::this_state state, sol::object, const std::string &text) -> bool {
				if (!source->operations || !source->operations->send_to_testers || !source->operations->send_to_testers(text)) {
					return luaL_error(state, "sendToTesters: inactive spell context");
				}
				return true;
			});
		}
		if (key == "sendRoomText") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object actor_arg,
					const std::string &text, sol::optional<bool> awake_only) -> bool {
				if (!source->operations || !source->operations->send_room_text) {
					return luaL_error(call_state, "sendRoomText: API is unavailable");
				}
				const auto actor = ResolveSpellCharArgument(actor_arg, *source, source->caster_uid);
				if (!actor || !source->operations->send_room_text(*actor, text, awake_only.value_or(false))) {
					return luaL_error(call_state, "sendRoomText: invalid actor");
				}
				return true;
			});
		}
		if (key == "checkCharmiceLimit") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->check_charmice_limit) {
					return luaL_error(call_state, "checkCharmiceLimit: API is unavailable");
				}
				const auto result = source->operations->check_charmice_limit(handle);
				if (!result) return luaL_error(call_state, "checkCharmiceLimit: invalid handle");
				return *result;
			});
		}
		if (key == "abortNecroMob") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					sol::object object_arg) -> bool {
				if (!source->operations || !source->operations->abort_necro_mob) {
					return luaL_error(call_state, "abortNecroMob: API is unavailable");
				}
				const auto object = ResolveSpellObjArgument(object_arg, *source);
				if (!object || *object == 0 || !source->operations->abort_necro_mob(handle, *object)) {
					return luaL_error(call_state, "abortNecroMob: invalid handle or object");
				}
				return true;
			});
		}
		if (key == "finalizeSummonedMob") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> int {
				if (!source->operations || !source->operations->finalize_necro_mob) {
					return luaL_error(call_state, "finalizeSummonedMob: API is unavailable");
				}
				const auto result = source->operations->finalize_necro_mob(handle);
				if (!result) return luaL_error(call_state, "finalizeSummonedMob: invalid handle");
				return *result;
			});
		}
		if (key == "finishNecroMob") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					sol::object object_arg) -> bool {
				if (!source->operations || !source->operations->finish_necro_mob) {
					return luaL_error(call_state, "finishNecroMob: API is unavailable");
				}
				const auto object = ResolveSpellObjArgument(object_arg, *source);
				if (!object || *object == 0 || !source->operations->finish_necro_mob(handle, *object)) {
					return luaL_error(call_state, "finishNecroMob: invalid handle or object");
				}
				return true;
			});
		}
		if (key == "effectiveInt" || key == "effectiveCha") {
			const bool is_cha = key == "effectiveCha";
			return BindSpellMethod(lua, [source, is_cha](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> double {
				if (!source->operations || !(is_cha ? source->operations->effective_cha : source->operations->effective_int)) {
					return luaL_error(call_state, "effectiveInt/effectiveCha: API is unavailable");
				}
				const auto &op = is_cha ? source->operations->effective_cha : source->operations->effective_int;
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = target ? op(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "effectiveInt/effectiveCha: invalid target");
				return *result;
			});
		}
		if (key == "effectiveWis") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> double {
				if (!source->operations || !source->operations->effective_wis) {
					return luaL_error(call_state, "effectiveWis: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = target ? source->operations->effective_wis(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "effectiveWis: invalid target");
				return *result;
			});
		}
		if (key == "realInt" || key == "realCha") {
			const bool is_cha = key == "realCha";
			return BindSpellMethod(lua, [source, is_cha](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> int {
				if (!source->operations || !(is_cha ? source->operations->real_cha : source->operations->real_int)) {
					return luaL_error(call_state, "realInt/realCha: API is unavailable");
				}
				const auto &op = is_cha ? source->operations->real_cha : source->operations->real_int;
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = target ? op(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "realInt/realCha: invalid target");
				return *result;
			});
		}
		if (key == "isFemale") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->is_female) {
					return luaL_error(call_state, "isFemale: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = target ? source->operations->is_female(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "isFemale: invalid target");
				return *result;
			});
		}
		if (key == "hasMobFlag" || key == "unsetMobFlag") {
			const bool is_unset = key == "unsetMobFlag";
			return BindSpellMethod(lua, [source, is_unset](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					const std::string &flag_name) -> bool {
				sol::state_view call_lua(call_state);
				// hasMobFlag is read-only so it resolves any live uid; unsetMobFlag mutates, so it
				// keeps the narrower caster/cvict-only resolver.
				const auto target = is_unset
						? ResolveSpellCharArgument(target_arg.value_or(sol::make_object(call_lua, sol::lua_nil)),
								*source, source->cvict_uid)
						: ResolveAnyCharArgument(target_arg.value_or(sol::make_object(call_lua, sol::lua_nil)),
								*source, source->cvict_uid);
				if (is_unset) {
					if (!source->operations || !source->operations->unset_mob_flag
							|| !target || !source->operations->unset_mob_flag(*target, flag_name)) {
						return luaL_error(call_state, "unsetMobFlag: invalid target or flag name");
					}
					return true;
				}
				if (!source->operations || !source->operations->has_mob_flag) {
					return luaL_error(call_state, "hasMobFlag: API is unavailable");
				}
				const auto result = target ? source->operations->has_mob_flag(*target, flag_name) : std::nullopt;
				if (!result) return luaL_error(call_state, "hasMobFlag: invalid target or flag name");
				return *result;
			});
		}
		if (key == "npcRace") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object target_arg) -> std::string {
				if (!source->operations || !source->operations->npc_race_name) {
					luaL_error(call_state, "npcRace: API is unavailable");
					return std::string();
				}
				const auto target = ResolveAnyCharArgument(target_arg, *source, source->cvict_uid);
				const auto result = target ? source->operations->npc_race_name(*target) : std::nullopt;
				if (!result) {
					luaL_error(call_state, "npcRace: invalid target");
					return std::string();
				}
				return *result;
			});
		}
		if (key == "isHorse") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->is_horse) {
					return luaL_error(call_state, "isHorse: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->is_horse(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "isHorse: invalid target");
				return *result;
			});
		}
		if (key == "circleFollow") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object victim_arg,
					sol::object leader_arg) -> bool {
				if (!source->operations || !source->operations->circle_follow) {
					return luaL_error(call_state, "circleFollow: API is unavailable");
				}
				const auto victim = ResolveSpellCharArgument(victim_arg, *source, source->cvict_uid);
				const auto leader = ResolveSpellCharArgument(leader_arg, *source, source->caster_uid);
				const auto result = (victim && leader)
						? source->operations->circle_follow(*victim, *leader) : std::nullopt;
				if (!result) return luaL_error(call_state, "circleFollow: invalid victim or leader");
				return *result;
			});
		}
		if (key == "charmiceLimitOk") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->charmice_limit_ok) {
					return luaL_error(call_state, "charmiceLimitOk: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target
						? source->operations->charmice_limit_ok(source->caster_uid, *target) : std::nullopt;
				if (!result) return luaL_error(call_state, "charmiceLimitOk: invalid target");
				return *result;
			});
		}
		if (key == "stopFollowersWithFlag") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> caster_arg,
					const std::string &flag_name, sol::optional<std::string> mode_name) -> bool {
				if (!source->operations || !source->operations->stop_followers_with_flag) {
					return luaL_error(call_state, "stopFollowersWithFlag: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto caster = ResolveSpellCharArgument(caster_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				if (!caster || !source->operations->stop_followers_with_flag(
						*caster, flag_name, mode_name.value_or(std::string("none")))) {
					return luaL_error(call_state, "stopFollowersWithFlag: invalid caster, flag, or mode name");
				}
				return true;
			});
		}
		if (key == "calcDuration") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					int base) -> double {
				if (!source->operations || !source->operations->calc_duration) {
					return luaL_error(call_state, "calcDuration: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->calc_duration(*target, base) : std::nullopt;
				if (!result) return luaL_error(call_state, "calcDuration: invalid target");
				return *result;
			});
		}
		if (key == "extractCorpsesInRoom") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> actor_arg) -> bool {
				if (!source->operations || !source->operations->extract_corpses_in_room) {
					return luaL_error(call_state, "extractCorpsesInRoom: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto actor = ResolveSpellCharArgument(actor_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				if (!actor || !source->operations->extract_corpses_in_room(*actor)) {
					return luaL_error(call_state, "extractCorpsesInRoom: invalid actor");
				}
				return true;
			});
		}
		if (key == "releasePreviousMaster") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->release_previous_master) {
					return luaL_error(call_state, "releasePreviousMaster: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->release_previous_master(*target) : std::nullopt;
				if (!result) return luaL_error(call_state, "releasePreviousMaster: invalid target");
				return *result;
			});
		}
		if (key == "rememberCasterIfVisible") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::object target_arg,
					sol::optional<sol::object> caster_arg) -> bool {
				if (!source->operations || !source->operations->remember_caster_if_visible) {
					return luaL_error(call_state, "rememberCasterIfVisible: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg, *source, source->cvict_uid);
				const auto caster = ResolveSpellCharArgument(caster_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				if (!target || !caster || !source->operations->remember_caster_if_visible(*target, *caster)) {
					return luaL_error(call_state, "rememberCasterIfVisible: invalid target or caster");
				}
				return true;
			});
		}
		if (key == "removeCharmBond") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->remove_charm_bond) {
					return luaL_error(call_state, "removeCharmBond: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->remove_charm_bond(*target)) {
					return luaL_error(call_state, "removeCharmBond: invalid target");
				}
				return true;
			});
		}
		if (key == "clearSummonHelpers") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->clear_summon_helpers) {
					return luaL_error(call_state, "clearSummonHelpers: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->clear_summon_helpers(*target)) {
					return luaL_error(call_state, "clearSummonHelpers: invalid target");
				}
				return true;
			});
		}
		if (key == "markAsCompanion") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->mark_as_companion) {
					return luaL_error(call_state, "markAsCompanion: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->mark_as_companion(*target)) {
					return luaL_error(call_state, "markAsCompanion: invalid target");
				}
				return true;
			});
		}
		if (key == "setupCharmeeEquipment") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->setup_charmee_equipment) {
					return luaL_error(call_state, "setupCharmeeEquipment: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->setup_charmee_equipment(*target)) {
					return luaL_error(call_state, "setupCharmeeEquipment: invalid target");
				}
				return true;
			});
		}
		if (key == "recordCharmeeAndSave") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> caster_arg,
					sol::optional<sol::object> target_arg) -> bool {
				if (!source->operations || !source->operations->record_charmee_and_save) {
					return luaL_error(call_state, "recordCharmeeAndSave: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto caster = ResolveSpellCharArgument(caster_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!caster || !target || !source->operations->record_charmee_and_save(*caster, *target)) {
					return luaL_error(call_state, "recordCharmeeAndSave: invalid caster or target");
				}
				return true;
			});
		}
		if (key == "addCharmedAffect") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					int duration) -> bool {
				if (!source->operations || !source->operations->add_charmed_affect) {
					return luaL_error(call_state, "addCharmedAffect: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!target || !source->operations->add_charmed_affect(*target, duration)) {
					return luaL_error(call_state, "addCharmedAffect: invalid target");
				}
				return true;
			});
		}
		if (key == "addFollower") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> leader_arg,
					sol::optional<sol::object> follower_arg) -> bool {
				if (!source->operations || !source->operations->add_follower) {
					return luaL_error(call_state, "addFollower: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto leader = ResolveSpellCharArgument(leader_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto follower = ResolveSpellCharArgument(follower_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				if (!leader || !follower || !source->operations->add_follower(*leader, *follower)) {
					return luaL_error(call_state, "addFollower: invalid leader or follower");
				}
				return true;
			});
		}
		if (key == "applyAnimalMasterIfEligible") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> caster_arg,
					sol::optional<sol::object> target_arg, int duration) -> sol::table {
				sol::state_view call_lua(call_state);
				sol::table view = call_lua.create_table();
				if (!source->operations || !source->operations->apply_animal_master_if_eligible) {
					luaL_error(call_state, "applyAnimalMasterIfEligible: API is unavailable");
					return view;
				}
				const auto caster = ResolveSpellCharArgument(caster_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = (caster && target)
						? source->operations->apply_animal_master_if_eligible(*caster, *target, duration)
						: std::nullopt;
				if (!result) {
					luaL_error(call_state, "applyAnimalMasterIfEligible: invalid caster or target");
					return view;
				}
				view["applied"] = result->applied;
				view["skillName"] = result->skill_name;
				view["percent"] = result->percent;
				return view;
			});
		}
		if (key == "refreshCharmiceStuff") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					sol::optional<std::string> skill_name, sol::optional<int> percent) -> bool {
				if (!source->operations || !source->operations->refresh_charmice_stuff) {
					return luaL_error(call_state, "refreshCharmiceStuff: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->refresh_charmice_stuff(
						*target, skill_name.value_or(std::string("kUndefined")), percent.value_or(0)) : std::nullopt;
				if (!result) {
					return luaL_error(call_state, "refreshCharmiceStuff: invalid target, skill name, or percent");
				}
				return *result;
			});
		}
		if (key == "roomCharacters") {
			return BindSpellMethod(lua, [&lua, source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> actor_arg) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->room_character_uids) {
					luaL_error(call_state, "roomCharacters: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto actor = ResolveSpellCharArgument(actor_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto result = actor ? source->operations->room_character_uids(*actor) : std::nullopt;
				if (!result) {
					luaL_error(call_state, "roomCharacters: invalid actor");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				sol::table array = call_lua.create_table();
				int index = 1;
				for (const auto uid : *result) {
					array[index++] = BuildSpellCharView(lua, uid);
				}
				return sol::make_object(call_lua, array);
			});
		}
		if (key == "runHolystrikeHit") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> caster_arg,
					sol::object target_arg) -> bool {
				if (!source->operations || !source->operations->run_holystrike_hit) {
					return luaL_error(call_state, "runHolystrikeHit: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto caster = ResolveSpellCharArgument(caster_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				const auto target = ResolveAnyCharArgument(target_arg, *source, 0);
				if (!caster || !target || !source->operations->run_holystrike_hit(*caster, *target)) {
					return luaL_error(call_state, "runHolystrikeHit: invalid caster or target");
				}
				return true;
			});
		}
		if (key == "createSummonedMob") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, int vnum) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->create_summoned_mob) {
					luaL_error(call_state, "createSummonedMob: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->create_summoned_mob(vnum);
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			});
		}
		if (key == "clearMinionTalents") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->clear_minion_talents
						|| !source->operations->clear_minion_talents(handle)) {
					return luaL_error(call_state, "clearMinionTalents: invalid handle or unavailable API");
				}
				return true;
			});
		}
		if (key == "zeroSummonedMobResources") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->zero_summoned_mob_resources
						|| !source->operations->zero_summoned_mob_resources(handle)) {
					return luaL_error(call_state, "zeroSummonedMobResources: invalid handle or unavailable API");
				}
				return true;
			});
		}
		if (key == "setMobStat") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					const std::string &name, double value) -> bool {
				if (!source->operations || !source->operations->set_mob_stat) {
					return luaL_error(call_state, "setMobStat: API is unavailable");
				}
				if (!std::isfinite(value)) {
					return luaL_error(call_state, "setMobStat: value for '%s' is not finite", name.c_str());
				}
				const auto result = source->operations->set_mob_stat(handle, name, value);
				if (!result) {
					return luaL_error(call_state,
							"setMobStat: invalid handle, unknown stat '%s', or value out of range", name.c_str());
				}
				return *result;
			});
		}
		if (key == "getMobStat") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					const std::string &name) -> double {
				if (!source->operations || !source->operations->get_mob_stat) {
					luaL_error(call_state, "getMobStat: API is unavailable");
					return 0.0;
				}
				const auto result = source->operations->get_mob_stat(handle, name);
				if (!result) {
					luaL_error(call_state, "getMobStat: invalid handle or unknown stat '%s'", name.c_str());
					return 0.0;
				}
				return *result;
			});
		}
		if (key == "addMobAffect") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					const std::string &affect_name, int duration, bool charm_bonded) -> bool {
				if (!source->operations || !source->operations->add_mob_affect) {
					return luaL_error(call_state, "addMobAffect: API is unavailable");
				}
				const auto result = source->operations->add_mob_affect(handle, affect_name, duration, charm_bonded);
				if (!result) {
					return luaL_error(call_state, "addMobAffect: invalid handle or unknown affect '%s'",
							affect_name.c_str());
				}
				return *result;
			});
		}
		if (key == "setMobFlag") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					const std::string &flag_name) -> bool {
				if (!source->operations || !source->operations->set_mob_flag) {
					return luaL_error(call_state, "setMobFlag: API is unavailable");
				}
				const auto result = source->operations->set_mob_flag(handle, flag_name);
				if (!result) {
					return luaL_error(call_state, "setMobFlag: invalid handle or unknown flag '%s'",
							flag_name.c_str());
				}
				return *result;
			});
		}
		if (key == "setMobSkill") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					const std::string &skill_name, int value) -> bool {
				if (!source->operations || !source->operations->set_mob_skill) {
					return luaL_error(call_state, "setMobSkill: API is unavailable");
				}
				const auto result = source->operations->set_mob_skill(handle, skill_name, value);
				if (!result) {
					return luaL_error(call_state, "setMobSkill: invalid handle or unknown skill '%s'",
							skill_name.c_str());
				}
				return *result;
			});
		}
		if (key == "setMobSpellMemory") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					const std::string &spell_name, int value) -> bool {
				if (!source->operations || !source->operations->set_mob_spell_memory) {
					return luaL_error(call_state, "setMobSpellMemory: API is unavailable");
				}
				const auto result = source->operations->set_mob_spell_memory(handle, spell_name, value);
				if (!result) {
					return luaL_error(call_state, "setMobSpellMemory: invalid handle or unknown spell '%s'",
							spell_name.c_str());
				}
				return *result;
			});
		}
		if (key == "setMobHaveSpell") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->set_mob_have_spell
						|| !source->operations->set_mob_have_spell(handle)) {
					return luaL_error(call_state, "setMobHaveSpell: invalid handle or unavailable API");
				}
				return true;
			});
		}
		if (key == "syncAwakePreference") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->sync_awake_preference
						|| !source->operations->sync_awake_preference(handle)) {
					return luaL_error(call_state, "syncAwakePreference: invalid handle or unavailable API");
				}
				return true;
			});
		}
		if (key == "setMobDamageDice") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					int num_dice, int size_dice, int extra_attacks) -> bool {
				if (!source->operations || !source->operations->set_mob_damage_dice
						|| !source->operations->set_mob_damage_dice(handle, num_dice, size_dice, extra_attacks)) {
					return luaL_error(call_state, "setMobDamageDice: invalid handle or unavailable API");
				}
				return true;
			});
		}
		if (key == "setMobStandingPosition") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->set_mob_standing_position
						|| !source->operations->set_mob_standing_position(handle)) {
					return luaL_error(call_state, "setMobStandingPosition: invalid handle or unavailable API");
				}
				return true;
			});
		}
		if (key == "setMobIdentity") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					const sol::table &identity) -> bool {
				if (!source->operations || !source->operations->set_mob_identity
						|| !source->operations->set_mob_identity(handle, ParseMobIdentity(identity))) {
					return luaL_error(call_state, "setMobIdentity: invalid handle or incomplete identity table");
				}
				return true;
			});
		}
		if (key == "setMobProtecting") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					sol::optional<sol::object> caster_arg) -> bool {
				if (!source->operations || !source->operations->set_mob_protecting) {
					return luaL_error(call_state, "setMobProtecting: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto caster = ResolveSpellCharArgument(caster_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				if (!caster || !source->operations->set_mob_protecting(handle, *caster)) {
					return luaL_error(call_state, "setMobProtecting: invalid handle or caster");
				}
				return true;
			});
		}
		if (key == "placeSummonedMob") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					sol::optional<sol::object> caster_arg, sol::optional<bool> follow) -> bool {
				if (!source->operations || !source->operations->place_summoned_mob) {
					return luaL_error(call_state, "placeSummonedMob: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto caster = ResolveSpellCharArgument(caster_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->caster_uid);
				if (!caster || !source->operations->place_summoned_mob(handle, *caster, follow.value_or(true))) {
					return luaL_error(call_state, "placeSummonedMob: invalid handle or caster");
				}
				return true;
			});
		}
		if (key == "mobSpellAct") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle,
					const std::string &message_key, sol::optional<bool> hide, sol::optional<bool> arena) -> bool {
				if (!source->operations || !source->operations->mob_spell_act
						|| !source->operations->mob_spell_act(
								handle, message_key, hide.value_or(false), arena.value_or(false))) {
					return luaL_error(call_state, "mobSpellAct: invalid handle, message key, or unavailable API");
				}
				return true;
			});
		}
		if (key == "finishSummonedMob") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle, sol::optional<bool> follow) -> bool {
				if (!source->operations || !source->operations->finish_summoned_mob
						|| !source->operations->finish_summoned_mob(handle, follow.value_or(false))) {
					return luaL_error(call_state, "finishSummonedMob: invalid handle or unavailable API");
				}
				return true;
			});
		}
		if (key == "calcMobDuration") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, std::uint64_t handle, int base) -> double {
				if (!source->operations || !source->operations->calc_mob_duration) {
					return luaL_error(call_state, "calcMobDuration: API is unavailable");
				}
				const auto result = source->operations->calc_mob_duration(handle, base);
				if (!result) return luaL_error(call_state, "calcMobDuration: invalid handle");
				return *result;
			});
		}
		if (key == "setStageResult") {
			return BindSpellMethod(lua, [source](
					sol::this_state call_state, sol::object, const std::string &result) -> bool {
				if (source->operations && source->operations->is_active && !source->operations->is_active()) {
					return luaL_error(call_state, "setStageResult: spell context is inactive");
				}
				if (result == "success") {
					return true;
				}
				if (result == "break") {
					source->stage_success = false;
					return true;
				}
				return luaL_error(call_state, "setStageResult expects 'success' or 'break'");
			});
		}
		if (key == "caster") return BuildSpellCharView(lua, source->caster_uid);
		if (key == "cvict") return BuildSpellCharView(lua, source->cvict_uid);
		if (key == "ovict") return BuildSpellObjView(lua, source->ovict_id);
		if (key == "rvict") return BuildSpellRoomView(lua, source->rvict_vnum);
		if (key == "spellId") return sol::make_object(lua, source->spell_id);
		if (key == "level") return sol::make_object(lua, source->level);
		if (key == "baseLevel") return sol::make_object(lua, source->base_level);
		if (key == "argument") return sol::make_object(lua, source->argument);
		if (key == "potency") return sol::make_object(lua, source->potency);
		if (key == "areaCoefficient") return sol::make_object(lua, source->area_coefficient);
		if (key == "isEntryAction") return sol::make_object(lua, source->is_entry_action);
		if (key == "event") return BuildSpellEventView(lua, source->event);
		if (key == "tickDuration") return sol::make_object(lua, source->tick_duration);
		if (key == "triggerReturn") {
			return source->trigger_return
					? sol::make_object(lua, *source->trigger_return)
					: sol::make_object(lua, sol::lua_nil);
		}
		return sol::make_object(lua, sol::lua_nil);
	};
	metatable[sol::meta_function::new_index] = [source](
			sol::this_state state, sol::object, const std::string &key, sol::object value) {
		if (key == "tickDuration") {
			if (!value.is<int>() || value.as<int>() < -1) {
				return luaL_error(state, "ctx.tickDuration must be an integer greater than or equal to -1");
			}
			source->tick_duration = value.as<int>();
			return 0;
		}
		if (key == "triggerReturn") {
			if (value.get_type() == sol::type::lua_nil) {
				source->trigger_return.reset();
				return 0;
			}
			if (!value.is<int>()) {
				return luaL_error(state, "ctx.triggerReturn must be an integer or nil");
			}
			source->trigger_return = value.as<int>();
			return 0;
		}
		return luaL_error(state, "spell context field '%s' is read-only or unknown", key.c_str());
	};
	metatable["__metatable"] = "locked";
	ctx[sol::metatable_key] = metatable;
	return ctx;
}

sol::table BuildSpellMudNamespace(sol::state &lua)
{
	sol::table mud = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [](sol::this_state state) {
		return luaL_error(state, "mud API is unavailable in spell handlers");
	};
	metatable[sol::meta_function::new_index] = [](sol::this_state state) {
		return luaL_error(state, "mud API is unavailable in spell handlers");
	};
	metatable["__metatable"] = "locked";
	mud[sol::metatable_key] = metatable;
	return mud;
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
	state->ctx.target = nullptr;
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
	RemoveExecClone(state);
	RetireLuaState(state);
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
		state->finished = true;
		m_state_ids.erase(state.get());
		m_waits.erase(it);
		if (remove_exec_clone)
		{
			RemoveExecClone(state);
		}
		// Триггер может снять сам себя, например purge своего предмета: тогда поток еще
		// выполняется, и освободить его можно только после выхода из lua_resume.
		if (!state->running)
		{
			ReleaseLuaReferences(state);
			RetireLuaState(state);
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
		const auto owner_obj_id = obj->get_uid();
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
		auto *instance = state->runtime.trigger;
		if (instance && instance->is_runned)
		{
			// GlobalTriggersStorage may remove and immediately re-add the same instance
			// during OLC updates or rnum rebinding. Deleting it from this observer would
			// recursively enter GlobalTriggersStorage::remove, so defer owner-list cleanup.
			const auto already_queued = std::find_if(m_deferred_exec_clones.begin(),
				m_deferred_exec_clones.end(),
				[instance](const auto &cleanup) { return cleanup.clone == instance; });
			if (already_queued == m_deferred_exec_clones.end())
			{
				m_deferred_exec_clones.push_back({instance, state->owner_script});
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
			state->running = true;
			status = (lua_resume)(state->thread, 0);
			state->running = false;
		}
		HandleResumeResult(id, *state, status);
		if (state->finished)
		{
			ReleaseLuaReferences(state);
			RetireLuaState(state);
		}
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
		state.ctx.target = state.target_id != 0 ? ResolveObjectById(state.target_id) : nullptr;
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

ObjData *ResolveObjectById(object_id_t id)
{
	if (id == 0)
	{
		return nullptr;
	}

	auto obj = world_objects.find_by_uid(id);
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

void RemoveExecClone(const std::shared_ptr<LuaWaitState> &state)
{
	auto *instance = state->runtime.trigger;
	if (instance && instance->is_runned)
	{
		RemoveExecClone({instance, state->owner_script});
	}
}

void RemoveExecClone(const DeferredExecCloneCleanup &cleanup)
{
	if (!cleanup.clone)
	{
		return;
	}

	auto script = cleanup.owner_script.lock();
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
	state->running = true;
	const auto status = (lua_resume)(state->thread, 1);
	state->running = false;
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

CharData *ResolveCharacterByUid(long uid)
{
	// find_char ищет по индексу, а не обходом character_list: обход стоил миллисекунды на каждое
	// обращение Lua к персонажу, и удаление сотен мобов растягивало пульс на сотни мс. И не отдаёт
	// персонажа, уже вынесенного из комнаты, но ещё не вычищенного из списков.
	auto *character = find_char(uid);
	return character && !character->purged() ? character : nullptr;
}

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
	state->owner_uid = ctx.owner ? ctx.owner->get_uid() : 0;
	state->owner_obj_id = ctx.owner_obj ? ctx.owner_obj->get_uid() : 0;
	state->actor_uid = ctx.actor ? ctx.actor->get_uid() : 0;
	state->victim_uid = ctx.victim ? ctx.victim->get_uid() : 0;
	state->object_id = ctx.object ? ctx.object->get_uid() : 0;
	state->target_id = ctx.target ? ctx.target->get_uid() : 0;
	if (ctx.owner)
	{
		state->owner_script = ctx.owner->script;
	}
	else if (ctx.owner_obj)
	{
		state->owner_script = ctx.owner_obj->get_script();
	}
	else if (ctx.owner_room)
	{
		state->owner_script = ctx.owner_room->script;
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
	if (state->finished)
	{
		ReleaseLuaReferences(state);
		RetireLuaState(state);
	}
	else if (!state->waiting)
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

LuaSpellHandlerResult LuaScriptEngine::RunSpellHandler(std::string_view handler_name, const LuaSpellContext &ctx)
{
#if defined(WITH_LUAJIT_PROTOTYPE)
	const auto registry = LiveSpellRegistry();
	const auto it = registry->handlers.find(std::string(handler_name));
	if (it == registry->handlers.end())
	{
		return {ELuaSpellHandlerStatus::kNotFound, true, ctx.tick_duration, ctx.trigger_return, {}};
	}

	static thread_local int spell_handler_depth = 0;
	if (spell_handler_depth >= kLuaMaxSpellHandlerDepth)
	{
		// syslog only: the dispatcher tells the caster and, throttled, the gods (with spell and caster).
		log("SYSERR: Lua manual handler recursion limit exceeded: handler='%s', file='%s', limit=%d",
				std::string(handler_name).c_str(), it->second.source_path.string().c_str(), kLuaMaxSpellHandlerDepth);
		return {ELuaSpellHandlerStatus::kRuntimeError, true, ctx.tick_duration, ctx.trigger_return,
				"handler recursion limit exceeded (" + std::to_string(kLuaMaxSpellHandlerDepth) + ")"};
	}
	struct DepthGuard {
		explicit DepthGuard(int &depth) : depth_(depth) { ++depth_; }
		~DepthGuard() { --depth_; }
		int &depth_;
	} depth_guard(spell_handler_depth);

	auto &lua = LuaVm();
	auto runtime_ctx = std::make_shared<LuaSpellContext>(ctx);
	const sol::table lua_ctx = BuildSpellLuaContext(lua, runtime_ctx);
	// One instruction budget per cast. A nested handler (a spell cast from a handler reaching another
	// Lua handler) runs on the same VM under the outer handler's limits and spends that budget,
	// instead of getting a fresh one at each of kLuaMaxSpellHandlerDepth levels.
	std::optional<LuaExecutionBudget> budget;
	std::optional<LuaRuntimeLimitsScope> limits;
	if (spell_handler_depth == 1)  // depth_guard has already counted this call
	{
		budget.emplace();
		limits.emplace(lua, *budget);
	}
	// Interprets what the handler returned (or the error it raised).
	const auto finish = [&](const sol::protected_function_result &call_result) -> LuaSpellHandlerResult {
		if (!call_result.valid())
		{
			const sol::error error = call_result;
			// syslog only: the dispatcher tells the caster and, throttled, the gods (with spell and caster).
			log("SYSERR: Lua manual handler runtime error: handler='%s', file='%s': %s",
					std::string(handler_name).c_str(), it->second.source_path.string().c_str(), error.what());
			return {ELuaSpellHandlerStatus::kRuntimeError, true,
					runtime_ctx->tick_duration, runtime_ctx->trigger_return, error.what()};
		}
		if (call_result.return_count() == 0)
		{
			return {ELuaSpellHandlerStatus::kExecuted, runtime_ctx->stage_success,
					runtime_ctx->tick_duration, runtime_ctx->trigger_return, {}};
		}

		const sol::object value = call_result.get<sol::object>(0);
		if (value.get_type() == sol::type::lua_nil)
		{
			return {ELuaSpellHandlerStatus::kExecuted, runtime_ctx->stage_success,
					runtime_ctx->tick_duration, runtime_ctx->trigger_return, {}};
		}
		if (value.is<bool>())
		{
			return {ELuaSpellHandlerStatus::kExecuted, value.as<bool>() && runtime_ctx->stage_success,
					runtime_ctx->tick_duration, runtime_ctx->trigger_return, {}};
		}
		if (value.is<std::string>())
		{
			const auto result = value.as<std::string>();
			if (result == "success")
			{
				return {ELuaSpellHandlerStatus::kExecuted, runtime_ctx->stage_success,
						runtime_ctx->tick_duration, runtime_ctx->trigger_return, {}};
			}
			if (result == "break")
			{
				return {ELuaSpellHandlerStatus::kExecuted, false,
						runtime_ctx->tick_duration, runtime_ctx->trigger_return, {}};
			}
		}

		// syslog only: the dispatcher tells the caster and, throttled, the gods (with spell and caster).
		log("SYSERR: Lua manual handler returned unsupported value: handler='%s', file='%s', type='%s'",
				std::string(handler_name).c_str(), it->second.source_path.string().c_str(),
				sol::type_name(value.lua_state(), value.get_type()).c_str());
		return {ELuaSpellHandlerStatus::kRuntimeError, true,
				runtime_ctx->tick_duration, runtime_ctx->trigger_return,
				"handler returned unsupported value of type " + sol::type_name(value.lua_state(), value.get_type())};
	};

	// The file's body runs first. If it returns a function (the older form, a file that is
	// `return function(ctx) ... end`), that function is the handler and runs next. Take it out as a
	// reference and let the body's result go before calling it: sol pops a result's values off the
	// Lua stack when it goes away, so two live results must not overlap.
	sol::protected_function returned_handler;
	{
		const auto body_result = it->second.function(lua_ctx);
		if (!body_result.valid() || body_result.return_count() == 0
				|| body_result.get<sol::object>(0).get_type() != sol::type::function)
		{
			return finish(body_result);
		}
		returned_handler = body_result.get<sol::object>(0).as<sol::protected_function>();
	}
	return finish(returned_handler(lua_ctx));
#else
	(void)handler_name;
	return {ELuaSpellHandlerStatus::kUnavailable, true, ctx.tick_duration, ctx.trigger_return, {}};
#endif
}

#if defined(WITH_LUAJIT_PROTOTYPE)
namespace {

struct LuaSpellHandlerCompileResult {
	bool success = false;
	std::string error;
	sol::protected_function function;
};

// Shared by BuildSpellHandlerRegistry and ValidateSpellHandlerSource so an in-game edit is
// checked by the same path as the real load.
LuaSpellHandlerCompileResult CompileSpellHandlerSource(sol::state &lua, const std::string &source,
		const std::filesystem::path &display_path)
{
	LuaSpellHandlerCompileResult result;
	const auto chunk_name = "@" + display_path.generic_string();
	// The file is the handler's body, and the cast's context is its argument, named ctx. The prefix
	// goes on the first line so error line numbers stay those of the file; a leading UTF-8 BOM stays
	// first. A file that instead returns function(ctx) ... end still works: RunSpellHandler calls
	// what the body returns when it is a function, as Lua triggers do.
	constexpr std::string_view kBom = "\xEF\xBB\xBF";
	constexpr std::string_view kCtxPrefix = "local ctx = ...; ";
	const bool has_bom = source.compare(0, kBom.size(), kBom) == 0;
	std::string body;
	body.reserve(source.size() + kCtxPrefix.size());
	if (has_bom)
	{
		body.append(kBom);
	}
	body.append(kCtxPrefix);
	body.append(source, has_bom ? kBom.size() : 0, std::string::npos);
	const sol::load_result load_result = lua.load(body, chunk_name);
	if (!load_result.valid())
	{
		const sol::error error = load_result;
		result.error = LuaErrorText(display_path, "compile", error);
		return result;
	}

	sol::protected_function chunk = load_result;
	sol::environment environment(lua, sol::create, lua.globals());
	environment["mud"] = BuildSpellMudNamespace(lua);
	sol::set_environment(environment, chunk);
	result.success = true;
	result.function = chunk;
	return result;
}

} // namespace
#endif

LuaSpellRegistryLoadResult LuaScriptEngine::BuildSpellHandlerRegistry(const std::filesystem::path &directory)
{
	LuaSpellRegistryLoadResult result;
#if defined(WITH_LUAJIT_PROTOTYPE)
	auto candidate = std::make_shared<LuaSpellRegistryState>();
	std::error_code error_code;
	if (!std::filesystem::exists(directory, error_code))
	{
		if (error_code)
		{
			result.error = "cannot inspect Lua manual handler directory '" + directory.string()
					+ "': " + error_code.message();
			return result;
		}
		result.success = true;
		result.candidate.storage_ = std::move(candidate);
		return result;
	}
	if (!std::filesystem::is_directory(directory, error_code) || error_code)
	{
		result.error = "Lua manual handler path is not a directory: '" + directory.string() + "'";
		return result;
	}

	std::vector<std::filesystem::path> files;
	for (std::filesystem::directory_iterator it(directory, error_code), end; it != end && !error_code; it.increment(error_code))
	{
		const auto extension = it->path().extension().string();
		if (AsciiLower(extension) != ".lua")
		{
			continue;
		}
		if (extension != ".lua")
		{
			result.error = "Lua manual handler extension must be lowercase '.lua': '" + it->path().string() + "'";
			return result;
		}
		if (!it->is_regular_file(error_code) || error_code)
		{
			result.error = "Lua manual handler is not a regular file: '" + it->path().string() + "'";
			return result;
		}
		files.push_back(it->path());
	}
	if (error_code)
	{
		result.error = "cannot enumerate Lua manual handler directory '" + directory.string()
				+ "': " + error_code.message();
		return result;
	}
	std::sort(files.begin(), files.end());

	std::set<std::string> folded_names;
	auto &lua = LuaVm();
	for (const auto &path : files)
	{
		const auto name = path.stem().string();
		if (!IsValidSpellHandlerName(name))
		{
			result.error = "invalid Lua manual handler name '" + name + "' in '" + path.string() + "'";
			return result;
		}
		if (!folded_names.insert(AsciiLower(name)).second)
		{
			result.error = "duplicate Lua manual handler name (case-insensitive): '" + name + "'";
			return result;
		}

		std::string read_error;
		const auto source = ReadLuaFile(path, read_error);
		if (!read_error.empty())
		{
			result.error = std::move(read_error);
			return result;
		}
		const auto compiled = CompileSpellHandlerSource(lua, source, path);
		if (!compiled.success)
		{
			result.error = compiled.error;
			return result;
		}

		candidate->handlers.emplace(name, LuaSpellHandlerEntry{compiled.function, path});
		candidate->handler_names.push_back(name);
	}

	result.success = true;
	result.handler_names = candidate->handler_names;
	result.candidate.storage_ = std::move(candidate);
#else
	(void)directory;
	result.success = true;
#endif
	return result;
}

void LuaScriptEngine::CommitSpellHandlerRegistry(LuaSpellRegistryCandidate candidate)
{
#if defined(WITH_LUAJIT_PROTOTYPE)
	if (candidate.storage_)
	{
		LiveSpellRegistry() = std::static_pointer_cast<LuaSpellRegistryState>(std::move(candidate.storage_));
	}
#else
	(void)candidate;
#endif
}

std::vector<std::string> LuaScriptEngine::SpellHandlerNames()
{
#if defined(WITH_LUAJIT_PROTOTYPE)
	return LiveSpellRegistry()->handler_names;
#else
	return {};
#endif
}

const std::filesystem::path &LuaScriptEngine::SpellHandlerDirectory()
{
	static const std::filesystem::path directory{"cfg/spells/lua"};
	return directory;
}

bool LuaScriptEngine::IsValidSpellHandlerName(std::string_view name)
{
	const auto is_ascii_alpha = [](unsigned char ch) {
		return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
	};
	const auto is_ascii_digit = [](unsigned char ch) {
		return ch >= '0' && ch <= '9';
	};
	if (name.empty() || (!is_ascii_alpha(static_cast<unsigned char>(name.front())) && name.front() != '_'))
	{
		return false;
	}
	return std::all_of(name.begin() + 1, name.end(), [&](unsigned char ch) {
		return is_ascii_alpha(static_cast<unsigned char>(ch)) || is_ascii_digit(static_cast<unsigned char>(ch))
				|| ch == '_';
	});
}

std::filesystem::path LuaScriptEngine::SpellHandlerPath(const std::filesystem::path &directory,
		std::string_view name, bool disabled)
{
	return directory / (std::string(name) + (disabled ? ".lua.off" : ".lua"));
}

std::vector<std::string> LuaScriptEngine::DisabledSpellHandlerNames(const std::filesystem::path &directory)
{
	static constexpr std::string_view kDisabledSuffix = ".lua.off";
	std::vector<std::string> names;
	std::error_code error_code;
	for (std::filesystem::directory_iterator it(directory, error_code), end; it != end && !error_code; it.increment(error_code))
	{
		const auto file_name = it->path().filename().string();
		if (file_name.size() <= kDisabledSuffix.size() || !file_name.ends_with(kDisabledSuffix))
		{
			continue;
		}
		auto name = file_name.substr(0, file_name.size() - kDisabledSuffix.size());
		if (IsValidSpellHandlerName(name))
		{
			names.push_back(std::move(name));
		}
	}
	std::sort(names.begin(), names.end());
	return names;
}

std::optional<std::string> LuaScriptEngine::ReadSpellHandlerSource(std::string_view name, std::string &error,
		bool disabled)
{
	if (!IsValidSpellHandlerName(name))
	{
		error = "invalid Lua manual handler name '" + std::string(name) + "'";
		return std::nullopt;
	}
	const auto path = SpellHandlerPath(SpellHandlerDirectory(), name, disabled);
	std::string read_error;
	auto source = ReadLuaFile(path, read_error);
	if (!read_error.empty())
	{
		error = std::move(read_error);
		return std::nullopt;
	}
	return source;
}

LuaSpellHandlerValidationResult LuaScriptEngine::ValidateSpellHandlerSource(std::string_view name,
		const std::string &source)
{
	LuaSpellHandlerValidationResult result;
	if (!IsValidSpellHandlerName(name))
	{
		result.error = "invalid Lua manual handler name '" + std::string(name) + "'";
		return result;
	}
#if defined(WITH_LUAJIT_PROTOTYPE)
	const auto display_path = SpellHandlerDirectory() / (std::string(name) + ".lua");
	const auto compiled = CompileSpellHandlerSource(LuaVm(), source, display_path);
	if (!compiled.success)
	{
		result.error = compiled.error;
		return result;
	}
	result.success = true;
#else
	(void)source;
	result.error = "Lua is unavailable in this build (WITH_LUAJIT_PROTOTYPE not defined)";
#endif
	return result;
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
