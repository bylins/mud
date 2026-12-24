/**
\file do_luaspells.h - a part of the Bylins engine.
\authors Created by Sventovit.
\date 24.07.2026.
\brief Admin command listing manual-cast spell handlers (Lua-backed vs C++-only).
\detail Detail description.
*/

#ifndef BYLINS_SRC_ENGINE_UI_CMD_GOD_DO_LUASPELLS_H_
#define BYLINS_SRC_ENGINE_UI_CMD_GOD_DO_LUASPELLS_H_

class CharData;

void DoLuaSpells(CharData *ch, char *argument, int cmd, int subcmd);

#endif // BYLINS_SRC_ENGINE_UI_CMD_GOD_DO_LUASPELLS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
