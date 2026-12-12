#include "gtest/gtest.h"

#include "engine/scripting/lua/lua_formatter.h"

#include <chrono>
#include <string>
#include <thread>

namespace {

// The formatter runs on its own worker thread; poll for the one result we queued.
bool FormatAndWait(const std::string &source, lua_scripting::LuaFormatResult &result) {
	const auto request_id = lua_scripting::QueueLuaFormat(source);
	if (request_id == 0) {
		return false;
	}
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (std::chrono::steady_clock::now() < deadline) {
		if (lua_scripting::TryPopLuaFormatResult(result) && result.request_id == request_id) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return false;
}

}  // namespace

// Engine text is UTF-8; the formatter used to recode it as KOI8-R and mangled Cyrillic
// (e.g. "Тяжеловато" came back as "Ёяжеловато"). Indentation must come out as spaces.
TEST(LuaFormatter, KeepsUtf8TextAndIndentsWithSpaces) {
	if (!lua_scripting::LuaFormatterAvailable()) {
		GTEST_SKIP() << "Lua formatter is not built in";
	}
	lua_scripting::LuaFormatterShutdownGuard guard;

	const std::string source =
			"return function(ctx)\n"
			"\tctx:sendRawText(\"Тяжеловато найти цель вашего заклинания! Ёжик, щука, ЭЮЯ\\r\\n\", ctx.caster)\n"
			"\treturn true\n"
			"end\n";
	lua_scripting::LuaFormatResult result;
	ASSERT_TRUE(FormatAndWait(source, result));
	ASSERT_TRUE(result.success) << result.error;

	EXPECT_NE(std::string::npos,
			result.formatted.find("\"Тяжеловато найти цель вашего заклинания! Ёжик, щука, ЭЮЯ\\r\\n\""))
			<< result.formatted;
	EXPECT_EQ(std::string::npos, result.formatted.find('\t')) << result.formatted;
	EXPECT_NE(std::string::npos, result.formatted.find("\n  return true\n")) << result.formatted;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
