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

// Called from string_add's EConState::kLuaSpellEdit dispatch (modify.cpp) on editor exit; returns
// to the menu, does not save. terminator: 1 = keep this pass's edits ('/s'), else = discard ('/a').
void FinishLuaSpellEditSession(DescriptorData *d, int terminator);

// The Lua formatter's result queue is a single shared SPSC queue: dg_olc.cpp's trigedit poller
// is its one and only consumer, and calls this as a fallback for results it doesn't recognize.
// Returns true if the result belonged to a pending luaspelledit save.
bool ApplyLuaSpellEditFormatResult(const lua_scripting::LuaFormatResult &result);

#endif // BYLINS_SRC_ENGINE_UI_CMD_GOD_DO_LUASPELLEDIT_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
