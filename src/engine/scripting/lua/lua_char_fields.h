#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_CHAR_FIELDS_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_CHAR_FIELDS_H_

// Поля персонажа для чтения (характеристики, клан, реморты...), инвентарь и умения
// (skillAdd, spellTemp, spellType, spellCount). Аналог DG %actor.str%, %actor.objs%,
// mskilladd и т. п., но на функциях движка, без кода DG.

#include "engine/scripting/lua/lua_internal.h"

#if defined(WITH_LUAJIT_PROTOTYPE)

#include <optional>
#include <string>

namespace lua_scripting {

// Поле или метод Char с этим именем, если его обслуживает этот модуль; иначе nullopt.
std::optional<sol::object> CharFieldsMember(sol::state &lua, LuaRuntimeContext runtime,
	const LuaEntityHandle &handle, const std::string &key);

} // namespace lua_scripting

#endif // WITH_LUAJIT_PROTOTYPE

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_CHAR_FIELDS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
