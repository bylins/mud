#include "engine/scripting/lua/lua_internal.h"

#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "utils/utils_string.h"

#if defined(WITH_LUA_SCRIPTING)

namespace lua_scripting {
namespace {

RoomRnum GetContextRoom(const LuaTriggerContext &source, LuaRuntimeContext runtime)
{
	if (runtime.owner_room != kNowhere)
	{
		return runtime.owner_room;
	}
	if (source.actor && source.actor->in_room != kNowhere)
	{
		return source.actor->in_room;
	}
	if (source.victim && source.victim->in_room != kNowhere)
	{
		return source.victim->in_room;
	}
	return kNowhere;
}

const char *GetLuaContextGlobalField(const std::string &key)
{
	if (key == "tgTrigger")
	{
		return "trigger";
	}
	if (key == "tgOwner")
	{
		return "owner";
	}
	if (key == "tgActor")
	{
		return "actor";
	}
	if (key == "tgVictim")
	{
		return "victim";
	}
	if (key == "tgObject")
	{
		return "object";
	}
	if (key == "tgTarget")
	{
		return "target";
	}
	if (key == "tgRoom")
	{
		return "room";
	}
	if (key == "tgCommand")
	{
		return "command";
	}
	if (key == "tgSpeech")
	{
		return "speech";
	}
	if (key == "tgDirection")
	{
		return "direction";
	}
	if (key == "tgDamageAmount")
	{
		return "damageAmount";
	}
	if (key == "tgDamageType")
	{
		return "damageType";
	}
	if (key == "tgAmount")
	{
		return "amount";
	}
	if (key == "tgSpellId")
	{
		return "spellId";
	}
	if (key == "tgSpellName")
	{
		return "spellName";
	}
	if (key == "tgViolent")
	{
		return "violent";
	}
	if (key == "tgRound")
	{
		return "round";
	}
	if (key == "tgMode")
	{
		return "mode";
	}
	if (key == "tgDamageKind")
	{
		return "damageKind";
	}
	if (key == "tgHand")
	{
		return "hand";
	}
	if (key == "tgKillList")
	{
		return "killList";
	}
	if (key == "tgWhere")
	{
		return "where";
	}
	if (key == "tgTime")
	{
		return "time";
	}
	if (key == "tgTimeDay")
	{
		return "timeDay";
	}
	return nullptr;
}

} // namespace

sol::table BuildLuaContext(sol::state &lua, const LuaTriggerContext &source, LuaRuntimeContext runtime)
{
	sol::table ctx = lua.create_table();
	RefreshLuaContext(lua, ctx, source, runtime);
	// Входящий в комнату еще стоит в соседней клетке. Привязка к комнате триггера сделала бы
	// ctx.actor пустым, поэтому при запуске берем клетку, где он стоит. После mud.wait
	// RefreshLuaContext снова привязывает его к комнате триггера.
	if (runtime.owner_room != kNowhere && source.actor && source.actor->in_room != kNowhere
		&& source.actor->in_room != runtime.owner_room)
	{
		ctx["actor"] = BuildCharView(lua, source.actor, runtime, source.actor->in_room);
	}
	return ctx;
}

void RefreshLuaContext(sol::state &lua, sol::table ctx, const LuaTriggerContext &source, LuaRuntimeContext runtime)
{
	sol::table trigger_table = lua.create_table();
	const auto context_room = GetContextRoom(source, runtime);

	trigger_table["vnum"] = GetTriggerVnum(runtime.trigger);
	trigger_table["rnum"] = runtime.trigger ? runtime.trigger->get_rnum() : -1;
	trigger_table["name"] = runtime.trigger ? runtime.trigger->get_name() : "";
	trigger_table["attachType"] = runtime.trigger ? static_cast<int>(runtime.trigger->get_attach_type()) : 0;
	trigger_table["triggerType"] = runtime.trigger ? runtime.trigger->get_trigger_type() : 0;
	ctx["trigger"] = trigger_table;
	if (source.owner)
	{
		ctx["owner"] = BuildCharView(lua, source.owner, runtime);
	}
	else if (source.owner_obj)
	{
		ctx["owner"] = BuildObjView(lua, source.owner_obj, runtime);
	}
	else if (source.owner_room)
	{
		ctx["owner"] = BuildRoomView(lua, LuaRoomView{source.owner_room->vnum}, runtime);
	}
	else
	{
		ctx["owner"] = sol::lua_nil;
	}
	ctx["actor"] = BuildCharView(lua, source.actor, runtime, context_room);
	ctx["victim"] = BuildCharView(lua, source.victim, runtime, context_room);
	ctx["object"] = BuildObjView(lua, source.object, runtime);
	ctx["target"] = BuildObjView(lua, source.target, runtime);
	ctx["command"] = source.command;
	sol::table argument = lua.create_table();
	std::string rest = source.argument;
	int argument_word_index = 1;
	for (;;)
	{
		const auto word = utils::ExtractFirstArgument(rest, rest);
		if (word.empty())
		{
			break;
		}
		argument[argument_word_index++] = word;
	}
	ctx["argument"] = argument;
	ctx["speech"] = source.speech;
	ctx["direction"] = source.direction;
	ctx["damageAmount"] = source.damage_amount;
	ctx["damageType"] = source.damage_type;
	ctx["amount"] = source.amount;
	ctx["spellId"] = source.spell_id;
	ctx["spellName"] = source.spell_name;
	ctx["violent"] = source.violent;
	ctx["round"] = source.round;
	ctx["mode"] = source.mode;
	ctx["damageKind"] = source.damage_kind;
	ctx["hand"] = source.hand;
	// Список убитых хранится uid'ами: при каждой сборке ctx (и после mud.wait) берём только
	// тех, кто ещё в игре.
	sol::table kill_list = lua.create_table();
	int kill_index = 0;
	for (const auto uid : source.kill_list)
	{
		if (auto *killed = ResolveCharacterByUid(uid))
		{
			kill_list[++kill_index] = BuildCharView(lua, killed, runtime);
		}
	}
	ctx["killList"] = kill_list;
	ctx["where"] = source.where;
	ctx["time"] = source.time;
	ctx["timeDay"] = source.time_day;
	if (source.owner)
	{
		ctx["room"] = BuildRoomView(lua, source.owner, runtime);
	}
	else if (source.owner_obj)
	{
		ctx["room"] = BuildRoomView(lua, MakeLuaRoomView(runtime.owner_room), runtime);
	}
	else if (source.owner_room)
	{
		ctx["room"] = BuildRoomView(lua, LuaRoomView{source.owner_room->vnum}, runtime);
	}
	else
	{
		ctx["room"] = sol::lua_nil;
	}
}

void InstallLuaContextGlobals(sol::state &lua, sol::environment environment, sol::table ctx)
{
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, ctx](sol::object, const std::string &key) -> sol::object {
		const char *field = GetLuaContextGlobalField(key);
		if (field)
		{
			return ctx[field];
		}
		return lua.globals()[key];
	};
	environment[sol::metatable_key] = metatable;
}

} // namespace lua_scripting

#endif // WITH_LUA_SCRIPTING

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
