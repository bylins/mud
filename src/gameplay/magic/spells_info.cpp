#include "spells_info.h"

#include "engine/olc/vedun/enum_registry.h"
#include "engine/scripting/lua/lua_script_engine.h"
#include "engine/ui/color.h"
#include "gameplay/magic/magic.h"
#include "gameplay/mechanics/minions.h"
#include "utils/utils_string.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/abilities/feats.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>

#include <fmt/format.h>

#include <algorithm>
#include <string_view>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

/*
 * Эта структура и все с ней связанное - часть нерабочей, но недовырезанной системы то ли создания свитков,
 * посохов и так далее, то ли их применения. Сейчас на нее завязано применение рун. По уму, после переписывания
 * системы рун надо или вырезать остатки, или наоборот - довести до рабочего состояния и подключить.
 */
std::map<ESpell, SpellCreate> spell_create;

namespace {

bool ValidateManualHandlerNode(parser_wrapper::DataNode node,
		const std::set<std::string> &known_handlers,
		std::string spell_id,
		std::string &error) {
	if (std::string_view(node.GetName()) == "spell") {
		spell_id = node.GetValue("id");
	}
	if (std::string_view(node.GetName()) == "manual_cast") {
		const std::string handler = node.GetValue("handler");
		if (!handler.empty() && !known_handlers.contains(handler)) {
			error = "Spell " + spell_id + ": unknown <manual_cast> handler '" + handler + "'.";
			return false;
		}
	}
	for (auto &child : node.Children()) {
		if (!ValidateManualHandlerNode(child, known_handlers, spell_id, error)) {
			return false;
		}
	}
	return true;
}

bool ValidateManualHandlerNames(parser_wrapper::DataNode root,
		const std::vector<std::string> &lua_handlers,
		std::string &error) {
	std::set<std::string> known_handlers;
	const auto cpp_handlers = CppManualHandlerNames();
	known_handlers.insert(cpp_handlers.begin(), cpp_handlers.end());
	known_handlers.insert(lua_handlers.begin(), lua_handlers.end());
	return ValidateManualHandlerNode(root, known_handlers, {}, error);
}

void LogLuaRegistryLoaded(std::size_t count, const char *operation) {
#if defined(WITH_LUAJIT_PROTOTYPE)
	log("Lua manual handler registry %s: %zu handler(s) loaded from %s",
			operation, count, lua_scripting::LuaScriptEngine::SpellHandlerDirectory().string().c_str());
#else
	(void)count;
	(void)operation;
#endif
}

// .new+rename idiom, matching trigedit_save_to_disk/CfgManager::Save: never edit the live file
// in place, so a crash mid-write can't corrupt it.
bool WriteLuaHandlerFile(const std::filesystem::path &path, const std::string &source, std::string &error) {
	const auto tmp_path = path.string() + ".new";
	std::ofstream output(tmp_path, std::ios::binary | std::ios::trunc);
	if (!output) {
		error = "cannot open '" + tmp_path + "' for writing";
		return false;
	}
	output.write(source.data(), static_cast<std::streamsize>(source.size()));
	output.close();
	if (!output) {
		error = "failed writing '" + tmp_path + "'";
		return false;
	}
	std::error_code rename_error;
	std::filesystem::rename(tmp_path, path, rename_error);
	if (rename_error) {
		error = "failed renaming '" + tmp_path + "' to '" + path.string() + "': " + rename_error.message();
		return false;
	}
#if !defined(_WIN32)
	if (chmod(path.c_str(), S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP) < 0) {
		err_log("Cannot chmod Lua manual handler file '%s'.", path.string().c_str());
	}
#endif
	return true;
}

// Confirms every currently loaded spell's <manual_cast handler> still resolves against
// (Lua names) union (C++ names), checking the already-loaded MUD::Spells() rather than
// re-parsing spells.xml.
bool ManualHandlerReferencesAreCovered(const std::vector<std::string> &lua_handler_names, std::string &error) {
	std::set<std::string> known_handlers(lua_handler_names.begin(), lua_handler_names.end());
	const auto cpp_handlers = CppManualHandlerNames();
	known_handlers.insert(cpp_handlers.begin(), cpp_handlers.end());
	for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
		for (const auto &action : MUD::Spell(spell_id).actions.list()) {
			const auto &handler = action.GetManualHandler();
			if (!handler.empty() && !known_handlers.contains(handler)) {
				error = "spell " + NAME_BY_ITEM<ESpell>(spell_id) + ": manual_cast handler '"
						+ handler + "' would become unresolved";
				return false;
			}
		}
	}
	return true;
}

// Builds the registry from `directory` and commits it only if every <manual_cast> still
// resolves; otherwise the live registry is left untouched.
bool RebuildAndCommitLuaRegistry(const std::filesystem::path &directory, const char *operation,
		std::string &error) {
	auto lua_registry = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory);
	if (!lua_registry.success) {
		error = "реестр Lua-обработчиков не собрался: " + lua_registry.error;
		return false;
	}
	std::string coverage_error;
	if (!ManualHandlerReferencesAreCovered(lua_registry.handler_names, coverage_error)) {
		error = "заклинание осталось бы без обработчика: " + coverage_error;
		return false;
	}
	const auto handler_count = lua_registry.handler_names.size();
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(lua_registry.candidate));
	LogLuaRegistryLoaded(handler_count, operation);
	// The editor's ManualHandler list is built from the live registry; refresh it with the new names.
	vedun::RegisterEditorEnums();
	return true;
}

} // namespace

namespace spells {

using ItemPtr = SpellInfoBuilder::ItemPtr;

void SpellsLoader::Load(DataNode data) {
	auto lua_registry = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(
			lua_scripting::LuaScriptEngine::SpellHandlerDirectory());
	if (!lua_registry.success) {
		err_log("Lua manual handler registry load failed: %s. C++ fallback remains active.",
				lua_registry.error.c_str());
	}
	// Without a Lua registry the names are checked against the C++ handlers alone, so a typo in
	// <manual_cast> is still logged.
	std::string handler_error;
	const std::vector<std::string> no_lua_handlers;
	if (!ValidateManualHandlerNames(data, lua_registry.success ? lua_registry.handler_names : no_lua_handlers,
			handler_error)) {
		err_log("Spell configuration validation failed: %s", handler_error.c_str());
	}
	MUD::Spells().Init(data.Children());
	if (lua_registry.success) {
		const auto handler_count = lua_registry.handler_names.size();
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(lua_registry.candidate));
		LogLuaRegistryLoaded(handler_count, "loaded");
	}
}

SpellsReloadLua PrepareLuaRegistryForSpellsReload(const std::filesystem::path &directory) {
	SpellsReloadLua result;
	auto lua_registry = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory);
	if (lua_registry.success) {
		result.rebuilt = true;
		result.handler_names = std::move(lua_registry.handler_names);
		result.candidate = std::move(lua_registry.candidate);
		return result;
	}
	mudlog(fmt::format("Lua-обработчики заклинаний не перезагружены, работают прежние: {}", lua_registry.error),
		   LGH, kLvlImmortal, SYSLOG, true);
	result.handler_names = lua_scripting::LuaScriptEngine::SpellHandlerNames();
	return result;
}

void SpellsLoader::Reload(DataNode data) {
	// A broken .lua file must not hold back a spells.xml edit: the XML reloads against the live
	// Lua registry, which stays as it is.
	auto lua = PrepareLuaRegistryForSpellsReload(lua_scripting::LuaScriptEngine::SpellHandlerDirectory());
	if (!MUD::Spells().Validate(data.Children())) {
		err_log("Reloading spells was canceled: spell XML validation failed.");
		return;
	}
	std::string handler_error;
	if (!ValidateManualHandlerNames(data, lua.handler_names, handler_error)) {
		err_log("Reloading spells was canceled: %s", handler_error.c_str());
		return;
	}

	if (!MUD::Spells().Reload(data.Children())) {
		err_log("Reloading spells was canceled: spell XML commit failed.");
		return;
	}
	if (lua.rebuilt) {
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(lua.candidate));
		LogLuaRegistryLoaded(lua.handler_names.size(), "reloaded");
	}
	feats::BuildTalentPatchIndex();
	vedun::RegisterEditorEnums();
}

// Unlike Reload() above, this never touches spells.xml -- only the one .lua file changes, and
// only the Lua registry is rebuilt+committed.
LuaHandlerSaveResult SaveAndReloadLuaSpellHandler(const std::string &name, const std::string &source,
		const std::filesystem::path &directory) {
	LuaHandlerSaveResult result;
	const auto validation = lua_scripting::LuaScriptEngine::ValidateSpellHandlerSource(name, source);
	if (!validation.success) {
		result.error = validation.error;
		return result;
	}

	const auto path = lua_scripting::LuaScriptEngine::SpellHandlerPath(directory, name, false);
	// Keep what is on disk now: if the registry does not take the new version, put it back, so
	// the file never differs from what the server runs.
	std::optional<std::string> previous;
	std::error_code fs_error;
	if (std::filesystem::exists(path, fs_error)) {
		std::ifstream input(path, std::ios::binary);
		std::string content;
		if (input.is_open()) {
			content.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
		}
		if (!input.is_open() || input.bad()) {
			result.error = "не удалось прочитать прежнюю версию '" + path.string() + "', файл не изменен";
			return result;
		}
		previous = std::move(content);
	} else if (fs_error) {
		result.error = "не удалось проверить '" + path.string() + "': " + fs_error.message();
		return result;
	}

	std::string write_error;
	if (!WriteLuaHandlerFile(path, source, write_error)) {
		result.error = write_error;
		return result;
	}

	std::string rebuild_error;
	if (!RebuildAndCommitLuaRegistry(directory, "hot-reloaded (single handler)", rebuild_error)) {
		std::string restore_error;
		if (previous) {
			WriteLuaHandlerFile(path, *previous, restore_error);
		} else {
			std::error_code remove_error;
			std::filesystem::remove(path, remove_error);
			if (remove_error) {
				restore_error = remove_error.message();
			}
		}
		if (restore_error.empty()) {
			result.error = "файл не изменен: " + rebuild_error;
		} else {
			err_log("Cannot restore Lua manual handler file '%s': %s", path.string().c_str(), restore_error.c_str());
			result.error = rebuild_error + ". Вернуть прежнюю версию '" + path.string()
					+ "' не удалось: " + restore_error;
		}
		return result;
	}
	result.success = true;
	return result;
}

LuaHandlerSaveResult SaveDisabledLuaSpellHandler(const std::string &name, const std::string &source,
		const std::filesystem::path &directory) {
	LuaHandlerSaveResult result;
	const auto validation = lua_scripting::LuaScriptEngine::ValidateSpellHandlerSource(name, source);
	if (!validation.success) {
		result.error = validation.error;
		return result;
	}
	const auto path = lua_scripting::LuaScriptEngine::SpellHandlerPath(directory, name, true);
	result.success = WriteLuaHandlerFile(path, source, result.error);
	return result;
}

LuaHandlerSaveResult SetLuaSpellHandlerEnabled(const std::string &name, bool enabled,
		const std::filesystem::path &directory) {
	using lua_scripting::LuaScriptEngine;
	LuaHandlerSaveResult result;
	if (!LuaScriptEngine::IsValidSpellHandlerName(name)) {
		result.error = "некорректное имя обработчика '" + name + "'";
		return result;
	}
	const auto live_path = LuaScriptEngine::SpellHandlerPath(directory, name, false);
	const auto disabled_path = LuaScriptEngine::SpellHandlerPath(directory, name, true);
	const auto &from = enabled ? disabled_path : live_path;
	const auto &to = enabled ? live_path : disabled_path;

	std::error_code fs_error;
	if (!std::filesystem::exists(from, fs_error)) {
		result.error = enabled
				? "выключенного обработчика '" + name + "' нет"
				: "включенного Lua-обработчика '" + name + "' нет";
		return result;
	}
	if (std::filesystem::exists(to, fs_error)) {
		result.error = "лежат обе версии, '" + live_path.string() + "' и '" + disabled_path.string()
				+ "'. Посмотреть выключенную: luaspelledit " + name + " off, удалить ее: luaspells drop " + name;
		return result;
	}
	std::filesystem::rename(from, to, fs_error);
	if (fs_error) {
		result.error = "не удалось переименовать '" + from.string() + "': " + fs_error.message();
		return result;
	}

	std::string rebuild_error;
	if (!RebuildAndCommitLuaRegistry(directory,
			enabled ? "reloaded (handler enabled)" : "reloaded (handler disabled)", rebuild_error)) {
		std::error_code undo_error;
		std::filesystem::rename(to, from, undo_error);
		if (undo_error) {
			err_log("Cannot rename Lua manual handler '%s' back to '%s': %s",
					to.string().c_str(), from.string().c_str(), undo_error.message().c_str());
		}
		result.error = rebuild_error;
		return result;
	}
	log("Lua manual handler '%s' %s.", name.c_str(), enabled ? "enabled" : "disabled");
	result.success = true;
	return result;
}

LuaHandlerSaveResult DropDisabledLuaSpellHandler(const std::string &name, const std::filesystem::path &directory) {
	using lua_scripting::LuaScriptEngine;
	LuaHandlerSaveResult result;
	if (!LuaScriptEngine::IsValidSpellHandlerName(name)) {
		result.error = "некорректное имя обработчика '" + name + "'";
		return result;
	}
	const auto live_path = LuaScriptEngine::SpellHandlerPath(directory, name, false);
	const auto disabled_path = LuaScriptEngine::SpellHandlerPath(directory, name, true);
	std::error_code fs_error;
	if (!std::filesystem::exists(disabled_path, fs_error)) {
		result.error = "выключенной копии '" + name + "' нет";
		return result;
	}
	if (!std::filesystem::exists(live_path, fs_error)) {
		result.error = "это единственная версия обработчика '" + name + "', ее не удалить. Включить: luaspells on "
				+ name;
		return result;
	}
	if (!std::filesystem::remove(disabled_path, fs_error) || fs_error) {
		result.error = "не удалось удалить '" + disabled_path.string() + "': " + fs_error.message();
		return result;
	}
	log("Lua manual handler '%s': stale disabled copy removed.", name.c_str());
	result.success = true;
	return result;
}

// Editor discovery + safe-commit validation.
std::string SpellsLoader::EditableWhat() const {
	return "spell";
}

std::vector<cfg_manager::EditableElement> SpellsLoader::ListElements() const {
	std::vector<cfg_manager::EditableElement> out;
	for (const auto &spell : MUD::Spells()) {
		out.push_back({NAME_BY_ITEM<ESpell>(spell.GetId()), spell.GetName()});
	}
	return out;
}

cfg_manager::ValidationResult SpellsLoader::Validate(DataNode &doc) const {
	if (!MUD::Spells().Validate(doc.Children())) {
		return {false, "Spell data failed to parse (see syslog for the offending spell/attribute)."};
	}
	std::string handler_error;
	if (!ValidateManualHandlerNames(doc, lua_scripting::LuaScriptEngine::SpellHandlerNames(), handler_error)) {
		return {false, handler_error};
	}
	return {true, ""};
}

std::string SpellsLoader::CanonicalElementId(const std::string &id) const {
	for (const auto &[value, name] : NAMES_OF<ESpell>()) {
		if (value != ESpell::kUndefined && str_cmp(name, id) == 0) {
			return name;
		}
	}
	return "";
}

parser_wrapper::DataNode SpellsLoader::CreateElementNode(parser_wrapper::DataNode root, const std::string &id) const {
	// Minimal skeleton: a kTesting spell with just its id; the editor fills in the rest and the
	// save-time dry-parse validates before it is written.
	auto node = root.AddChild("spell");
	node.SetValue("id", id);
	node.SetValue("mode", "kTesting");
	return node;
}

namespace {

struct StageFlag {
	EMagic flag;
	talents_actions::EAction section;
	const char *flag_name;
	const char *section_name;
};

constexpr StageFlag kStageFlags[] = {
	{kMagDamage, talents_actions::EAction::kDamage, "kMagDamage", "<damage>"},
	{kMagAffects, talents_actions::EAction::kAffect, "kMagAffects", "<affects>"},
	{kMagUnaffects, talents_actions::EAction::kUnaffect, "kMagUnaffects", "<unaffect>"},
	{kMagPoints, talents_actions::EAction::kPoints, "kMagPoints", "<points>"},
	{kMagManual, talents_actions::EAction::kManual, "kMagManual", "<manual_cast>"},
};

bool AnyActionContains(const SpellInfo &spell, talents_actions::EAction section) {
	const auto &actions = spell.actions.list();
	return std::any_of(actions.begin(), actions.end(),
					   [section](const auto &action) { return action.Contains(section); });
}

}  // namespace

std::vector<std::string> FindStageFlagMismatches(const SpellInfo &spell) {
	std::vector<std::string> out;
	const auto mode = spell.GetMode();
	if (mode != EItemMode::kEnabled && mode != EItemMode::kTesting) {
		return out;   // служебные и выключенные не творятся -- их флаги ни на что не влияют
	}
	if (AnyActionContains(spell, talents_actions::EAction::kManual)) {
		return out;   // за соответствие флагов работе обработчика отвечает его автор
	}
	for (const auto &stage : kStageFlags) {
		if (spell.IsFlagged(stage.flag) && !AnyActionContains(spell, stage.section)) {
			out.push_back(fmt::format("{} without {} in any action -- the stage does nothing",
									  stage.flag_name, stage.section_name));
		}
	}
	const auto &actions = spell.actions.list();
	if (!actions.empty() && !spell.IsFlagged(kMagRoom)) {
		const auto &entry = actions.front();
		for (const auto &stage : kStageFlags) {
			if (entry.Contains(stage.section) && !spell.IsFlagged(stage.flag)) {
				out.push_back(fmt::format("{} in the first action without {} -- the stage never runs",
										  stage.section_name, stage.flag_name));
			}
		}
	}
	return out;
}

ItemPtr SpellInfoBuilder::Build(DataNode &node) {
	try {
		return ParseSpell(node);
	} catch (std::exception &e) {
		err_log("Spell parsing error (incorrect value '%s')", e.what());
		return nullptr;
	}
}

ItemPtr SpellInfoBuilder::ParseSpell(DataNode node) {
	auto info = ParseHeader(node);

	ParseName(info, node);
	ParseComponents(info, node);
	ParseMisc(info, node);
	ParseMana(info, node);
	ParseTargets(info, node);
	ParseFlags(info, node);
	ParseTags(info, node);
	if (node.GoToChild("potency_roll")) {
		info->potency_roll_ = talents_actions::Roll(node);
		node.GoToParent();
	}
	if (node.GoToChild("success_roll")) {
		info->success_roll_ = talents_actions::SuccessRoll(node);
		node.GoToParent();
	}
	if (node.GoToChild("caster_conditions")) {
		talents_actions::Actions::ParseCasterConditions(info->caster_conditions_, node);
		node.GoToParent();
	}
	ParseActions(info, node);
	// <manual_cast> handler names are not checked here: this parse sees only the live Lua registry,
	// while Load/Reload/Validate check them (ValidateManualHandlerNames) against the registry being
	// loaded -- a check here flagged every handler that exists only in a new Lua file.

	// #4220: флаги стадий и секции действий должны сходиться -- иначе заклинание молча ничего не
	// делает (или не делает части). Только лог: конфиг всё равно грузится.
	for (const auto &mismatch : FindStageFlagMismatches(*info)) {
		mudlog(fmt::format("SYSERR: spell {}: {}", NAME_BY_ITEM(info->GetId()), mismatch),
			CMP, kLvlGod, SYSLOG, true);
	}

	// Cross-validate: kAmbiguous (violent="A") is meaningless for a room paint
	// because there is no per-target relationship to resolve. Clamp to kYes
	// conservatively and SYSERR so the misconfiguration is visible.
	if (info->violent_ == EViolent::kAmbiguous && info->IsFlagged(kMagRoom)) {
		char buf[128];
		snprintf(buf, sizeof(buf),
				 "Spell %s declared violent=A together with kMagRoom -- clamped to Y.",
				 NAME_BY_ITEM(info->GetId()).c_str());
		mudlog(buf, CMP, kLvlGod, SYSLOG, true);
		info->violent_ = EViolent::kYes;
	}

	return info;
}

ItemPtr SpellInfoBuilder::ParseHeader(DataNode &node) {
	auto id{ESpell::kUndefined};
	try {
		id = parse::ReadAsConstant<ESpell>(node.GetValue("id"));
	} catch (std::exception &e) {
		err_log("Incorrect spell id (%s).", e.what());
		throw;
	}
	auto mode = SpellInfoBuilder::ParseItemMode(node, EItemMode::kEnabled);

	auto info = std::make_shared<SpellInfo>(id, mode);
	try {
		info->element_ = parse::ReadAsConstant<EElement>(node.GetValue("element"));
	} catch (std::exception &) {
	}

	return info;
}

void SpellInfoBuilder::ParseName(ItemPtr &info, DataNode &node) {
	// The English name stays in spells.xml as an admin label; the Russian display
	// name lives in spell_msg.xml and is read from the message container (loaded just before spells).
	if (node.GoToChild("name")) {
		try {
			info->name_eng_ = parse::ReadAsStr(node.GetValue("val"));
		} catch (std::exception &e) {
			err_log("Incorrect 'name' section (spell: %s, value: %s).",
					NAME_BY_ITEM(info->GetId()).c_str(), e.what());
		}
		node.GoToParent();
	}
	info->name_ = MUD::SpellMessages().GetName(info->GetId());
}

// Parses the <components>...</components> spell-level block placed right after
// <name>. A malformed block (e.g. a material entry with an invalid vnum) is logged
// and the spell keeps the default empty container, as do spells without a
// <components> tag (cast proceeds without any material requirement).
void SpellInfoBuilder::ParseComponents(ItemPtr &info, DataNode &node) {
	if (node.GoToChild("components")) {
		try {
			info->components_ = talents_actions::Components(node);
		} catch (std::exception &e) {
			err_log("Incorrect 'components' section (spell: %s, value: %s).",
					NAME_BY_ITEM(info->GetId()).c_str(), e.what());
		}
		node.GoToParent();
	}
}

// Parses the <misc violent> attribute as the three-state EViolent enum.
// Accepts "Y"/"1" (kYes), "N"/"0"/empty (kNo),
// "A" (kAmbiguous); anything else falls back to kNo with a CMP-level mudlog
// so the misconfiguration is visible without breaking the load.
static EViolent ParseViolent(const std::string &raw) {
	if (raw.empty()) return EViolent::kNo;
	if (raw == "Y" || raw == "y" || raw == "1") return EViolent::kYes;
	if (raw == "N" || raw == "n" || raw == "0") return EViolent::kNo;
	if (raw == "A" || raw == "a") return EViolent::kAmbiguous;
	char buf[128];
	snprintf(buf, sizeof(buf), "Unknown 'violent' value '%s' -- assuming N.", raw.c_str());
	mudlog(buf, CMP, kLvlGod, SYSLOG, true);
	return EViolent::kNo;
}

void SpellInfoBuilder::ParseMisc(ItemPtr &info, DataNode &node) {
	if (node.GoToChild("misc")) {
		try {
			info->min_position_ = parse::ReadAsConstant<EPosition>(node.GetValue("pos"));
			info->violent_ = ParseViolent(node.GetValue("violent"));
			info->danger_ = parse::ReadAsInt(node.GetValue("danger"));
		} catch (std::exception &e) {
			err_log("Incorrect 'misc' section (spell: %s, value: %s).",
					NAME_BY_ITEM(info->GetId()).c_str(), e.what());
		}
		node.GoToParent();
	}
}

void SpellInfoBuilder::ParseMana(ItemPtr &info, DataNode &node) {
	if (node.GoToChild("mana")) {
		try {
			info->min_mana_ = parse::ReadAsInt(node.GetValue("min"));
			info->max_mana_ = parse::ReadAsInt(node.GetValue("max"));
			info->mana_change_ = parse::ReadAsInt(node.GetValue("change"));
		} catch (std::exception &e) {
			err_log("Incorrect 'mana' section (spell: %s, value: %s).",
					NAME_BY_ITEM(info->GetId()).c_str(), e.what());
		}
		node.GoToParent();
	}
}

void SpellInfoBuilder::ParseTargets(ItemPtr &info, DataNode &node) {
	if (node.GoToChild("targets")) {
		try {
			info->targets_ = parse::ReadAsConstantsBitvector<ETarget>(node.GetValue("val"));
		} catch (std::exception &e) {
			err_log("Incorrect 'targets' section (spell: %s, value: %s).",
					NAME_BY_ITEM(info->GetId()).c_str(), e.what());
		}
		node.GoToParent();
	}
}

void SpellInfoBuilder::ParseFlags(ItemPtr &info, DataNode &node) {
	if (node.GoToChild("flags")) {
		try {
			info->flags_ = parse::ReadAsConstantsBitvector<EMagic>(node.GetValue("val"));
		} catch (std::exception &e) {
			err_log("Incorrect 'flags' section (spell: %s, value: %s).",
					NAME_BY_ITEM(info->GetId()).c_str(), e.what());
		}
		node.GoToParent();
	}
}

// <tags val="curse|shield"/> -> the spell's semantic category set.
void SpellInfoBuilder::ParseTags(ItemPtr &info, DataNode &node) {
	if (node.GoToChild("tags")) {
		if (const char *v = node.GetValue("val"); v && *v) {
			for (const auto &t : utils::Split(v, '|')) {
				if (!t.empty()) { info->tags_.insert(t); }
			}
		}
		node.GoToParent();
	}
}

void SpellInfoBuilder::ParseActions(ItemPtr &info, DataNode &node) {
	if (node.GoToChild("talent_actions")) {
		info->actions.Build(node);
		node.GoToParent();
	}
}

bool SpellInfo::IsFlagged(const Bitvector flag) const {
	return IS_SET(flags_, flag);
}

bool SpellInfo::AllowTarget(const Bitvector target_type) const {
	return IS_SET(targets_, target_type);
}

// Walks up the charm-chain so a charmed NPC resolves to its PC master for
// alliance purposes. The loop is bounded at a depth
// of 4 so a pathological charm cycle can't hang the cast pipeline.
static const CharData *AllyRoot(const CharData *ch) {
	if (!ch) return nullptr;
	for (int depth = 0; depth < 4 && IsCharmice(ch) && ch->has_master(); ++depth) {
		const auto *next = ch->get_master();
		if (!next || next == ch) break;
		ch = next;
	}
	return ch;
}

bool SpellInfo::IsViolentAgainst(const CharData *caster, const CharData *target) const {
	if (violent_ == EViolent::kYes) return true;
	if (violent_ == EViolent::kNo) return false;
	// kAmbiguous: relationship-dependent.
	if (!caster || !target || caster == target) return false;
	const auto *cr = AllyRoot(caster);
	const auto *tr = AllyRoot(target);
	if (!cr || !tr || cr == tr) return false;
	// Two NPCs whose roots are both NPCs: kvirund's "all aggressive mobs are
	// conditionally allied" rule -- A spells between mobs always resolve to the
	// helpful side. A PC's charmed pet has a PC root and falls into the cases below.
	if (cr->IsNpc() && tr->IsNpc()) return false;
	if (group::same_group(const_cast<CharData *>(cr), const_cast<CharData *>(tr))) return false;
	// Содружинники -- свои: слово возврата, групповой рекол и прочие "смотря по отношениям"
	// заклинания внутри дружины не нападение, даже когда ратники идут разными группами.
	if (group::same_clan(const_cast<CharData *>(cr), const_cast<CharData *>(tr))) return false;
	return true;
}

void SpellInfo::Print(CharData *ch, std::ostringstream &buffer) const {
	buffer << "Print spell:" << "\r\n"
		   << " Id: " << kColorGrn << NAME_BY_ITEM<ESpell>(GetId()) << kColorNrm
		   << " Mode: " << kColorGrn << NAME_BY_ITEM<EItemMode>(GetMode()) << kColorNrm << "\r\n"
		   << " Name (rus): " << kColorGrn << name_ << kColorNrm << "\r\n"
		   << " Name (eng): " << kColorGrn << name_eng_ << kColorNrm << "\r\n"
		   << " Element: " << kColorGrn << NAME_BY_ITEM<EElement>(element_) << kColorNrm << "\r\n"
		   << " Min position: " << kColorGrn << NAME_BY_ITEM<EPosition>(min_position_) << kColorNrm << "\r\n"
		   << " Violent: " << kColorGrn
		   << (violent_ == EViolent::kYes ? "Yes" : violent_ == EViolent::kAmbiguous ? "Ambiguous" : "No")
		   << kColorNrm << "\r\n"
		   << " Danger: " << kColorGrn << danger_ << kColorNrm << "\r\n"
		   << " Mana min: " << kColorGrn << min_mana_ << kColorNrm
		   << " Mana max: " << kColorGrn << max_mana_ << kColorNrm
		   << " Mana change: " << kColorGrn << mana_change_ << kColorNrm << "\r\n"
		   << " Flags: " << kColorGrn << parse::BitvectorToString<EMagic>(flags_) << kColorNrm << "\r\n"
		   << " Targets: " << kColorGrn << parse::BitvectorToString<ETarget>(targets_) << kColorNrm << "\r\n\r\n";

	potency_roll_.Print(ch, buffer);
	success_roll_.Print(ch, buffer);
	if (!caster_conditions_.empty()) {
		buffer << " CasterConditions:\r\n";
	}
	actions.Print(ch, buffer);
}

}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
