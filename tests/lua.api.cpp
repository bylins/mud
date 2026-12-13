#include <gtest/gtest.h>

#if defined(WITH_LUAJIT_PROTOTYPE)

#include "lua_trigger_fixture.h"

#include <string>

// Lua API для переноса DG-триггеров: то, чего не хватало Lua по сравнению с DG.

namespace {

class LuaApiTest : public lua_trigger_test::LuaTriggerTestBase {
};

// DG wat <room> echo: эхо в комнату по vnum, а не только в комнату события.
TEST_F(LuaApiTest, RoomByVnumCanEcho) {
	MakeRoom();
	EXPECT_EQ(RunScript(
		"local room = mud.room(931001)\n"
		"if room.echo == nil then return 7 end\n"
		"return room:echo('Где-то вдали гремит гром.') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):echo('') and 1 or 0"), 0);
}

} // namespace

#endif // WITH_LUAJIT_PROTOTYPE

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
