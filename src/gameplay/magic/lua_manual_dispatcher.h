#ifndef BYLINS_SRC_GAMEPLAY_MAGIC_LUA_MANUAL_DISPATCHER_H_
#define BYLINS_SRC_GAMEPLAY_MAGIC_LUA_MANUAL_DISPATCHER_H_

#include <chrono>
#include <string>
#include <string_view>
#include <unordered_map>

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

// One god-visible report per Lua handler per kInterval: a broken handler fails on every cast and
// would otherwise flood the gods' log. The syslog line is written every time regardless.
class LuaRuntimeErrorThrottle {
 public:
	using Clock = std::chrono::steady_clock;
	static constexpr std::chrono::seconds kInterval{60};

	bool Allow(std::string_view handler_name, Clock::time_point now);

 private:
	std::unordered_map<std::string, Clock::time_point> last_report_;
};

class LuaManualDispatcher {
 public:
	static LuaManualResult Run(std::string_view handler_name, ActionContext &ctx);
};

#endif // BYLINS_SRC_GAMEPLAY_MAGIC_LUA_MANUAL_DISPATCHER_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
