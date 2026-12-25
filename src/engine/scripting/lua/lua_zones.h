#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_ZONES_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_ZONES_H_

// Зоны и подземелья из Lua: поля и методы mud.zone(vnum) (copyFrom, entrance, chars, recalc,
// deleteDungeon), mud.createDungeon, mud.canLoadObj. Аналог DG %world.isdungeon%,
// %world.createdungeon% и т. п., но на функциях движка, без кода DG.

#include "engine/scripting/lua/lua_internal.h"

#if defined(WITH_LUAJIT_PROTOTYPE)

namespace lua_scripting {

void AddZoneDungeonMembers(sol::state &lua, LuaRuntimeContext runtime, sol::table &zone, ZoneVnum zone_vnum);
sol::object LuaCreateDungeon(sol::state &lua, LuaRuntimeContext runtime, const sol::object &zones);
bool LuaCanLoadObj(LuaRuntimeContext runtime, const sol::object &vnum);

} // namespace lua_scripting

#endif // WITH_LUAJIT_PROTOTYPE

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_ZONES_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
