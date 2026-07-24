#include "do_luaspells.h"

#include "engine/entities/char_data.h"
#include "engine/scripting/lua/lua_script_engine.h"
#include "engine/ui/modify.h"
#include "gameplay/magic/magic.h"
#include "gameplay/magic/spells_constants.h"
#include "gameplay/magic/spells_info.h"
#include "engine/db/global_objects.h"

#include <fmt/format.h>

#include <algorithm>
#include <set>
#include <unordered_map>
#include <vector>

namespace {

// issue.lua-spells-admin: which spell(s) currently carry <manual_cast handler="name">,
// keyed by the logical handler name -- independent of whether it resolves to Lua or C++.
std::unordered_map<std::string, std::vector<ESpell>> BuildHandlerToSpellsIndex() {
	std::unordered_map<std::string, std::vector<ESpell>> index;
	for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
		for (const auto &action : MUD::Spell(spell_id).actions.list()) {
			const auto &handler = action.GetManualHandler();
			if (!handler.empty()) {
				index[handler].push_back(spell_id);
			}
		}
	}
	return index;
}

std::string JoinSpellNames(const std::vector<ESpell> &spells) {
	if (spells.empty()) {
		return "не используется ни одним заклинанием";
	}
	std::string out;
	for (std::size_t i = 0; i < spells.size(); ++i) {
		if (i > 0) {
			out += ", ";
		}
		out += NAME_BY_ITEM<ESpell>(spells[i]);
	}
	return out;
}

} // namespace

void DoLuaSpells(CharData *ch, char * /*argument*/, int /*cmd*/, int /*subcmd*/) {
	auto lua_names = lua_scripting::LuaScriptEngine::SpellHandlerNames();
	auto cpp_names = CppManualHandlerNames();
	std::sort(lua_names.begin(), lua_names.end());
	std::sort(cpp_names.begin(), cpp_names.end());
	const std::set<std::string> lua_set(lua_names.begin(), lua_names.end());
	const std::set<std::string> cpp_set(cpp_names.begin(), cpp_names.end());
	const auto handler_to_spells = BuildHandlerToSpellsIndex();
	const auto lua_directory = lua_scripting::LuaScriptEngine::SpellHandlerDirectory();

	auto out = fmt::memory_buffer();

#if defined(WITH_LUAJIT_PROTOTYPE)
	fmt::format_to(std::back_inserter(out), "Lua manual-cast обработчики ({}):\r\n", lua_directory.string());
#else
	fmt::format_to(std::back_inserter(out),
			"Сборка без LuaJIT (WITH_LUAJIT_PROTOTYPE не определён) -- работают только C++ fallback'и.\r\n");
#endif

	if (lua_names.empty()) {
		fmt::format_to(std::back_inserter(out), "  (нет загруженных Lua-обработчиков)\r\n");
	} else {
		int index = 0;
		for (const auto &name : lua_names) {
			const auto path = lua_directory / (name + ".lua");
			fmt::format_to(std::back_inserter(out), "{:3}. {:<24} {}\r\n", ++index, name, path.string());
			fmt::format_to(std::back_inserter(out), "     fallback на C++: {}; заклинания: {}\r\n",
					cpp_set.contains(name) ? "есть" : "нет",
					JoinSpellNames(handler_to_spells.contains(name) ? handler_to_spells.at(name) : std::vector<ESpell>{}));
		}
	}

	std::vector<std::string> cpp_only;
	for (const auto &name : cpp_names) {
		if (!lua_set.contains(name)) {
			cpp_only.push_back(name);
		}
	}
	fmt::format_to(std::back_inserter(out), "\r\nОбработчики только на C++ (ещё не перенесены на Lua):\r\n");
	if (cpp_only.empty()) {
		fmt::format_to(std::back_inserter(out), "  (нет -- все C++ обработчики имеют Lua-версию)\r\n");
	} else {
		int index = 0;
		for (const auto &name : cpp_only) {
			fmt::format_to(std::back_inserter(out), "{:3}. {:<24} заклинания: {}\r\n", ++index, name,
					JoinSpellNames(handler_to_spells.contains(name) ? handler_to_spells.at(name) : std::vector<ESpell>{}));
		}
	}

	fmt::format_to(std::back_inserter(out), "\r\nИтого: {} на Lua, {} только на C++.\r\n",
			lua_names.size(), cpp_only.size());

	page_string(ch->desc, to_string(out));
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
