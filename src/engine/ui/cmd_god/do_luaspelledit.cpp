#include "do_luaspelledit.h"

#include "engine/core/comm.h"
#include "engine/core/iosystem.h"
#include "engine/entities/char_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/scripting/lua/lua_formatter.h"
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

const char kNewHandlerTemplate[] = "return function(ctx)\n\treturn true\nend\n";

// one_argument()/two_arguments() lowercase everything they copy, which would mangle a
// case-sensitive handler name like "SpellCreateWater" -- split on whitespace ourselves instead.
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
			"/s -- проверить, отформатировать (если форматтер доступен) и сохранить"
			" (обработчик применяется, как только сохранение завершится), /a -- отменить,\r\n"
			"/l -- показать буфер, /c -- очистить буфер, /h -- справка по редактору.\r\n",
			session->handler_name, session->creating_new ? "новый файл" : "существующий файл"), ch);
	if (!session->buffer.empty()) {
		SendMsgToChar(fmt::format("&SТекущий текст:&s\r\n{}", session->buffer), ch);
	}
}

// The actual compile+write+registry-reload step. On failure the session is kept alive so
// 'luaspelledit' with no arguments resumes the same edit.
void CommitLuaSpellEditSave(DescriptorData *d, const std::shared_ptr<lua_scripting::LuaSpellEditSession> &session) {
	const auto save_result = spells::SaveAndReloadLuaSpellHandler(session->handler_name, session->buffer);
	if (save_result.success) {
		iosystem::write_to_output(fmt::format(
				"Обработчик '{}' сохранён и применён немедленно.\r\n",
				session->handler_name).c_str(), d);
		d->lua_spell_edit_session.reset();
	} else {
		iosystem::write_to_output(fmt::format(
				"Ошибка сохранения обработчика '{}': {}\r\n"
				"Текст сохранён в буфере правки -- наберите 'luaspelledit' без аргументов,"
				" чтобы продолжить редактирование.\r\n",
				session->handler_name, save_result.error).c_str(), d);
	}
}

} // namespace

void DoLuaSpellEdit(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/) {
	if (!ch->desc) {
		return;
	}

	// Re-attaching d->writer to a session whose format+save is still in flight would risk a
	// dangling d->writer once that save completes and frees the session -- block until it settles.
	if (ch->desc->lua_spell_edit_session && ch->desc->lua_spell_edit_session->lua_format_request_id != 0) {
		SendMsgToChar(fmt::format(
				"Дождитесь завершения проверки/форматирования и сохранения обработчика '{}'.\r\n",
				ch->desc->lua_spell_edit_session->handler_name), ch);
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
			// Resume the pending session instead of re-reading the file, or unsaved edits are lost.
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

void FinishLuaSpellEditSession(DescriptorData *d, int terminator) {
	auto session = d->lua_spell_edit_session;
	d->state = EConState::kPlaying;

	if (terminator != 1 || !session) {
		iosystem::write_to_output("Редактирование Lua-обработчика отменено.\r\n", d);
		d->lua_spell_edit_session.reset();
		return;
	}

	if (!lua_scripting::LuaFormatterAvailable()) {
		CommitLuaSpellEditSave(d, session);
		return;
	}

	const auto request_id = lua_scripting::QueueLuaFormat(session->buffer);
	if (request_id == 0) {
		iosystem::write_to_output(
				"Очередь форматтера Lua переполнена, сохраняю без форматирования.\r\n", d);
		CommitLuaSpellEditSave(d, session);
		return;
	}

	// session stays on d->lua_spell_edit_session; ApplyLuaSpellEditFormatResult matches it later
	// by request_id and finishes the save once the result arrives.
	session->lua_format_request_id = request_id;
	iosystem::write_to_output(
			"Проверка и форматирование Lua-скрипта перед сохранением запущены. Дождитесь результата.\r\n", d);
}

bool ApplyLuaSpellEditFormatResult(const lua_scripting::LuaFormatResult &result) {
	// The Lua formatter's result queue is a single shared SPSC queue with exactly one consumer
	// (dg_olc.cpp's trigedit poller, which calls this as its fallback) -- must not call
	// TryPopLuaFormatResult itself, or a second poller would race it for the same queue.
	DescriptorData *d = descriptor_list;
	while (d && (!d->lua_spell_edit_session
			|| d->lua_spell_edit_session->lua_format_request_id != result.request_id)) {
		d = d->next;
	}
	if (!d) {
		return false;
	}

	auto session = d->lua_spell_edit_session;
	session->lua_format_request_id = 0;
	if (result.success) {
		session->buffer = result.formatted;
		iosystem::write_to_output("Lua-скрипт отформатирован.\r\n", d);
	} else {
		iosystem::write_to_output(fmt::format(
				"Ошибка форматирования: {}\r\nСохраняю исходный текст без форматирования.\r\n",
				result.error).c_str(), d);
	}
	CommitLuaSpellEditSave(d, session);
	return true;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
