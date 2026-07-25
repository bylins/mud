#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_EDIT_SESSION_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_EDIT_SESSION_H_

#include <cstdint>
#include <string>

namespace lua_scripting {

// issue.lua-spells-admin: per-descriptor state for the in-game Lua manual-cast handler editor
// (do_luaspelledit / EConState::kLuaSpellEdit). Unlike classic OLC (struct olc_data) or Vedun
// (vedun::Session), a Lua spell handler is a single global file keyed by its logical handler name,
// not a zone/vnum-locked entity, so this session carries only what that save path needs.
struct LuaSpellEditSession {
	std::string handler_name;
	std::string buffer;
	bool creating_new = false;
	// issue.lua-spells-autoformat: non-zero while an async EmmyLua format-before-save request
	// (queued via lua_scripting::QueueLuaFormat) is in flight; matched against
	// LuaFormatResult::request_id by ProcessLuaSpellEditFormatterResults. 0 means no pending format.
	std::uint64_t lua_format_request_id = 0;
};

} // namespace lua_scripting

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_EDIT_SESSION_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
