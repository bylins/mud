#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_EDIT_SESSION_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_EDIT_SESSION_H_

#include <cstdint>
#include <string>

namespace lua_scripting {

// Per-descriptor state for the in-game Lua manual-cast handler editor (do_luaspelledit).
struct LuaSpellEditSession {
	enum class Mode {
		kMenu,
		kEditing,
		kConfirmQuit,
	};

	std::string handler_name;
	std::string buffer;
	bool creating_new = false;
	// Opened from <name>.lua.off. Display only: where a save goes is decided by what is on disk
	// at save time, since another god may switch the handler on or off meanwhile.
	bool disabled = false;
	// Opened as "luaspelledit <name> off": the save always goes to <name>.lua.off, even with a
	// live <name>.lua next to it.
	bool pinned_disabled = false;
	// Non-zero while an async format request is in flight; matched against
	// LuaFormatResult::request_id by ApplyLuaSpellEditFormatResult.
	std::uint64_t lua_format_request_id = 0;
	bool format_save_on_completion = false;

	Mode mode = Mode::kMenu;
	bool dirty = false;
	std::string edit_snapshot;
};

} // namespace lua_scripting

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_EDIT_SESSION_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
