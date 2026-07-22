#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_HANDLER_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_HANDLER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lua_scripting {

struct LuaSpellEventContext {
	bool valid{false};
	int trigger{0};
	int amount{0};
	std::uint64_t weapon_id{0};
	int skill{0};
	long actor_uid{0};
	int points_category{-1};
};

// Safe spell-specific projection. It contains stable entity identities and scalar
// values only; ActionContext and raw game pointers never cross the Lua boundary.
struct LuaSpellContext {
	long caster_uid{0};
	long cvict_uid{0};
	std::uint64_t ovict_id{0};
	int rvict_vnum{-1};
	int spell_id{0};
	int level{0};
	int base_level{0};
	std::string argument;
	double potency{0.0};
	double area_coefficient{1.0};
	bool is_entry_action{true};
	LuaSpellEventContext event;
	int tick_duration{-1};
	std::optional<int> trigger_return;
};

enum class ELuaSpellHandlerStatus {
	kExecuted,
	kNotFound,
	kUnavailable,
	kRuntimeError
};

struct LuaSpellHandlerResult {
	ELuaSpellHandlerStatus status;
	bool success;
	int tick_duration{-1};
	std::optional<int> trigger_return;
};

class LuaSpellRegistryCandidate {
 public:
	LuaSpellRegistryCandidate() = default;

 private:
	friend class LuaScriptEngine;
	std::shared_ptr<void> storage_;
};

struct LuaSpellRegistryLoadResult {
	bool success{false};
	std::string error;
	std::vector<std::string> handler_names;
	LuaSpellRegistryCandidate candidate;
};

} // namespace lua_scripting

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_HANDLER_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
