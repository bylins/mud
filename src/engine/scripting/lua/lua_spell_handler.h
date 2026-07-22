#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_HANDLER_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_HANDLER_H_

#include <memory>
#include <string>
#include <vector>

namespace lua_scripting {

// Safe spell-specific projection. Stage 3 extends this type with validated fields;
// ActionContext itself never crosses the Lua runtime boundary.
struct LuaSpellContext {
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
