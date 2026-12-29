#include <gtest/gtest.h>

#if defined(WITH_LUA_SCRIPTING)

#include "lua_trigger_fixture.h"

#include "engine/entities/zone.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/economics/currency_storage.h"
#include "utils/parser_wrapper.h"
#include "utils/utils_parse.h"

#include <string>

// Lua API для переноса DG-триггеров: то, чего не хватало Lua по сравнению с DG.

int script_driver(void *go, Trigger *trig, int type, int mode);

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

// DG %obj.put(<контейнер>)%.
TEST_F(LuaApiTest, PutIntoContainerRejectsNonContainersAndCycles) {
	auto *item = MakeObject();
	auto *bag = MakeExtraObject();
	auto *box = MakeExtraObject();
	bag->set_type(EObjType::kContainer);
	box->set_type(EObjType::kContainer);
	const auto id = [](ObjData *obj) { return "mud.objById(" + std::to_string(obj->get_uid()) + ")"; };

	EXPECT_EQ(RunScript("local item = " + id(item) + "\n"
		"if item.putInto == nil then return 7 end\n"
		"return item:putInto(" + id(bag) + ") and 1 or 0"), 1);
	EXPECT_EQ(item->get_in_obj(), bag);

	// Не контейнер.
	EXPECT_EQ(RunScript("return " + id(box) + ":putInto(" + id(item) + ") and 1 or 0"), 0);
	// Сам в себя.
	EXPECT_EQ(RunScript("return " + id(bag) + ":putInto(" + id(bag) + ") and 1 or 0"), 0);
	// Кольцо: box в bag, затем bag в box.
	EXPECT_EQ(RunScript("return " + id(box) + ":putInto(" + id(bag) + ") and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return " + id(bag) + ":putInto(" + id(box) + ") and 1 or 0"), 0);
	EXPECT_EQ(box->get_in_obj(), bag);
	EXPECT_EQ(bag->get_in_obj(), nullptr);
}

// issue #4489: DG %obj.value(KEY)% / %obj.setvalue(KEY n)%.
TEST_F(LuaApiTest, ObjectNamedValues) {
	text_id::Init();    // key names; idempotent
	auto *sword = MakeObject();
	sword->set_type(EObjType::kWeapon);
	sword->SetValue(ObjVal::EValueKey::kDiceCount, 3);
	const auto obj = "mud.objById(" + std::to_string(sword->get_uid()) + ")";

	EXPECT_EQ(RunScript("return " + obj + ":value('DICE_COUNT')"), 3);
	EXPECT_EQ(RunScript("return " + obj + ":value('dice_sides')"), 0) << "a key of the type the object lacks reads 0";
	EXPECT_EQ(RunScript("return " + obj + ":value('BOOK_KIND') == nil and 1 or 0"), 1) << "not a key of a weapon";
	EXPECT_EQ(RunScript("return " + obj + ":value('NO_SUCH_KEY') == nil and 1 or 0"), 1);

	EXPECT_EQ(RunScript("return " + obj + ":setValue('DICE_SIDES', 8) and 1 or 0"), 1);
	EXPECT_EQ(sword->GetValue(ObjVal::EValueKey::kDiceSides), 8);
	EXPECT_EQ(RunScript("return " + obj + ":setValue('ATTACK_TYPE', -1) and 1 or 0"), 1);
	EXPECT_EQ(*sword->FindValue(ObjVal::EValueKey::kAttackType), -1) << "negatives are values";
	EXPECT_EQ(RunScript("return " + obj + ":setValue('DICE_COUNT', 0) and 1 or 0"), 1);
	EXPECT_FALSE(sword->HasValue(ObjVal::EValueKey::kDiceCount)) << "0 removes the key";
	EXPECT_EQ(RunScript("return " + obj + ":setValue('BOOK_KIND', 1) and 1 or 0"), 0);
	EXPECT_FALSE(sword->HasValue(ObjVal::EValueKey::kBookKind));
}

TEST_F(LuaApiTest, DgObjectNamedValues) {
	text_id::Init();    // key names; idempotent
	auto *sword = MakeObject();
	sword->set_type(EObjType::kWeapon);
	auto *trigger = AttachTo(sword->get_script().get(), OBJ_TRIGGER, 8091, OTRIG_RANDOM, 100,
		"%self.setvalue(DICE_SIDES 7)%", TriggerScriptLanguage::Dg);
	const std::vector<std::string> lines = {
		"eval sides %self.value(dice_sides)%",
		"%self.setvalue(DICE_COUNT %sides%)%",
		"%self.setvalue(ATTACK_TYPE -1)%",
		"%self.setvalue(BOOK_KIND 1)%",
		"eval book %self.value(BOOK_KIND)%",
		"%self.setvalue(ARMOUR %book%9)%",
	};
	auto tail = *trigger->cmdlist;
	for (const auto &text : lines) {
		auto line = std::make_shared<cmdlist_element>();
		line->cmd = text;
		line->line_num = tail->line_num + 1;
		tail->next = line;
		tail = line;
	}
	script_driver(sword, trigger, OBJ_TRIGGER, TRIG_NEW);

	EXPECT_EQ(sword->GetValue(ObjVal::EValueKey::kDiceSides), 7);
	EXPECT_EQ(sword->GetValue(ObjVal::EValueKey::kDiceCount), 7) << "value reads what setvalue wrote";
	EXPECT_EQ(*sword->FindValue(ObjVal::EValueKey::kAttackType), -1);
	EXPECT_FALSE(sword->HasValue(ObjVal::EValueKey::kBookKind)) << "a weapon carries no book kind";
	EXPECT_FALSE(sword->HasValue(ObjVal::EValueKey::kArmour)) << "nor armour";
}

// DG %obj.type% и %obj.owner%/%obj.owner(uid)%.
TEST_F(LuaApiTest, ObjectTypeAndOwner) {
	auto *item = MakeObject();
	item->set_type(EObjType::kContainer);
	const auto obj = "mud.objById(" + std::to_string(item->get_uid()) + ")";

	EXPECT_EQ(RunScript("return " + obj + ".type"), static_cast<int>(EObjType::kContainer));
	EXPECT_EQ(RunScript("return " + obj + ":owner()"), 0);
	EXPECT_EQ(RunScript("return " + obj + ":owner(ctx.actor)"), 911002);
	EXPECT_EQ(item->get_owner(), 911002);
	EXPECT_EQ(RunScript("return " + obj + ":owner(0)"), 0);
}

TEST_F(LuaApiTest, UidRoundTripsEntityTypes) {
	MakeRoom();
	auto *item = MakeObject();
	const auto obj_id = std::to_string(item->get_uid());

	EXPECT_EQ(RunScript(
		"local c = mud.getUid(ctx.owner)\n"
		"local a = mud.getUid(ctx.actor)\n"
		"local o = mud.getUid(mud.objById(" + obj_id + "))\n"
		"local r = mud.getUid(mud.room(931001))\n"
		"if c == nil or a == nil or o == nil or r == nil then return 1 end\n"
		"if mud.whatIs(c) ~= 'char' or mud.whatIs(a) ~= 'char' then return 2 end\n"
		"if mud.whatIs(o) ~= 'obj' or mud.whatIs(r) ~= 'room' then return 3 end\n"
		"if string.byte(c, 1) ~= 30 or string.byte(o, 1) ~= 28 or string.byte(r, 1) ~= 29 then return 4 end\n"
		"if c == a then return 5 end\n"
		"local rc = mud.resolveUid(c)\n"
		"local ro = mud.resolveUid(o)\n"
		"local rr = mud.resolveUid(r)\n"
		"if rc == nil or rc.uid ~= ctx.owner.uid then return 6 end\n"
		"if ro == nil or ro.id ~= " + obj_id + " then return 7 end\n"
		"if rr == nil or rr.vnum ~= 931001 then return 8 end\n"
		"return 1"), 1);
}

TEST_F(LuaApiTest, UidRejectsMalformedTokens) {
	EXPECT_EQ(RunScript(
		"if mud.getUid(nil) ~= nil then return 1 end\n"
		"if mud.getUid('not a view') ~= nil then return 2 end\n"
		"if mud.whatIs('911001') ~= nil then return 3 end\n"
		"if mud.whatIs('M911001') ~= nil then return 4 end\n"
		"if mud.whatIs('') ~= nil then return 5 end\n"
		"if mud.whatIs(string.char(30)) ~= nil then return 6 end\n"
		"if mud.whatIs(string.char(30) .. 'x') ~= nil then return 7 end\n"
		"if mud.whatIs(string.char(30) .. '0') ~= nil then return 8 end\n"
		"if mud.whatIs(string.char(30) .. '911001x') ~= nil then return 9 end\n"
		"if mud.whatIs(string.char(99) .. '1') ~= nil then return 10 end\n"
		"if mud.whatIs(string.char(30) .. '999999999') ~= 'char' then return 11 end\n"
		"if mud.resolveUid(string.char(30) .. '999999999') ~= nil then return 12 end\n"
		"if mud.resolveUid(string.char(29) .. '1') ~= nil then return 13 end\n"
		"if mud.resolveUid(string.char(30) .. '0') ~= nil then return 14 end\n"
		"if mud.resolveUid('garbage') ~= nil then return 15 end\n"
		"return 1"), 1);
}

TEST_F(LuaApiTest, EntityTypeChecksAcceptOnlyViews) {
	MakeRoom();
	auto *item = MakeObject();
	const auto obj = "mud.objById(" + std::to_string(item->get_uid()) + ")";

	EXPECT_EQ(RunScript(
		"local c, a = ctx.owner, ctx.actor\n"
		"local o, r = " + obj + ", mud.room(931001)\n"
		"if not mud.isChar(c) or not mud.isChar(a) then return 1 end\n"
		"if not mud.isObj(o) or not mud.isRoom(r) then return 2 end\n"
		"if mud.isObj(c) or mud.isRoom(c) then return 3 end\n"
		"if mud.isChar(o) or mud.isRoom(o) then return 4 end\n"
		"if mud.isChar(r) or mud.isObj(r) then return 5 end\n"
		"if mud.isChar(nil) or mud.isChar({}) or mud.isObj('not a view') or mud.isRoom(931001) then return 6 end\n"
		"if mud.isChar(mud.getUid(ctx.owner)) then return 7 end\n"
		"return 1"), 1);
}

TEST_F(LuaApiTest, UidPassesThroughExecArguments) {
	AttachToOwner(7601, 0, 0,
		"local owner = mud.resolveUid(ctx.args.owner)\n"
		"if owner == nil or owner.uid ~= ctx.owner.uid then return 0 end\n"
		"ctx.out.kind = mud.whatIs(ctx.args.owner)\n"
		"ctx.out.ok = 1\n"
		"return 0");

	EXPECT_EQ(RunScript(
		"local started, out = mud.exec(7601, ctx.owner, {owner = mud.getUid(ctx.owner)})\n"
		"return started and out.ok == 1 and out.kind == 'char' and 1 or 0"), 1);
}

TEST_F(LuaApiTest, ObjectContextPersistsBetweenTriggers) {
	auto *item = MakeObject();
	auto *setter = AddPrototype(7620, 0, 0,
		"if ctx.owner.context == nil then return 0 end\n"
		"ctx.owner.context.stage = 3\n"
		"return 1", TriggerScriptLanguage::Lua, OBJ_TRIGGER);
	auto *getter = AddPrototype(7621, 0, 0,
		"local context = ctx.owner.context\n"
		"if context == nil or context.stage ~= '3' then return 0 end\n"
		"if mud.dg.get(0, 'stage', ctx.owner) ~= '3' then return 2 end\n"
		"if context:get('missing', 'default') ~= 'default' then return 3 end\n"
		"context:delete('stage')\n"
		"return context.stage == nil and 1 or 0", TriggerScriptLanguage::Lua, OBJ_TRIGGER);

	lua_scripting::LuaTriggerContext context;
	context.trigger = setter;
	context.owner_obj = item;
	context.trigger_type = OBJ_TRIGGER;
	EXPECT_EQ(lua_scripting::LuaScriptEngine::RunTrigger(setter, context), 1);
	context.trigger = getter;
	EXPECT_EQ(lua_scripting::LuaScriptEngine::RunTrigger(getter, context), 1);
	EXPECT_EQ(RunScript("return mud.objById(" + std::to_string(item->get_uid())
		+ ").context.stage == nil and 1 or 0"), 1);
}

// Сохранённый context не держит Script владельца: после purge предмета он пуст, а запись -- ошибка.
TEST_F(LuaApiTest, SavedObjectContextForgetsPurgedOwner) {
	MakeObject();
	auto *item = MakeExtraObject();
	const auto id = std::to_string(item->get_uid());
	EXPECT_EQ(RunScript("local context = mud.objById(" + id + ").context\n"
		"context.mark = 1\n"
		"if context.mark ~= '1' then return 4 end\n"
		"mud.objById(" + id + "):purge()\n"
		"if context.mark ~= nil then return 2 end\n"
		"if context:get('mark', 'gone') ~= 'gone' then return 3 end\n"
		"return pcall(function() context.mark = 2 end) and 5 or 1"), 1);
}

TEST_F(LuaApiTest, RoomContextPersistsBetweenTriggers) {
	auto *room = MakeRoom();
	auto *setter = AddPrototype(7630, 0, 0,
		"if ctx.owner.context == nil then return 0 end\n"
		"ctx.owner.context.visits = 2\n"
		"return 1", TriggerScriptLanguage::Lua, WLD_TRIGGER);
	auto *getter = AddPrototype(7631, 0, 0,
		"local context = ctx.owner.context\n"
		"if context == nil or context.visits ~= '2' then return 0 end\n"
		"if mud.dg.get(0, 'visits', ctx.owner) ~= '2' then return 2 end\n"
		"context:delete('visits')\n"
		"return mud.room(931001).context.visits == nil and 1 or 0",
		TriggerScriptLanguage::Lua, WLD_TRIGGER);

	lua_scripting::LuaTriggerContext context;
	context.trigger = setter;
	context.owner_room = room;
	context.trigger_type = WLD_TRIGGER;
	EXPECT_EQ(lua_scripting::LuaScriptEngine::RunTrigger(setter, context), 1);
	context.trigger = getter;
	EXPECT_EQ(lua_scripting::LuaScriptEngine::RunTrigger(getter, context), 1);
}

// DG otransform: предмет меняет форму из собственного триггера, триггер продолжает работу.
TEST_F(LuaApiTest, ObjectTransformKeepsIdAndRunningTrigger) {
	auto *item = MakeObject();
	constexpr ObjVnum kForm = 921002;
	if (obj_proto.get_rnum(kForm) == kNothing) {
		obj_proto.add(std::make_shared<CObjectPrototype>(kForm), kForm);
	}
	ASSERT_GT(obj_proto.get_rnum(kForm), 0);
	// Создание предмета из прототипа смотрит на зону прототипа (по умолчанию -- zone_table[0]).
	const bool added_zone = zone_table.empty();
	if (added_zone) {
		zone_table.emplace_back();
	}
	const auto id = item->get_uid();
	AttachTo(item->get_script().get(), OBJ_TRIGGER, 8301, OTRIG_RANDOM, 100,
		SetResult("before", "ctx.owner.vnum")
		+ SetResult("ok", "ctx.owner:transform(" + std::to_string(kForm) + ") and 1 or 0")
		+ SetResult("after", "ctx.owner.vnum")
		+ SetResult("same_id", "ctx.owner.id == " + std::to_string(id) + " and 1 or 0"));

	random_otrigger(item);
	EXPECT_EQ(Result("before"), 921001);
	EXPECT_EQ(Result("ok"), 1);
	EXPECT_EQ(Result("after"), kForm);
	EXPECT_EQ(Result("same_id"), 1);
	EXPECT_EQ(item->get_vnum(), kForm);
	EXPECT_EQ(item->get_uid(), id);
	EXPECT_EQ(world_objects.find_by_uid(id).get(), item);
	EXPECT_NE(item->get_script()->script_trig_list.find_by_vnum(8301), nullptr);

	EXPECT_EQ(RunScript("return mud.objById(" + std::to_string(id) + "):transform(999999999) and 1 or 0"), 0);

	if (added_zone) {
		zone_table.pop_back();
	}
}

} // namespace

#endif // WITH_LUA_SCRIPTING

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
