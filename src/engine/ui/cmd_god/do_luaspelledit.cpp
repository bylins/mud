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

using lua_scripting::LuaSpellEditSession;

// The file is the handler's body, with the cast's context in `ctx`; running to its end is success.
const char kNewHandlerTemplate[] = "-- Тело обработчика: контекст применения в ctx, см. cfg/spells/lua/README.md\n";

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

void LuaSpellEditDispMenu(DescriptorData *d) {
	auto session = d->lua_spell_edit_session;
	if (!session) {
		return;
	}
	session->mode = LuaSpellEditSession::Mode::kMenu;
	iosystem::write_to_output(fmt::format(
			"Редактирование Lua-обработчика '{}' ({}{}).\r\n"
			"&g1)&n показать текущий текст\r\n"
			"&g2)&n проверить синтаксис и отформатировать\r\n"
			"&g3)&n редактировать\r\n"
			"&gQ)&n выйти\r\n"
			"Выберите действие : ",
			session->handler_name,
			session->creating_new ? "новый файл"
					: (session->disabled ? "выключен, сохранение его не включит" : "существующий файл"),
			session->dirty ? ", есть несохранённые изменения" : "").c_str(), d);
}

void EnterLuaSpellEditSession(DescriptorData *d, const std::shared_ptr<LuaSpellEditSession> &session) {
	session->mode = LuaSpellEditSession::Mode::kEditing;
	session->edit_snapshot = session->buffer;
	d->writer = std::make_shared<utils::DelegatedStdStringWriter>(session->buffer);
	d->max_str = kMaxStringLength;
	d->mail_to = 0;
	d->backstr = nullptr;

	iosystem::write_to_output(fmt::format(
			"Редактирование Lua-обработчика '{}'.\r\n"
			"/s -- закончить ввод и вернуться в меню, /a -- отменить правки этого захода"
			" (текст останется таким, каким был до входа в редактор),\r\n"
			"/l -- показать буфер, /c -- очистить буфер, /h -- справка по редактору.\r\n",
			session->handler_name).c_str(), d);
	if (!session->buffer.empty()) {
		iosystem::write_to_output(fmt::format("&SТекущий текст:&s\r\n{}", session->buffer).c_str(), d);
	}
}

// The actual compile+write+registry-reload step. On failure the session is kept alive and the
// menu redrawn so the admin can fix the buffer and retry.
void CommitLuaSpellEditSave(DescriptorData *d, const std::shared_ptr<LuaSpellEditSession> &session) {
	using lua_scripting::LuaScriptEngine;
	const auto &directory = LuaScriptEngine::SpellHandlerDirectory();
	std::error_code fs_error;
	const bool save_disabled = session->pinned_disabled
			|| (!std::filesystem::exists(LuaScriptEngine::SpellHandlerPath(directory, session->handler_name, false), fs_error)
				&& std::filesystem::exists(LuaScriptEngine::SpellHandlerPath(directory, session->handler_name, true), fs_error));
	const auto save_result = save_disabled
			? spells::SaveDisabledLuaSpellHandler(session->handler_name, session->buffer, directory)
			: spells::SaveAndReloadLuaSpellHandler(session->handler_name, session->buffer, directory);
	if (save_result.success) {
		if (save_disabled) {
			iosystem::write_to_output(fmt::format(
					"Обработчик '{}' сохранен, но остается выключенным. Включить: luaspells on {}\r\n",
					session->handler_name, session->handler_name).c_str(), d);
		} else {
			iosystem::write_to_output(fmt::format(
					"Обработчик '{}' сохранён и применён немедленно.\r\n",
					session->handler_name).c_str(), d);
		}
		d->lua_spell_edit_session.reset();
		d->state = EConState::kPlaying;
	} else {
		iosystem::write_to_output(fmt::format(
				"Ошибка сохранения обработчика '{}': {}\r\n"
				"Текст остался в буфере правки -- поправьте его и повторите выход.\r\n",
				session->handler_name, save_result.error).c_str(), d);
		session->mode = LuaSpellEditSession::Mode::kMenu;
		LuaSpellEditDispMenu(d);
	}
}

bool LuaSpellEditQueueFormat(DescriptorData *d, const std::shared_ptr<LuaSpellEditSession> &session,
		bool save_on_completion) {
	if (!lua_scripting::LuaFormatterAvailable()) {
		if (save_on_completion) {
			CommitLuaSpellEditSave(d, session);
			return false;
		}
		const auto validation = lua_scripting::LuaScriptEngine::ValidateSpellHandlerSource(
				session->handler_name, session->buffer);
		if (validation.success) {
			iosystem::write_to_output(
					"Синтаксис в порядке (автоформатирование в этой сборке недоступно).\r\n", d);
		} else {
			iosystem::write_to_output(fmt::format("Ошибка синтаксиса: {}\r\n", validation.error).c_str(), d);
		}
		LuaSpellEditDispMenu(d);
		return false;
	}

	const auto request_id = lua_scripting::QueueLuaFormat(session->buffer);
	if (request_id == 0) {
		iosystem::write_to_output("Очередь форматтера Lua переполнена, попробуйте позже.\r\n", d);
		if (save_on_completion) {
			CommitLuaSpellEditSave(d, session);
		} else {
			LuaSpellEditDispMenu(d);
		}
		return false;
	}

	session->lua_format_request_id = request_id;
	session->format_save_on_completion = save_on_completion;
	iosystem::write_to_output(save_on_completion
			? "Проверка и форматирование Lua-текста перед сохранением запущены. Дождитесь результата.\r\n"
			: "Проверка и форматирование Lua-текста запущены. Дождитесь результата.\r\n", d);
	return true;
}

} // namespace

void DoLuaSpellEdit(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/) {
	if (!ch->desc) {
		return;
	}

	// Re-attaching to a session whose format is still in flight would risk a dangling d->writer
	// once that request completes and frees the session -- block until it settles.
	if (ch->desc->lua_spell_edit_session && ch->desc->lua_spell_edit_session->lua_format_request_id != 0) {
		SendMsgToChar(fmt::format(
				"Дождитесь завершения проверки/форматирования обработчика '{}'.\r\n",
				ch->desc->lua_spell_edit_session->handler_name), ch);
		return;
	}

	const auto args = SplitTwoArgumentsPreservingCase(argument);

	if (args.first.empty()) {
		if (ch->desc->lua_spell_edit_session) {
			ch->desc->state = EConState::kLuaSpellEdit;
			LuaSpellEditDispMenu(ch->desc);
			return;
		}
		SendMsgToChar(
				"Синтаксис: luaspelledit <ИмяОбработчика> -- редактировать существующий Lua-обработчик\r\n"
				"           luaspelledit <ИмяОбработчика> off -- редактировать его выключенную копию\r\n"
				"           luaspelledit new <ИмяОбработчика> -- создать новый\r\n", ch);
		return;
	}

	const bool creating_new = !str_cmp(args.first, "new");
	std::string handler_name = creating_new ? args.second : args.first;
	if (creating_new && args.second.empty()) {
		SendMsgToChar("Синтаксис: luaspelledit new <ИмяОбработчика>\r\n", ch);
		return;
	}
	// "<name> off" opens <name>.lua.off even when a live <name>.lua is there too.
	const bool pin_disabled = !creating_new && (args.second == "off" || args.second == "выкл");
	if (!creating_new && !args.second.empty() && !pin_disabled) {
		SendMsgToChar("Синтаксис: luaspelledit <ИмяОбработчика> [off]\r\n", ch);
		return;
	}

	if (!lua_scripting::LuaScriptEngine::IsValidSpellHandlerName(handler_name)) {
		SendMsgToChar("Некорректное имя обработчика: допустимы только латинские буквы, цифры и '_',"
				" имя должно начинаться с буквы или '_'.\r\n", ch);
		return;
	}

	if (ch->desc->lua_spell_edit_session) {
		if (ch->desc->lua_spell_edit_session->handler_name == handler_name
				&& ch->desc->lua_spell_edit_session->pinned_disabled == pin_disabled) {
			// Resume the pending session instead of re-reading the file, or unsaved edits are lost.
			ch->desc->state = EConState::kLuaSpellEdit;
			LuaSpellEditDispMenu(ch->desc);
			return;
		}
		SendMsgToChar(fmt::format(
				"У вас уже есть незавершённая правка обработчика '{}' -- она будет отброшена.\r\n",
				ch->desc->lua_spell_edit_session->handler_name), ch);
		ch->desc->lua_spell_edit_session.reset();
	}

	const auto &directory = lua_scripting::LuaScriptEngine::SpellHandlerDirectory();
	const auto path = lua_scripting::LuaScriptEngine::SpellHandlerPath(directory, handler_name, false);
	std::error_code exists_error;
	const bool exists = std::filesystem::exists(path, exists_error);
	const bool off_exists = std::filesystem::exists(
			lua_scripting::LuaScriptEngine::SpellHandlerPath(directory, handler_name, true), exists_error);
	if (pin_disabled && !off_exists) {
		SendMsgToChar(fmt::format("Выключенной копии обработчика '{}' нет.\r\n", handler_name), ch);
		return;
	}
	const bool disabled_exists = pin_disabled || (!exists && off_exists);

	auto session = std::make_shared<LuaSpellEditSession>();
	session->handler_name = handler_name;

	if (disabled_exists) {
		if (creating_new) {
			SendMsgToChar(fmt::format(
					"Обработчик '{}' выключен. Править: luaspelledit {}, включить: luaspells on {}\r\n",
					handler_name, handler_name, handler_name), ch);
			return;
		}
		std::string read_error;
		auto source = lua_scripting::LuaScriptEngine::ReadSpellHandlerSource(handler_name, read_error, true);
		if (!source) {
			SendMsgToChar(fmt::format("Не удалось прочитать выключенный обработчик '{}': {}\r\n",
					handler_name, read_error), ch);
			return;
		}
		session->buffer = std::move(*source);
		session->creating_new = false;
		session->disabled = true;
		session->pinned_disabled = pin_disabled;
	} else if (exists) {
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

	session->dirty = session->creating_new;
	ch->desc->lua_spell_edit_session = session;
	ch->desc->state = EConState::kLuaSpellEdit;
	LuaSpellEditDispMenu(ch->desc);
}

void LuaSpellEditParse(DescriptorData *d, char *argument) {
	auto session = d->lua_spell_edit_session;
	if (!session) {
		d->state = EConState::kPlaying;
		return;
	}

	// A format request is in flight; letting '3' or another '2'/'y' through here would race
	// ApplyLuaSpellEditFormatResult (overwrite 'buffer' out from under an edit, or replace
	// lua_format_request_id and orphan the pending result).
	if (session->lua_format_request_id != 0) {
		iosystem::write_to_output("Дождитесь завершения проверки/форматирования.\r\n", d);
		return;
	}

	using Mode = LuaSpellEditSession::Mode;

	if (session->mode == Mode::kConfirmQuit) {
		switch (tolower(static_cast<unsigned char>(*argument))) {
			case 'y':
				LuaSpellEditQueueFormat(d, session, /*save_on_completion=*/true);
				return;
			case 'n':
				iosystem::write_to_output("Изменения отброшены, редактирование прекращено.\r\n", d);
				d->lua_spell_edit_session.reset();
				d->state = EConState::kPlaying;
				return;
			case 'a':
				LuaSpellEditDispMenu(d);
				return;
			default:
				iosystem::write_to_output("Сохранить изменения перед выходом? (y/n/a) : ", d);
				return;
		}
	}

	switch (tolower(static_cast<unsigned char>(*argument))) {
		case '1':
			if (session->buffer.empty()) {
				iosystem::write_to_output("Буфер пуст.\r\n", d);
			} else {
				iosystem::write_to_output(fmt::format("&SТекущий текст:&s\r\n{}", session->buffer).c_str(), d);
			}
			LuaSpellEditDispMenu(d);
			return;

		case '2':
			LuaSpellEditQueueFormat(d, session, /*save_on_completion=*/false);
			return;

		case '3':
			EnterLuaSpellEditSession(d, session);
			return;

		case 'q':
			if (session->dirty) {
				session->mode = Mode::kConfirmQuit;
				iosystem::write_to_output(
						"Есть несохранённые изменения. Сохранить перед выходом? (y/n/a) : ", d);
			} else {
				iosystem::write_to_output("Редактирование Lua-обработчика завершено.\r\n", d);
				d->lua_spell_edit_session.reset();
				d->state = EConState::kPlaying;
			}
			return;

		default:
			LuaSpellEditDispMenu(d);
			return;
	}
}

void FinishLuaSpellEditSession(DescriptorData *d, int terminator) {
	auto session = d->lua_spell_edit_session;
	if (!session) {
		d->state = EConState::kPlaying;
		return;
	}

	if (terminator == 1) {
		if (session->buffer != session->edit_snapshot) {
			session->dirty = true;
		}
	} else {
		session->buffer = session->edit_snapshot;
		iosystem::write_to_output("Правки отменены.\r\n", d);
	}
	session->edit_snapshot.clear();
	LuaSpellEditDispMenu(d);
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
	const bool save_on_completion = session->format_save_on_completion;
	session->format_save_on_completion = false;

	if (result.success) {
		if (session->buffer != result.formatted) {
			session->buffer = result.formatted;
			session->dirty = true;
		}
		iosystem::write_to_output("Lua-текст отформатирован.\r\n", d);
	} else {
		iosystem::write_to_output(fmt::format("Ошибка форматирования: {}\r\n", result.error).c_str(), d);
	}

	if (save_on_completion) {
		if (!result.success) {
			iosystem::write_to_output(
					"Сохранение отменено из-за ошибки форматирования -- исправьте текст и повторите.\r\n", d);
			session->mode = LuaSpellEditSession::Mode::kMenu;
			LuaSpellEditDispMenu(d);
			return true;
		}
		CommitLuaSpellEditSave(d, session);
		return true;
	}

	LuaSpellEditDispMenu(d);
	return true;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
