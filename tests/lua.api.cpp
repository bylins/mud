#include <gtest/gtest.h>

#if defined(WITH_LUAJIT_PROTOTYPE)

#include "lua_trigger_fixture.h"

#include "gameplay/economics/currencies.h"
#include "gameplay/economics/currency_storage.h"
#include "utils/parser_wrapper.h"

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

// DG %actor.hitp(N)%, %actor.move(N)%: установка с теми же нижними границами.
TEST_F(LuaApiTest, SetHpAndMoveClampLikeDg) {
	owner_->set_max_hit(100);
	owner_->set_hit(50);
	owner_->set_move(30);

	EXPECT_EQ(RunScript("if ctx.owner.setHp == nil then return 7 end\n"
		"return ctx.owner:setHp(80) and 1 or 0"), 1);
	EXPECT_EQ(owner_->get_hit(), 80);
	EXPECT_EQ(RunScript("return ctx.owner:setHp(-5) and 1 or 0"), 1);
	EXPECT_EQ(owner_->get_hit(), 1);
	EXPECT_EQ(RunScript("return ctx.owner:setHp('много') and 1 or 0"), 0);
	EXPECT_EQ(owner_->get_hit(), 1);

	EXPECT_EQ(RunScript("return ctx.owner:setMove(ctx.owner.move + 15) and 1 or 0"), 1);
	EXPECT_EQ(owner_->get_move(), 45);
	EXPECT_EQ(RunScript("return ctx.owner:setMove(-1) and 1 or 0"), 1);
	EXPECT_EQ(owner_->get_move(), 0);
}

// DG %actor.position(N)%: без аргумента -- чтение, с аргументом -- установка с ограничением.
TEST_F(LuaApiTest, PositionReadsAndSets) {
	owner_->SetPosition(EPosition::kStand);
	EXPECT_EQ(RunScript("return ctx.owner:position()"), static_cast<int>(EPosition::kStand));

	EXPECT_EQ(RunScript("return ctx.owner:position(" + std::to_string(static_cast<int>(EPosition::kSit)) + ")"),
		static_cast<int>(EPosition::kSit));
	EXPECT_EQ(owner_->GetPosition(), EPosition::kSit);

	RunScript("return ctx.owner:position(1000)");
	EXPECT_EQ(owner_->GetPosition(), --EPosition::kLast);
}

// DG %actor.exp(+N)%/%actor.exp(-N)%.
TEST_F(LuaApiTest, ExpChangesByDelta) {
	owner_->set_exp(100);
	EXPECT_EQ(RunScript("if ctx.owner.exp == nil then return 7 end\nreturn ctx.owner:exp()"), 100);
	EXPECT_EQ(RunScript("return ctx.owner:exp(25)"), 125);
	EXPECT_EQ(RunScript("return ctx.owner:exp(-40)"), 85);
	EXPECT_EQ(owner_->get_exp(), 85);
}

// DG zoneecho <zone> <msg>.
TEST_F(LuaApiTest, ZoneCanEcho) {
	// Зону с наибольшим vnum добавляем в конец, чтобы не нарушить порядок zone_table.
	const ZoneVnum zone_vnum = zone_table.empty() ? 9311 : zone_table.back().vnum + 1;
	zone_table.emplace_back();
	zone_table.back().vnum = zone_vnum;
	const auto vnum = std::to_string(zone_vnum);

	EXPECT_EQ(RunScript("local zone = mud.zone(" + vnum + ")\n"
		"if zone == nil or zone.echo == nil then return 7 end\n"
		"return zone:echo('Земля дрожит.') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):echo('') and 1 or 0"), 0);

	zone_table.pop_back();
}

// DG syslog.
TEST_F(LuaApiTest, SyslogWritesNonEmptyMessage) {
	EXPECT_EQ(RunScript("if mud.syslog == nil then return 7 end\n"
		"return mud.syslog('создано подземелье') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.syslog('') and 1 or 0"), 0);
}

// DG %actor.Currency(id)% и %actor.AddCurrency(id, N)%.
TEST_F(LuaApiTest, CurrencyReadsAndChangesByDelta) {
	EXPECT_EQ(RunScript("if ctx.owner.currency == nil then return 7 end\n"
		"return ctx.owner:currency('нет_такой_валюты') == nil and 1 or 0"), 1);

	// Реестр валют в тестах пуст: грузим настоящий конфиг, как это делают тесты валют.
	if (currencies::FindByTextIdNoCase(currencies::kGold).GetId() < 0) {
		parser_wrapper::DataNode doc("cfg/economics/currencies.xml");
		currencies::CurrenciesLoader().Load(doc);
	}
	ASSERT_GE(currencies::FindByTextIdNoCase(currencies::kGold).GetId(), 0);
	const auto before = currencies::GetHand(*owner_, currencies::kGold);
	EXPECT_EQ(RunScript("return ctx.owner:currency('kkuna', 30)"), before + 30);
	EXPECT_EQ(RunScript("return ctx.owner:currency('kKuna', -10)"), before + 20);
	EXPECT_EQ(RunScript("return ctx.owner:currency('kKuna') == ctx.owner:gold() and 1 or 0"), 1);
}

} // namespace

#endif // WITH_LUAJIT_PROTOTYPE

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
