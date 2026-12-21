#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_CHAR_AFFECTS_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_CHAR_AFFECTS_H_

// Аффекты персонажа из Lua: ch:addAffect, removeAffect, removeApply, affectedBy, affectModifier,
// dispel. Аналог DG dgaffect, %ch.affectedby%, %ch.dispel%, но на функциях движка, без кода DG.

#include "engine/scripting/lua/lua_internal.h"

#if defined(WITH_LUAJIT_PROTOTYPE)

#include "gameplay/affects/affect_contants.h"

#include <string>

namespace lua_scripting {

// Имя аффекта: id (kBlind) или русское короткое имя из affects.xml («мантия теней»,
// «мантия.теней»).
bool ResolveLuaAffectName(const std::string &name, EAffect &out);
// Имя апплая: id (kStr) или русское имя («сила», «макс.жизнь»). kNone апплаем не считается.
bool ResolveLuaApplyName(const std::string &name, EApply &out);

bool CharAddAffect(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &spec);
bool CharRemoveAffect(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &name);
bool CharRemoveApply(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &name);
sol::object CharAffectedBy(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle,
	const sol::object &name);
sol::object CharAffectModifier(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle,
	const sol::object &affect, const sol::object &apply);
bool CharDispel(const LuaEntityHandle &handle);

} // namespace lua_scripting

#endif // WITH_LUAJIT_PROTOTYPE

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_CHAR_AFFECTS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
