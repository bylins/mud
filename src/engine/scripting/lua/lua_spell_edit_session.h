#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_EDIT_SESSION_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_EDIT_SESSION_H_

#include <cstdint>
#include <string>

namespace lua_scripting {

// Per-descriptor state for the in-game Lua manual-cast handler editor (do_luaspelledit).
struct LuaSpellEditSession {
	std::string handler_name;
	std::string buffer;
	bool creating_new = false;
	// Non-zero while an async format-before-save request is in flight; matched against
	// LuaFormatResult::request_id by ApplyLuaSpellEditFormatResult.
	std::uint64_t lua_format_request_id = 0;
};

} // namespace lua_scripting

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_EDIT_SESSION_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
