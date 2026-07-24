#include "do_luaspelledit.h"

#include "engine/core/comm.h"
#include "engine/entities/char_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/scripting/lua/lua_script_engine.h"
#include "engine/scripting/lua/lua_spell_edit_session.h"
#include "engine/structs/structs.h"
#include "engine/ui/modify.h"
#include "gameplay/magic/magic.h"
#include "utils/utils_string.h"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>

namespace {

// issue.lua-spells-admin: default body for a brand-new handler, matching the shape every existing
// cfg/spells/lua/*.lua file already follows (chunk returns a function taking ctx).
const char kNewHandlerTemplate[] = "return function(ctx)\n\treturn true\nend\n";

// issue.lua-spells-admin: one_argument()/two_arguments() lowercase every character they copy
// (a_lcc, mud_string.cpp) -- fine for ordinary case-insensitive commands, but it would silently
// mangle a case-sensitive handler name like "SpellCreateWater" into "spellcreatewater", which
// then can never match the real file on disk. Split on whitespace ourselves instead, case intact.
struct TwoCaseSensitiveArgs {
	std::string first;
	std::string second;
};

TwoCaseSensitiveArgs SplitTwoArgumentsPreservingCase(const char *argument) {
	TwoCaseSensitiveArgs result;
	if (!argument) {
		return result;
	}
	const std::string text(argument);
	std::size_t i = 0;
	const auto skip_spaces = [&]() {
		while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) {
			++i;
		}
	};
	const auto take_word = [&]() -> std::string {
		skip_spaces();
		const auto start = i;
		while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i]))) {
			++i;
		}
		return text.substr(start, i - start);
	};
	result.first = take_word();
	result.second = take_word();
	return result;
}

void EnterLuaSpellEditSession(CharData *ch, const std::shared_ptr<lua_scripting::LuaSpellEditSession> &session) {
	DescriptorData *d = ch->desc;
	d->lua_spell_edit_session = session;
	d->writer = std::make_shared<utils::DelegatedStdStringWriter>(session->buffer);
	d->max_str = kMaxStringLength;
	d->mail_to = 0;
	d->backstr = nullptr;
	d->state = EConState::kLuaSpellEdit;

	SendMsgToChar(fmt::format(
			"Редактирование Lua-обработчика '{}' ({}).\r\n"
			"/s -- скомпилировать и сохранить (обработчик применяется немедленно), /a -- отменить,\r\n"
			"/l -- показать буфер, /c -- очистить буфер, /h -- справка по редактору.\r\n",
			session->handler_name, session->creating_new ? "новый файл" : "существующий файл"), ch);
	if (!session->buffer.empty()) {
		SendMsgToChar(fmt::format("&SТекущий текст:&s\r\n{}", session->buffer), ch);
	}
}

} // namespace

void DoLuaSpellEdit(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/) {
	if (!ch->desc) {
		return;
	}

	const auto args = SplitTwoArgumentsPreservingCase(argument);

	if (args.first.empty()) {
		if (ch->desc->lua_spell_edit_session) {
			EnterLuaSpellEditSession(ch, ch->desc->lua_spell_edit_session);
			return;
		}
		SendMsgToChar(
				"Синтаксис: luaspelledit <ИмяОбработчика> -- редактировать существующий Lua-обработчик\r\n"
				"           luaspelledit new <ИмяОбработчика> -- создать новый\r\n", ch);
		return;
	}

	const bool creating_new = !str_cmp(args.first, "new");
	std::string handler_name = creating_new ? args.second : args.first;
	if (creating_new && args.second.empty()) {
		SendMsgToChar("Синтаксис: luaspelledit new <ИмяОбработчика>\r\n", ch);
		return;
	}

	if (!lua_scripting::LuaScriptEngine::IsValidSpellHandlerName(handler_name)) {
		SendMsgToChar("Некорректное имя обработчика: допустимы только латинские буквы, цифры и '_',"
				" имя должно начинаться с буквы или '_'.\r\n", ch);
		return;
	}

	if (ch->desc->lua_spell_edit_session) {
		if (ch->desc->lua_spell_edit_session->handler_name == handler_name) {
			// issue.lua-spells-admin: same handler as the pending (e.g. failed-save) session --
			// resume it as-is instead of falling through and re-reading the file/template below,
			// which would silently discard whatever hasn't been saved yet.
			EnterLuaSpellEditSession(ch, ch->desc->lua_spell_edit_session);
			return;
		}
		SendMsgToChar(fmt::format(
				"У вас уже есть незавершённая правка обработчика '{}' -- она будет отброшена.\r\n",
				ch->desc->lua_spell_edit_session->handler_name), ch);
		ch->desc->lua_spell_edit_session.reset();
	}

	const auto path = lua_scripting::LuaScriptEngine::SpellHandlerDirectory()
			/ (handler_name + ".lua");
	std::error_code exists_error;
	const bool exists = std::filesystem::exists(path, exists_error);

	auto session = std::make_shared<lua_scripting::LuaSpellEditSession>();
	session->handler_name = handler_name;

	if (exists) {
		if (creating_new) {
			SendMsgToChar(fmt::format(
					"Файл '{}' уже существует -- используйте 'luaspelledit {}' для редактирования.\r\n",
					path.string(), handler_name), ch);
			return;
		}
		std::string read_error;
		auto source = lua_scripting::LuaScriptEngine::ReadSpellHandlerSource(handler_name, read_error);
		if (!source) {
			SendMsgToChar(fmt::format("Не удалось прочитать '{}': {}\r\n", path.string(), read_error), ch);
			return;
		}
		session->buffer = std::move(*source);
		session->creating_new = false;
	} else {
		if (!creating_new) {
			SendMsgToChar(fmt::format(
					"Lua-файла для обработчика '{}' не существует. Если хотите создать его,"
					" наберите 'luaspelledit new {}'.\r\n", handler_name, handler_name), ch);
			return;
		}
		const auto known_handlers = ManualHandlerNames();
		if (std::find(known_handlers.begin(), known_handlers.end(), handler_name) == known_handlers.end()) {
			SendMsgToChar(fmt::format(
					"Обработчик '{}' не упомянут ни в одном <manual_cast> и не зарегистрирован в C++"
					" -- проверьте написание, либо сперва укажите его в spells.xml.\r\n", handler_name), ch);
			return;
		}
		session->buffer = kNewHandlerTemplate;
		session->creating_new = true;
	}

	EnterLuaSpellEditSession(ch, session);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
