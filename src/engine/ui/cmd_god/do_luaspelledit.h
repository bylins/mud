/**
\file do_luaspelledit.h - a part of the Bylins engine.
\authors Created by Sventovit.
\date 24.07.2026.
\brief In-game editor for a manual-cast spell handler's Lua source (issue.lua-spells-admin).
\detail Detail description.
*/

#ifndef BYLINS_SRC_ENGINE_UI_CMD_GOD_DO_LUASPELLEDIT_H_
#define BYLINS_SRC_ENGINE_UI_CMD_GOD_DO_LUASPELLEDIT_H_

#include "engine/scripting/lua/lua_formatter.h"

class CharData;
class DescriptorData;

void DoLuaSpellEdit(CharData *ch, char *argument, int cmd, int subcmd);

// issue.lua-spells-autoformat: called from string_add's EConState::kLuaSpellEdit dispatch
// (modify.cpp) when the player exits the editor. terminator: 1 = save ('/s'), anything else =
// abort ('/a'). On save, queues an async EmmyLua format-before-save (lua_scripting::QueueLuaFormat)
// when the formatter is available, falling back to an immediate unformatted save otherwise;
// ApplyLuaSpellEditFormatResult finishes the save once the format result arrives.
void FinishLuaSpellEditSession(DescriptorData *d, int terminator);

// issue.lua-spells-autoformat (review fix): the Lua formatter's result queue is a single shared
// SPSC queue (lua_formatter.cpp), not a per-feature one -- dg_olc.cpp's trigedit poller
// (ProcessLuaFormatterResults, already registered as a heartbeat pulse step) is the queue's one
// and only consumer. For every result it pops that doesn't match a pending trigedit session, it
// calls this function as a fallback. Returns true if the result belonged to (and was applied to)
// a pending luaspelledit save; false if no session matched (e.g. the descriptor disconnected or
// switched to a different edit while the format was in flight), so the caller can discard it.
bool ApplyLuaSpellEditFormatResult(const lua_scripting::LuaFormatResult &result);

#endif // BYLINS_SRC_ENGINE_UI_CMD_GOD_DO_LUASPELLEDIT_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
