#include "engine/scripting/lua/lua_internal.h"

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
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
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
	long owner_uid = 0;
	object_id_t owner_obj_id = 0;
	long actor_uid = 0;
	long victim_uid = 0;
	object_id_t object_id = 0;
	bool waiting = false;
	bool finished = false;
	bool cancelled = false;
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

bool CanTriggerWait(Trigger *trigger)
{
	if (!trigger)
	{
		return false;
	}
	if (trigger->get_attach_type() == MOB_TRIGGER && IS_SET(GET_TRIG_TYPE(trigger), MTRIG_DEATH))
	{
		return false;
	}
	if (trigger->get_attach_type() == OBJ_TRIGGER && IS_SET(GET_TRIG_TYPE(trigger), OTRIG_PURGE))
	{
		return false;
	}
	return true;
}

bool ShouldRunFunctionInCoroutine(Trigger *trigger)
{
	return CanTriggerWait(trigger);
}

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

bool IsValidSpellHandlerName(const std::string &name)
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
		return is_ascii_alpha(ch) || is_ascii_digit(ch) || ch == '_';
	});
}

std::string AsciiLower(std::string value)
{
	std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
		return static_cast<char>(std::tolower(ch));
	});
	return value;
}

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
		return BuildRoomView(lua, LuaRoomView{room}, true, {});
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
		const auto id = value.as<sol::table>().get<sol::optional<std::uint64_t>>("id");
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

sol::table BuildSpellLuaContext(sol::state &lua, std::shared_ptr<LuaSpellContext> source)
{
	sol::table ctx = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, source](
			sol::this_state, sol::object, const std::string &key) -> sol::object {
		if (key == "sendSpellMessage") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "spellAct") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		auto build_stage = [&lua, source](ELuaSpellStage stage) {
			return sol::make_object(lua, sol::as_function([source, stage](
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
			}));
		};
		if (key == "runDamage") return build_stage(ELuaSpellStage::kDamage);
		if (key == "runAffects") return build_stage(ELuaSpellStage::kAffects);
		if (key == "runUnaffects") return build_stage(ELuaSpellStage::kUnaffects);
		if (key == "runPoints") return build_stage(ELuaSpellStage::kPoints);
		if (key == "saving") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "pkActionType") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "pkAgroAction") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "antiSavingModifier") {
			return sol::make_object(lua, sol::as_function([source](sol::this_state call_state, sol::object,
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
			}));
		}
		if (key == "isFearImmune") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "flee") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "forgetSpells") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "identifyObject") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "identifyCharacter" || key == "testerIdentifyCharacter") {
			const bool tester = key == "testerIdentifyCharacter";
			return sol::make_object(lua, sol::as_function([source, tester](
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
			}));
		}
		if (key == "drinkContainer") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "fillDrinkContainer") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> object_arg,
					const std::string &liquid, int amount) -> bool {
				if (!source->operations || !source->operations->fill_drink_container) {
					return luaL_error(call_state, "fillDrinkContainer: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto object = ResolveSpellObjArgument(object_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source);
				if (!object || *object == 0
						|| !source->operations->fill_drink_container(*object, liquid, amount)) {
					return luaL_error(call_state, "fillDrinkContainer: invalid arguments");
				}
				return true;
			}));
		}
		if (key == "setThirst") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "enterRoomAllowed") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "moveCharacter") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, sol::optional<sol::object> target_arg,
					int room_vnum) -> bool {
				if (!source->operations || !source->operations->move_character) {
					return luaL_error(call_state, "moveCharacter: API is unavailable");
				}
				sol::state_view call_lua(call_state);
				const auto target = ResolveSpellCharArgument(target_arg.value_or(
						sol::make_object(call_lua, sol::lua_nil)), *source, source->cvict_uid);
				const auto result = target ? source->operations->move_character(*target, room_vnum) : std::nullopt;
				if (!result) return luaL_error(call_state, "moveCharacter: invalid target or room");
				return *result;
			}));
		}
		if (key == "lookAtRoom") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "runGreetTriggers") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "randomZoneRoom") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "closeRentRoom") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, int room_vnum) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->close_rent_room) {
					luaL_error(call_state, "closeRentRoom: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->close_rent_room(room_vnum);
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			}));
		}
		if (key == "recallLoadRoom") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "relocateTargetRoom") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "sameGroup") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "recallEnemyAgroAllowed") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "setBattleLag") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "isAutonomousNpc") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "isAtLeastImmortalLevel") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "roll") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, int from, int to) -> int {
				if (!source->operations || !source->operations->roll) {
					return luaL_error(call_state, "roll: API is unavailable");
				}
				return source->operations->roll(from, to);
			}));
		}
		if (key == "currentMonth") {
			return sol::make_object(lua, sol::as_function([source](sol::this_state call_state, sol::object) -> int {
				if (!source->operations || !source->operations->current_month) {
					return luaL_error(call_state, "currentMonth: API is unavailable");
				}
				return source->operations->current_month();
			}));
		}
		if (key == "currentTemperature") {
			return sol::make_object(lua, sol::as_function([source](sol::this_state call_state, sol::object) -> int {
				if (!source->operations || !source->operations->current_temperature) {
					return luaL_error(call_state, "currentTemperature: API is unavailable");
				}
				return source->operations->current_temperature();
			}));
		}
		if (key == "resolveSkyArgument") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, const std::string &argument) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->resolve_sky_argument) {
					luaL_error(call_state, "resolveSkyArgument: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->resolve_sky_argument(argument);
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			}));
		}
		if (key == "rollPrecipitation") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, const std::string &flag_name, int chance1,
					int chance2, int chance3) -> int {
				if (!source->operations || !source->operations->roll_precipitation) {
					return luaL_error(call_state, "rollPrecipitation: API is unavailable");
				}
				return source->operations->roll_precipitation(flag_name, chance1, chance2, chance3);
			}));
		}
		if (key == "applyZoneWeather") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "isSummonable") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "isGodscursed") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "isCharmice") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "remort") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "portalTargetRoom") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "pkActionTypeSummon") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "incrementPkRevenge") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "isArenaMasterHere") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "openPortal") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "sendRawText") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "hasDescriptor") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "masterUid") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "isNoRentable") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "hasEnemy") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "getWait") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "summonRoomsCheck") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "prepareSummonArrival") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "finishSummonArrival") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, sol::object target_arg, int old_room_vnum) -> bool {
				if (!source->operations || !source->operations->finish_summon_arrival) {
					return luaL_error(call_state, "finishSummonArrival: API is unavailable");
				}
				const auto target = ResolveSpellCharArgument(target_arg, *source, source->cvict_uid);
				const auto result = target
						? source->operations->finish_summon_arrival(*target, old_room_vnum) : std::nullopt;
				if (!result) return luaL_error(call_state, "finishSummonArrival: invalid target");
				return *result;
			}));
		}
		if (key == "hasValidRoom") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "locateObjectCandidates") {
			return sol::make_object(lua, sol::as_function([source](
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
				out["remainingBudget"] = result->remaining_budget;
				return sol::make_object(call_lua, out);
			}));
		}
		if (key == "locateClanChest") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "isCorpse") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, sol::object object_arg) -> bool {
				if (!source->operations || !source->operations->is_corpse) {
					return luaL_error(call_state, "isCorpse: API is unavailable");
				}
				const auto object = ResolveSpellObjArgument(object_arg, *source);
				const auto result = (object && *object != 0) ? source->operations->is_corpse(*object) : std::nullopt;
				if (!result) return luaL_error(call_state, "isCorpse: invalid object");
				return *result;
			}));
		}
		if (key == "corpseMobVnum") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, sol::object object_arg) -> int {
				if (!source->operations || !source->operations->corpse_mob_vnum) {
					return luaL_error(call_state, "corpseMobVnum: API is unavailable");
				}
				const auto object = ResolveSpellObjArgument(object_arg, *source);
				const auto result = (object && *object != 0)
						? source->operations->corpse_mob_vnum(*object) : std::nullopt;
				if (!result) return luaL_error(call_state, "corpseMobVnum: invalid object");
				return *result;
			}));
		}
		if (key == "mobPrototypeStats") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "castSuccess") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "hasFeat") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, sol::object target_arg,
					const std::string &feat_name) -> bool {
				if (!source->operations || !source->operations->has_feat) {
					return luaL_error(call_state, "hasFeat: API is unavailable");
				}
				const auto target = ResolveSpellCharArgument(target_arg, *source, source->caster_uid);
				const auto result = target ? source->operations->has_feat(*target, feat_name) : std::nullopt;
				if (!result) return luaL_error(call_state, "hasFeat: invalid target");
				return *result;
			}));
		}
		if (key == "createNecroMob") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, int vnum) -> sol::object {
				sol::state_view call_lua(call_state);
				if (!source->operations || !source->operations->create_necro_mob) {
					luaL_error(call_state, "createNecroMob: API is unavailable");
					return sol::make_object(call_lua, sol::lua_nil);
				}
				const auto result = source->operations->create_necro_mob(vnum);
				return result ? sol::make_object(call_lua, *result) : sol::make_object(call_lua, sol::lua_nil);
			}));
		}
		if (key == "extractCorpseObject") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, sol::object object_arg) -> bool {
				if (!source->operations || !source->operations->extract_corpse_object) {
					return luaL_error(call_state, "extractCorpseObject: API is unavailable");
				}
				const auto object = ResolveSpellObjArgument(object_arg, *source);
				if (!object || *object == 0 || !source->operations->extract_corpse_object(*object)) {
					return luaL_error(call_state, "extractCorpseObject: invalid object");
				}
				return true;
			}));
		}
		if (key == "renameAsUndead") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->rename_as_undead
						|| !source->operations->rename_as_undead(handle)) {
					return luaL_error(call_state, "renameAsUndead: invalid handle or unavailable API");
				}
				return true;
			}));
		}
		if (key == "checkSummonProtection") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->check_summon_protection) {
					return luaL_error(call_state, "checkSummonProtection: API is unavailable");
				}
				const auto result = source->operations->check_summon_protection(handle);
				if (!result) return luaL_error(call_state, "checkSummonProtection: invalid handle");
				return *result;
			}));
		}
		if (key == "boostNecroDamage") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->boost_necro_damage
						|| !source->operations->boost_necro_damage(handle)) {
					return luaL_error(call_state, "boostNecroDamage: invalid handle or unavailable API");
				}
				return true;
			}));
		}
		if (key == "checkCharmiceLimit") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> bool {
				if (!source->operations || !source->operations->check_charmice_limit) {
					return luaL_error(call_state, "checkCharmiceLimit: API is unavailable");
				}
				const auto result = source->operations->check_charmice_limit(handle);
				if (!result) return luaL_error(call_state, "checkCharmiceLimit: invalid handle");
				return *result;
			}));
		}
		if (key == "abortNecroMob") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "finalizeSummonedMob") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, std::uint64_t handle) -> int {
				if (!source->operations || !source->operations->finalize_necro_mob) {
					return luaL_error(call_state, "finalizeSummonedMob: API is unavailable");
				}
				const auto result = source->operations->finalize_necro_mob(handle);
				if (!result) return luaL_error(call_state, "finalizeSummonedMob: invalid handle");
				return *result;
			}));
		}
		if (key == "enhanceAnimateDead") {
			return sol::make_object(lua, sol::as_function([source](
					sol::this_state call_state, sol::object, std::uint64_t handle, int mob_num,
					int duration) -> bool {
				if (!source->operations || !source->operations->enhance_animate_dead
						|| !source->operations->enhance_animate_dead(handle, mob_num, duration)) {
					return luaL_error(call_state, "enhanceAnimateDead: invalid handle or unavailable API");
				}
				return true;
			}));
		}
		if (key == "finishNecroMob") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
		}
		if (key == "setStageResult") {
			return sol::make_object(lua, sol::as_function([source](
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
			}));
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

	state->ctx.owner = nullptr;
	state->ctx.actor = nullptr;
	state->ctx.victim = nullptr;
	state->ctx.owner_obj = nullptr;
	state->ctx.object = nullptr;
	state->ctx.owner_room = nullptr;
	state->runtime = LuaRuntimeContext{};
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

	void Remove(unsigned long long id, bool unregister_trigger_observer = true)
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
		if (state->thread_ref != LUA_NOREF)
		{
			if (state->thread)
			{
				lua_settop(state->thread, 0);
			}
			luaL_unref(LuaVm().lua_state(), LUA_REGISTRYINDEX, state->thread_ref);
			state->thread_ref = LUA_NOREF;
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
		state->finished = true;
		m_state_ids.erase(state.get());
		m_waits.erase(it);
		RetireLuaState(state);
	}

	void Cancel(unsigned long long id, bool unregister_trigger_observer = true)
	{
		auto it = m_waits.find(id);
		if (it == m_waits.end())
		{
			return;
		}
		it->second->cancelled = true;
		Remove(id, unregister_trigger_observer);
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
			Cancel(id);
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
			Cancel(id);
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
			Cancel(id);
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
		InstallLuaRuntimeLimits(state->thread, budget);
		state->waiting = false;
		const auto status = (lua_resume)(state->thread, 0);
		ClearLuaRuntimeLimits(state->thread);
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

void LuaWaitTriggerObserver::notify(Trigger *)
{
	LuaWaitRegistry::Instance().Cancel(m_wait_id, false);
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
	InstallLuaRuntimeLimits(state->thread, budget);
	const auto status = (lua_resume)(state->thread, 1);
	ClearLuaRuntimeLimits(state->thread);
	if (status == LUA_YIELD)
	{
		return 1;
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
		return 1;
	}

	sol::object first(sol::stack_object(state->thread, 1));
	if (first.get_type() == sol::type::lua_nil)
	{
		return 1;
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

bool LuaWaitRegistrySchedule(LuaRuntimeContext runtime, int pulses)
{
	return LuaWaitRegistry::Instance().Schedule(runtime, pulses);
}

#endif // WITH_LUAJIT_PROTOTYPE

int LuaScriptEngine::RunTrigger(Trigger *trigger, const LuaTriggerContext &ctx)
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
	state->owner_uid = ctx.owner ? ctx.owner->get_uid() : 0;
	state->owner_obj_id = ctx.owner_obj ? ctx.owner_obj->get_id() : 0;
	state->actor_uid = ctx.actor ? ctx.actor->get_uid() : 0;
	state->victim_uid = ctx.victim ? ctx.victim->get_uid() : 0;
	state->object_id = ctx.object ? ctx.object->get_id() : 0;
	state->runtime.trigger = trigger;
	state->runtime.owner = ctx.owner;
	state->runtime.owner_obj = ctx.owner_obj;
	state->runtime.owner_room = ResolveOwnerRoom(ctx);
	state->runtime.wait_state = state.get();
	GET_TRIG_DEPTH(trigger) = 1;

	sol::table lua_ctx = BuildLuaContext(lua, ctx, state->runtime);
	sol::environment environment(lua, sol::create, lua.globals());
	InstallLuaContextGlobals(lua, environment, lua_ctx);
	environment["ctx"] = lua_ctx;
	environment["mud"] = BuildMudNamespace(lua, &state->runtime);
	LuaExecutionBudget budget;
	InstallLuaRuntimeLimits(lua, budget);
	const sol::load_result load_result = lua.load(trigger->get_lua_script_source(), GetLuaTriggerChunkName(trigger));
	if (!load_result.valid())
	{
		ClearLuaRuntimeLimits(lua);
		const sol::error err = load_result;
		LogLuaError(state->runtime, "script", err);
		MarkLuaTriggerFinished(trigger);
		RetireLuaState(state);
		return 1;
	}
	sol::protected_function chunk = load_result;
	sol::set_environment(environment, chunk);
	sol::object entrypoint_object = BuildLuaEntrypoint(lua, chunk, state->runtime);
	if (entrypoint_object.get_type() != sol::type::function)
	{
		ClearLuaRuntimeLimits(lua);
		MarkLuaTriggerFinished(trigger);
		RetireLuaState(state);
		return 1;
	}
	sol::protected_function entrypoint = entrypoint_object;
	if (!ShouldRunFunctionInCoroutine(trigger))
	{
		const auto result = ConvertLuaResult(entrypoint(lua_ctx), state->runtime, lua_ctx, false);
		ClearLuaRuntimeLimits(lua);
		MarkLuaTriggerFinished(trigger);
		RetireLuaState(state);
		return result;
	}
	ClearLuaRuntimeLimits(lua);
	entrypoint.push();
	state->entrypoint_ref = luaL_ref(lua.lua_state(), LUA_REGISTRYINDEX);
	lua_ctx.push();
	state->ctx_ref = luaL_ref(lua.lua_state(), LUA_REGISTRYINDEX);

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
		return {ELuaSpellHandlerStatus::kNotFound, true, ctx.tick_duration, ctx.trigger_return};
	}

	static thread_local int spell_handler_depth = 0;
	if (spell_handler_depth >= kLuaMaxSpellHandlerDepth)
	{
		err_log("Lua manual handler recursion limit exceeded: handler='%s', file='%s', limit=%d",
				std::string(handler_name).c_str(), it->second.source_path.string().c_str(), kLuaMaxSpellHandlerDepth);
		return {ELuaSpellHandlerStatus::kRuntimeError, true, ctx.tick_duration, ctx.trigger_return};
	}
	struct DepthGuard {
		explicit DepthGuard(int &depth) : depth_(depth) { ++depth_; }
		~DepthGuard() { --depth_; }
		int &depth_;
	} depth_guard(spell_handler_depth);

	auto &lua = LuaVm();
	auto runtime_ctx = std::make_shared<LuaSpellContext>(ctx);
	const sol::table lua_ctx = BuildSpellLuaContext(lua, runtime_ctx);
	LuaExecutionBudget budget;
	InstallLuaRuntimeLimits(lua, budget);
	const auto call_result = it->second.function(lua_ctx);
	ClearLuaRuntimeLimits(lua);
	if (!call_result.valid())
	{
		const sol::error error = call_result;
		err_log("Lua manual handler runtime error: handler='%s', file='%s': %s",
				std::string(handler_name).c_str(), it->second.source_path.string().c_str(), error.what());
		return {ELuaSpellHandlerStatus::kRuntimeError, true,
				runtime_ctx->tick_duration, runtime_ctx->trigger_return};
	}
	if (call_result.return_count() == 0)
	{
		return {ELuaSpellHandlerStatus::kExecuted, runtime_ctx->stage_success,
				runtime_ctx->tick_duration, runtime_ctx->trigger_return};
	}

	const sol::object value = call_result.get<sol::object>(0);
	if (value.get_type() == sol::type::lua_nil)
	{
		return {ELuaSpellHandlerStatus::kExecuted, runtime_ctx->stage_success,
				runtime_ctx->tick_duration, runtime_ctx->trigger_return};
	}
	if (value.is<bool>())
	{
		return {ELuaSpellHandlerStatus::kExecuted, value.as<bool>() && runtime_ctx->stage_success,
				runtime_ctx->tick_duration, runtime_ctx->trigger_return};
	}
	if (value.is<std::string>())
	{
		const auto result = value.as<std::string>();
		if (result == "success")
		{
			return {ELuaSpellHandlerStatus::kExecuted, runtime_ctx->stage_success,
					runtime_ctx->tick_duration, runtime_ctx->trigger_return};
		}
		if (result == "break")
		{
			return {ELuaSpellHandlerStatus::kExecuted, false,
					runtime_ctx->tick_duration, runtime_ctx->trigger_return};
		}
	}

	err_log("Lua manual handler returned unsupported value: handler='%s', file='%s', type='%s'",
			std::string(handler_name).c_str(), it->second.source_path.string().c_str(),
			sol::type_name(value.lua_state(), value.get_type()).c_str());
	return {ELuaSpellHandlerStatus::kRuntimeError, true,
			runtime_ctx->tick_duration, runtime_ctx->trigger_return};
#else
	(void)handler_name;
	return {ELuaSpellHandlerStatus::kUnavailable, true, ctx.tick_duration, ctx.trigger_return};
#endif
}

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
		const auto chunk_name = "@" + path.generic_string();
		const sol::load_result load_result = lua.load(source, chunk_name);
		if (!load_result.valid())
		{
			const sol::error error = load_result;
			result.error = LuaErrorText(path, "compile", error);
			return result;
		}

		sol::protected_function chunk = load_result;
		sol::environment environment(lua, sol::create, lua.globals());
		environment["mud"] = BuildSpellMudNamespace(lua);
		sol::set_environment(environment, chunk);
		LuaExecutionBudget budget;
		InstallLuaRuntimeLimits(lua, budget);
		const auto entrypoint_result = chunk();
		ClearLuaRuntimeLimits(lua);
		if (!entrypoint_result.valid())
		{
			const sol::error error = entrypoint_result;
			result.error = LuaErrorText(path, "entrypoint", error);
			return result;
		}
		if (entrypoint_result.return_count() == 0)
		{
			result.error = "Lua manual handler file must return a function: '" + path.string() + "'";
			return result;
		}
		const sol::object entrypoint_object = entrypoint_result.get<sol::object>(0);
		if (entrypoint_object.get_type() != sol::type::function)
		{
			result.error = "Lua manual handler file must return a function: '" + path.string() + "'";
			return result;
		}

		candidate->handlers.emplace(name, LuaSpellHandlerEntry{entrypoint_object.as<sol::protected_function>(), path});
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
}

} // namespace lua_scripting

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
