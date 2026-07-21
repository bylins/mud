#ifndef BYLINS_SRC_GAMEPLAY_MAGIC_LUA_MANUAL_DISPATCHER_H_
#define BYLINS_SRC_GAMEPLAY_MAGIC_LUA_MANUAL_DISPATCHER_H_

#include <string_view>

class ActionContext;
enum class EStageResult;

enum class ELuaManualStatus {
	kExecuted,
	kNotFound,
	kUnavailable,
	kRuntimeError
};

struct LuaManualResult {
	ELuaManualStatus status;
	EStageResult stage_result;
};

class LuaManualDispatcher {
 public:
	static LuaManualResult Run(std::string_view handler_name, ActionContext &ctx);
};

#endif // BYLINS_SRC_GAMEPLAY_MAGIC_LUA_MANUAL_DISPATCHER_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
