#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SCRIPT_ENGINE_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SCRIPT_ENGINE_H_

class Trigger;
class CharData;
class ObjData;
struct RoomData;

#include "engine/scripting/lua/lua_spell_handler.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <vector>

namespace lua_scripting {

struct LuaProcedureFrame;

struct LuaTriggerContext {
	Trigger *trigger = nullptr;
	CharData *owner = nullptr;
	ObjData *owner_obj = nullptr;
	RoomData *owner_room = nullptr;
	CharData *actor = nullptr;
	CharData *victim = nullptr;
	const ObjData *object = nullptr;
	const ObjData *target = nullptr;
	std::string command{};
	std::string argument{};
	std::string speech{};
	std::string direction{};
	std::string damage_type{};
	int damage_amount = 0;
	int amount = 0;
	int spell_id = 0;
	std::string spell_name{};
	bool violent = false;
	int round = 0;
	int mode = 0;
	int damage_kind = 0;
	std::string hand{};
	std::vector<long> kill_list{};
	int where = -1;
	int time = 0;
	int time_day = 0;
	int trigger_type = 0;
};

class LuaScriptEngine {
 public:
	static int RunTrigger(Trigger *trigger, const LuaTriggerContext &ctx, int exec_depth = 1,
		LuaProcedureFrame *procedure = nullptr);
	static LuaSpellHandlerResult RunSpellHandler(std::string_view handler_name, const LuaSpellContext &ctx);
	static LuaSpellRegistryLoadResult BuildSpellHandlerRegistry(const std::filesystem::path &directory);
	static void CommitSpellHandlerRegistry(LuaSpellRegistryCandidate candidate);
	static std::vector<std::string> SpellHandlerNames();
	static const std::filesystem::path &SpellHandlerDirectory();
	static bool IsValidSpellHandlerName(std::string_view name);
	// <name>.lua is loaded; <name>.lua.off is a disabled handler the registry skips, so its
	// spell falls back to the C++ handler of the same name.
	static std::filesystem::path SpellHandlerPath(const std::filesystem::path &directory,
		std::string_view name, bool disabled);
	static std::vector<std::string> DisabledSpellHandlerNames(const std::filesystem::path &directory);
	static std::optional<std::string> ReadSpellHandlerSource(std::string_view name, std::string &error,
		bool disabled = false);
	static LuaSpellHandlerValidationResult ValidateSpellHandlerSource(std::string_view name, const std::string &source);
	static void CancelWaitsForOwner(CharData *owner);
	static void CancelWaitsForObject(ObjData *obj);
	static void CancelWaitsForTrigger(Trigger *trigger);
	static void HeartbeatCleanup();
};

// Единое правило поиска персонажа по uid для Lua (триггеры и заклинания): только по индексу
// (find_char), без вынесенных из комнаты и вычищенных.
CharData *ResolveCharacterByUid(long uid);

void PrintLuaWorldVars(CharData *ch, std::optional<long> context);

} // namespace lua_scripting

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SCRIPT_ENGINE_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
