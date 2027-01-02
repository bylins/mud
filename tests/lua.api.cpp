#include <gtest/gtest.h>

#if defined(WITH_LUA_SCRIPTING)

#include "lua_trigger_fixture.h"

#include "engine/core/comm.h"
#include "engine/entities/char_player.h"
#include "engine/entities/zone.h"
#include "engine/network/descriptor_data.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/economics/currency_storage.h"
#include "gameplay/fight/fight.h"
#include "gameplay/mechanics/weather.h"
#include "utils/parser_wrapper.h"
#include "utils/utils_parse.h"

#include <ctime>
#include <string>

// Lua API для переноса DG-триггеров: то, чего не хватало Lua по сравнению с DG.

int script_driver(void *go, Trigger *trig, int type, int mode);

namespace {

class LuaApiTest : public lua_trigger_test::LuaTriggerTestBase {
};

TEST_F(LuaApiTest, OnlyTheLocalNpcCanOfferServices)
{
	MakeRoom();
	DescriptorData descriptor;
	descriptor.character = actor_;
	actor_->desc = &descriptor;
	actor_->SetNpcAttribute(false);
	actor_->in_room = top_of_world;
	EXPECT_EQ(RunScript("return ctx.actor:service(ctx.owner, 'QUEST 12 Переправа') and 1 or 0"), 0);
	owner_->in_room = top_of_world;
	EXPECT_EQ(RunScript("return ctx.actor:service(ctx.owner, 'QUEST 12 Переправа') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.actor:service(ctx.actor, 'DIALOG Новости') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return ctx.actor:service(ctx.owner, 'CLEAR') and 1 or 0"), 1);
	actor_->SetNpcAttribute(true);
	actor_->desc = nullptr;
	actor_->in_room = kNowhere;
}

TEST_F(LuaApiTest, OnlyPlayerCanReceiveAnAnnouncedQuest)
{
	MakeRoom();
	character_list.remove(actor_);
	actor_ = std::make_shared<Player>();
	actor_->player_specials = std::make_shared<player_special_data>();
	actor_->set_uid(911002);
	actor_->in_room = top_of_world;
	character_list.push_front(actor_);
	chardata_by_uid[911002] = actor_.get();
	EXPECT_EQ(RunScript("return ctx.actor:journal('stage 12 2 Переправа') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:journal('stage 12 2 Переправа') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return ctx.actor:journal('stage 12 1 Назад') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return ctx.actor:hasQuest(12) and 1 or 0"), 0);
	const auto& entries = static_cast<Player&>(*actor_).quest_journal;
	ASSERT_TRUE(entries.contains(12));
	EXPECT_EQ(entries.at(12).stage, 2);
	actor_->in_room = kNowhere;
}

// DG wat <room> echo: эхо в комнату по vnum, а не только в комнату события.
TEST_F(LuaApiTest, RoomByVnumCanEcho) {
	MakeRoom();
	EXPECT_EQ(RunScript(
		"local room = mud.room(931001)\n"
		"if room.echo == nil then return 7 end\n"
		"return room:echo('Где-то вдали гремит гром.') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):echo('') and 1 or 0"), 0);
}

// Глобальные и view-обёртки для send/echo/asound.
TEST_F(LuaApiTest, MessageHelpersUseViewsAndGlobals) {
	auto *room = MakeRoom();
	owner_->in_room = top_of_world;
	actor_->in_room = top_of_world;
	owner_->SetPosition(EPosition::kStand);
	actor_->SetPosition(EPosition::kStand);
	room->people.push_front(owner_.get());
	room->people.push_front(actor_.get());
	actor_->SetNpcAttribute(false);

	DescriptorData owner_descriptor;
	DescriptorData actor_descriptor;
	const auto prepare = [](DescriptorData &descriptor, const CharData::shared_ptr &ch) {
		descriptor.character = ch;
		descriptor.output = descriptor.small_outbuf;
		descriptor.bufspace = kSmallBufsize - 1;
		descriptor.bufptr = 0;
		descriptor.small_outbuf[0] = '\0';
		ch->desc = &descriptor;
	};
	prepare(owner_descriptor, owner_);
	prepare(actor_descriptor, actor_);
	const auto clear = [](DescriptorData &descriptor) {
		descriptor.output = descriptor.small_outbuf;
		descriptor.bufspace = kSmallBufsize - 1;
		descriptor.bufptr = 0;
		descriptor.small_outbuf[0] = '\0';
	};
	const auto text = [](const DescriptorData &descriptor) {
		return std::string(descriptor.output);
	};

	EXPECT_EQ(RunScript("return mud.send(ctx.actor, 'SEND') and 1 or 0"), 1);
	EXPECT_NE(text(actor_descriptor).find("SEND"), std::string::npos);
	clear(actor_descriptor);

	EXPECT_EQ(RunScript("return ctx.actor:echoAround('AROUND') and 1 or 0"), 1);
	EXPECT_NE(text(owner_descriptor).find("AROUND"), std::string::npos);
	EXPECT_EQ(text(actor_descriptor).find("AROUND"), std::string::npos);
	clear(owner_descriptor);

	EXPECT_EQ(RunScript("return ctx.actor:echo('ECHO') and 1 or 0"), 1);
	EXPECT_NE(text(actor_descriptor).find("ECHO"), std::string::npos);
	clear(actor_descriptor);

	EXPECT_EQ(RunScript("return mud.echo(ctx.actor, 'ECHO_GLOBAL') and 1 or 0"), 1);
	EXPECT_NE(text(actor_descriptor).find("ECHO_GLOBAL"), std::string::npos);
	clear(actor_descriptor);

	EXPECT_EQ(RunScript("return mud.echo(mud.room(931001), 'ROOM_GLOBAL') and 1 or 0"), 1);
	EXPECT_NE(text(actor_descriptor).find("ROOM_GLOBAL"), std::string::npos);
	clear(actor_descriptor);

	auto *obj = MakeObject();
	obj->set_in_room(top_of_world);
	const auto obj_id = "mud.objById(" + std::to_string(obj->get_uid()) + ")";
	EXPECT_EQ(RunScript("return " + obj_id + ":echo('OBJ_ECHO') and 1 or 0"), 1);
	EXPECT_NE(text(actor_descriptor).find("OBJ_ECHO"), std::string::npos);
	clear(actor_descriptor);

	EXPECT_EQ(RunScript("return mud.echo(" + obj_id + ", 'OBJ_ECHO_GLOBAL') and 1 or 0"), 1);
	EXPECT_NE(text(actor_descriptor).find("OBJ_ECHO_GLOBAL"), std::string::npos);

	EXPECT_EQ(RunScript("return ctx.actor:asound('NEAR') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.actor:asound('') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return mud.asound(ctx.actor, 'NEAR_GLOBAL') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.asound(mud.room(931001), 'NEAR_ROOM') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.asound(ctx.actor, '') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return ctx.actor:echo('') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return " + obj_id + ":echo('') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return mud.send(ctx.actor, '') and 1 or 0"), 0);

	owner_->desc = nullptr;
	actor_->desc = nullptr;
	actor_->SetNpcAttribute(true);
	room->people.clear();
	owner_->in_room = kNowhere;
	actor_->in_room = kNowhere;
}

// ch:damage и obj:damage: выбор атакующего для char- и object-триггеров.
TEST_F(LuaApiTest, DamageMethodsUseOwnerAndObjectCarrier) {
	auto *room = MakeRoom();
	const bool added_zone = zone_table.empty();
	if (added_zone)
	{
		zone_table.emplace_back();
		zone_table.back().vnum = 9311;
	}
	room->zone_rn = static_cast<ZoneRnum>(zone_table.size() - 1);
	owner_->in_room = top_of_world;
	actor_->in_room = top_of_world;
	owner_->SetPosition(EPosition::kStand);
	actor_->SetPosition(EPosition::kStand);
	owner_->set_max_hit(1000);
	owner_->set_hit(1000);
	actor_->set_max_hit(1000);
	actor_->set_hit(1000);
	room->people.push_front(owner_.get());
	room->people.push_front(actor_.get());

	EXPECT_EQ(RunScript("return ctx.actor:damage(10, 'physic') and 1 or 0"), 1);
	EXPECT_LT(actor_->get_hit(), 1000);
	EXPECT_EQ(actor_->GetEnemy(), owner_.get());

	stop_fighting(owner_.get(), false);
	stop_fighting(actor_.get(), false);
	owner_->set_hit(1000);
	actor_->set_hit(1000);

	auto *obj = MakeObject();
	obj->set_carried_by(actor_.get());
	const auto obj_id = "mud.objById(" + std::to_string(obj->get_uid()) + ")";
	EXPECT_EQ(RunScript("return " + obj_id + ":damage(ctx.owner, 10, 'physic') and 1 or 0"), 1);
	EXPECT_LT(owner_->get_hit(), 1000);
	EXPECT_EQ(owner_->GetEnemy(), actor_.get());

	obj->set_carried_by(nullptr);
	stop_fighting(owner_.get(), false);
	stop_fighting(actor_.get(), false);
	room->people.clear();
	owner_->in_room = kNowhere;
	actor_->in_room = kNowhere;
	if (added_zone)
	{
		zone_table.pop_back();
	}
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
	EXPECT_EQ(RunScript("return mud.echo(mud.zone(" + vnum + "), 'ZONE_GLOBAL') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.echo(mud.zone(" + vnum + "), '') and 1 or 0"), 0);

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

// DG %obj.put(<контейнер>)% через общий moveTo.
TEST_F(LuaApiTest, MoveToContainerRejectsCyclesAndTreatsSameTargetAsNoop) {
	auto *item = MakeObject();
	auto *bag = MakeExtraObject();
	auto *box = MakeExtraObject();
	bag->set_type(EObjType::kContainer);
	box->set_type(EObjType::kContainer);
	item->set_weight(0);
	bag->set_weight(0);
	box->set_weight(0);
	bag->SetValue(ObjVal::EValueKey::kCarryWeight, 100000);
	box->SetValue(ObjVal::EValueKey::kCarryWeight, 100000);
	const auto id = [](ObjData *obj) { return "mud.objById(" + std::to_string(obj->get_uid()) + ")"; };

	EXPECT_EQ(RunScript("local item = " + id(item) + "\n"
		"if item.moveTo == nil then return 7 end\n"
		"return item:moveTo(" + id(bag) + ") and 1 or 0"), 1);
	EXPECT_EQ(item->get_in_obj(), bag);

	// Тот же контейнер -- успешный no-op.
	EXPECT_EQ(RunScript("return " + id(item) + ":moveTo(" + id(bag) + ") and 1 or 0"), 1);
	EXPECT_EQ(item->get_in_obj(), bag);
	// Кольцо: box в bag, затем bag в box.
	EXPECT_EQ(RunScript("return " + id(box) + ":moveTo(" + id(bag) + ") and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return " + id(bag) + ":moveTo(" + id(box) + ") and 1 or 0"), 0);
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

TEST_F(LuaApiTest, MoveToCharAndRoomUsesTakeFlag) {
	MakeRoom();
	owner_->in_room = top_of_world;
	auto *takeable = MakeObject();
	takeable->set_wear_flag(EWearFlag::kTake);
	auto *floor_item = MakeExtraObject();
	floor_item->set_wear_flags(0);
	const auto id = [](ObjData *obj) { return "mud.objById(" + std::to_string(obj->get_uid()) + ")"; };

	EXPECT_EQ(RunScript("return " + id(takeable) + ":moveTo(ctx.owner) and 1 or 0"), 1);
	EXPECT_EQ(takeable->get_carried_by(), owner_.get());
	EXPECT_EQ(RunScript("return " + id(floor_item) + ":moveTo(ctx.owner) and 1 or 0"), 1);
	EXPECT_EQ(floor_item->get_in_room(), top_of_world);
	EXPECT_EQ(floor_item->get_carried_by(), nullptr);

	EXPECT_EQ(RunScript("return " + id(takeable) + ":moveTo(931001) and 1 or 0"), 1);
	EXPECT_EQ(takeable->get_in_room(), top_of_world);
	EXPECT_EQ(takeable->get_carried_by(), nullptr);
	EXPECT_EQ(RunScript("return " + id(takeable) + ":moveTo(999999) and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return " + id(takeable) + ":moveTo(nil) and 1 or 0"), 0);
}

TEST_F(LuaApiTest, LoadObjTargetsAndLimits) {
	auto *room = MakeRoom();
	owner_->in_room = top_of_world;
	const bool added_zone = zone_table.empty();
	if (added_zone) {
		zone_table.emplace_back();
		zone_table.back().vnum = 9311;
	}
	MakeObject();

	constexpr ObjVnum kTakeableVnum = 921102;
	constexpr ObjVnum kFloorVnum = 921103;
	auto ensure_prototype = [](ObjVnum vnum, bool takeable) {
		auto rnum = obj_proto.get_rnum(vnum);
		if (rnum == kNothing) {
			auto prototype = std::make_shared<CObjectPrototype>(vnum);
			if (takeable) {
				prototype->set_wear_flag(EWearFlag::kTake);
			}
			prototype->set_max_in_world(-1);
			rnum = static_cast<ObjRnum>(obj_proto.add(prototype, vnum));
		}
		EXPECT_GT(rnum, 0);
		return rnum;
	};
	const auto takeable_rnum = ensure_prototype(kTakeableVnum, true);
	const auto floor_rnum = ensure_prototype(kFloorVnum, false);
	ASSERT_GT(takeable_rnum, 0);
	ASSERT_GT(floor_rnum, 0);
	auto base = world_objects.create_raw_from_prototype_by_rnum(takeable_rnum);
	ASSERT_TRUE(base);
	extra_objects_.push_back(base);
	EXPECT_EQ(obj_proto.actual_count(takeable_rnum), 1);

	EXPECT_EQ(RunScript("return mud.loadObj(921102, 931001, { maxInWorld = 1 }) == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local o = mud.loadObj(921102, 931001, { maxInWorld = 2 })\n"
		"if o == nil or o.roomVnum ~= 931001 then return 0 end\n"
		"o:purge()\n"
		"return 1"), 1);
	EXPECT_EQ(RunScript("local o = mud.loadObj(921103, ctx.owner, { maxInWorld = 1000 })\n"
		"if o == nil or o.carriedBy ~= nil or o.roomVnum ~= 931001 then return 0 end\n"
		"o:purge()\n"
		"return 1"), 1);
	EXPECT_EQ(RunScript("return mud.loadObj(921102, 931001, { maxInWorld = 0 }) == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.loadObj(921102, 931001, { chance = 0 }) == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local o = mud.loadObj(921102, ctx.owner)\n"
		"if o == nil or o.carriedBy == nil or o.carriedBy.uid ~= ctx.owner.uid then return 0 end\n"
		"o:purge()\n"
		"return 1"), 1);
	EXPECT_EQ(room->vnum, 931001);
	if (added_zone) {
		zone_table.pop_back();
	}
}

TEST_F(LuaApiTest, TeleportCharactersMovesOwnerToDestination) {
	auto *first_room = MakeRoom();
	owner_->in_room = top_of_world;
	first_room->people.push_front(owner_.get());
	const bool added_zone = zone_table.empty();
	if (added_zone) {
		zone_table.emplace_back();
		zone_table.back().vnum = 9312;
	}

	auto *second_room = new RoomData();
	second_room->vnum = 931002;
	world.push_back(second_room);
	top_of_world = static_cast<RoomRnum>(world.size() - 1);

	EXPECT_EQ(RunScript("return mud.room(931001):teleportCharacters(ctx.owner, 931002) and 1 or 0"), 1);
	EXPECT_EQ(owner_->in_room, top_of_world);
	EXPECT_EQ(world[owner_->in_room]->vnum, 931002);
	EXPECT_EQ(RunScript("return mud.room(931002):teleportCharacters(ctx.owner, 999999) and 1 or 0"), 0);
	EXPECT_EQ(owner_->in_room, top_of_world);

	second_room->people.remove(owner_.get());
	owner_->in_room = kNowhere;
	world.pop_back();
	delete second_room;
	top_of_world = static_cast<RoomRnum>(world.size() - 1);
	if (added_zone) {
		zone_table.pop_back();
	}
}

TEST_F(LuaApiTest, TeleportCharactersCanMoveFollowers) {
	auto *first_room = MakeRoom();
	const auto first_rnum = top_of_world;
	owner_->in_room = first_rnum;
	first_room->people.push_front(owner_.get());
	actor_->in_room = first_rnum;
	first_room->people.push_front(actor_.get());
	actor_->set_master(owner_.get());
	owner_->followers.push_back(actor_.get());
	const bool added_zone = zone_table.empty();
	if (added_zone) {
		zone_table.emplace_back();
		zone_table.back().vnum = 9312;
	}

	auto *second_room = new RoomData();
	second_room->vnum = 931002;
	world.push_back(second_room);
	top_of_world = static_cast<RoomRnum>(world.size() - 1);
	const auto second_rnum = top_of_world;

	EXPECT_EQ(RunScript("return mud.room(931001):teleportCharacters(ctx.owner, 931002) and 1 or 0"), 1);
	EXPECT_EQ(owner_->in_room, second_rnum);
	EXPECT_EQ(actor_->in_room, first_rnum);
	EXPECT_EQ(RunScript("return mud.room(931002):teleportCharacters(ctx.owner, 931001) and 1 or 0"), 1);
	EXPECT_EQ(owner_->in_room, first_rnum);
	EXPECT_EQ(RunScript("return mud.room(931001):teleportCharacters(ctx.owner, 931002, { followers = true }) and 1 or 0"), 1);
	EXPECT_EQ(owner_->in_room, second_rnum);
	EXPECT_EQ(actor_->in_room, second_rnum);

	owner_->followers.clear();
	actor_->set_master(nullptr);
	second_room->people.clear();
	owner_->in_room = kNowhere;
	actor_->in_room = kNowhere;
	world.pop_back();
	delete second_room;
	top_of_world = first_rnum;
	if (added_zone) {
		zone_table.pop_back();
	}
}

TEST_F(LuaApiTest, FindMobsAndObjsReturnAllLiveByVnum) {
	MakeObject();
	MakeExtraObject();
	const auto object_id = object_->get_uid();
	const auto extra_id = extra_objects_.back()->get_uid();

	EXPECT_EQ(RunScript(
		"local list = mud.findMobs(911001)\n"
		"if #list ~= 2 then return 1 end\n"
		"local a, b = list[1].uid, list[2].uid\n"
		"if (a == 911001 and b == 911002) or (a == 911002 and b == 911001) then return 1 end\n"
		"return 0"), 1);
	EXPECT_EQ(RunScript(
		"local list = mud.findObjs(921001)\n"
		"if #list ~= 2 then return 1 end\n"
		"local a, b = list[1].id, list[2].id\n"
		"if (a == " + std::to_string(object_id) + " and b == " + std::to_string(extra_id)
		+ ") or (a == " + std::to_string(extra_id) + " and b == " + std::to_string(object_id)
		+ ") then return 1 end\n"
		"return 0"), 1);
	EXPECT_EQ(RunScript("return #mud.findMobs(999999) == 0 and #mud.findObjs(999999) == 0 and 1 or 0"), 1);
}

TEST_F(LuaApiTest, FindPlayerByNameHonorsLinkdropFlag) {
	MakeRoom();
	auto player = std::make_shared<CharData>();
	player->player_specials = std::make_shared<player_special_data>();
	player->set_uid(911004);
	player->in_room = top_of_world;
	player->set_name("looker");
	character_list.push_front(player);
	chardata_by_uid[player->get_uid()] = player.get();

	DescriptorData *saved_descriptors = descriptor_list;
	DescriptorData descriptor;
	descriptor.state = EConState::kPlaying;
	descriptor.character = player;
	descriptor.next = descriptor_list;
	descriptor_list = &descriptor;

	EXPECT_EQ(RunScript("local p = mud.findPlayer('looker')\n"
		"return p and p.uid == 911004 and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local p = mud.findPlayer('looker', true)\n"
		"return p and p.uid == 911004 and 1 or 0"), 1);

	descriptor_list = saved_descriptors;
	EXPECT_EQ(RunScript("return mud.findPlayer('looker') == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local p = mud.findPlayer('looker', true)\n"
		"return p and p.uid == 911004 and 1 or 0"), 1);

	character_list.remove(player.get());
	chardata_by_uid.erase(player->get_uid());
}

TEST_F(LuaApiTest, WeatherFieldsAndSetterUpdateOnlyPassedValues) {
	const Weather saved = weather_info;
	weather_info.temperature = 11;
	weather_info.pressure = 1000;
	weather_info.change = 2;
	weather_info.sky = kSkyCloudy;
	weather_info.sunlight = kSunLight;
	weather_info.moon_day = 4;
	weather_info.season = ESeason::kAutumn;
	weather_info.weather_type = kWeatherLightrain | kWeatherBigwind;
	weather_info.rainlevel = 12;
	weather_info.snowlevel = 22;
	weather_info.icelevel = 32;
	const auto weather_type = std::to_string(weather_info.weather_type);

	EXPECT_EQ(RunScript(
		"local w = mud.weather()\n"
		"if w.temperature ~= 11 or w.pressure ~= 1000 or w.change ~= 2 then return 1 end\n"
		"if w.sky ~= 1 or w.sunlight ~= 3 or w.moonDay ~= 4 then return 2 end\n"
		"if w.season ~= 3 or w.weatherType ~= " + weather_type + " then return 3 end\n"
		"if w.seasonName ~= 'осень' or w.sunlightName ~= 'день' or w.weatherTypeText ~= 'cl' then return 4 end\n"
		"if w.rainlevel ~= 12 or w.snowlevel ~= 22 or w.icelevel ~= 32 then return 5 end\n"
		"return 1"), 1);

	EXPECT_EQ(RunScript("return mud.setWeather({ temperature = 25, rainlevel = 50 }) and 1 or 0"), 1);
	EXPECT_EQ(weather_info.temperature, 25);
	EXPECT_EQ(weather_info.rainlevel, 50);
	EXPECT_EQ(weather_info.pressure, 1000);

	EXPECT_EQ(RunScript("return mud.setWeather({ temperature = 99, sky = 9 }) and 1 or 0"), 0);
	EXPECT_EQ(weather_info.temperature, 25);
	EXPECT_EQ(weather_info.sky, kSkyCloudy);

	weather_info = saved;
}

TEST_F(LuaApiTest, RoomWeatherUsesLocalOverride) {
	auto *room = MakeRoom();
	owner_->in_room = top_of_world;
	const Weather saved_weather = weather_info;
	const WeatherControl saved_room_weather = room->weather;

	weather_info.sky = kSkyCloudy;
	weather_info.weather_type = kWeatherLightrain;
	room->weather.duration = 0;
	room->weather.sky = kSkyLightning;
	room->weather.weather_type = kWeatherBigwind;
	room->weather.rainlevel = 7;
	room->weather.snowlevel = 8;
	room->weather.icelevel = 9;
	const auto global_type = std::to_string(weather_info.weather_type);
	const auto room_type = std::to_string(room->weather.weather_type);

	EXPECT_EQ(RunScript(
		"local w = mud.room(931001):weather()\n"
		"if w.duration ~= 0 or w.sky ~= 1 or w.weatherType ~= " + global_type + " then return 1 end\n"
		"if w.rainlevel ~= 7 or w.snowlevel ~= 8 or w.icelevel ~= 9 then return 2 end\n"
		"return 1"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):setWeather({ sky = 2, duration = 4 }) and 1 or 0"), 1);
	EXPECT_EQ(room->weather.sky, kSkyRaining);
	EXPECT_EQ(room->weather.duration, 4);
	EXPECT_EQ(RunScript(
		"local w = mud.room(931001):weather()\n"
		"if w.sky ~= 2 or w.duration ~= 4 or w.weatherType ~= " + room_type + " then return 1 end\n"
		"return 1"), 1);

	EXPECT_EQ(RunScript("return mud.room(931001):setWeather({ duration = 9, sky = 9 }) and 1 or 0"), 0);
	EXPECT_EQ(room->weather.duration, 4);
	EXPECT_EQ(room->weather.sky, kSkyRaining);
	EXPECT_EQ(RunScript("return mud.room(931001):setWeather({ duration = 0 }) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):weather().sky"), weather_info.sky);

	weather_info = saved_weather;
	room->weather = saved_room_weather;
}

TEST_F(LuaApiTest, RandomItemSplitWordsAndFindCommand) {
	EXPECT_EQ(RunScript("return mud.randomItem({ 'only' }) == 'only' and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.randomItem({}) == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.randomItem('not a table') == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local w = mud.splitWords('  один   два ')\n"
		"return (#w == 2 and w[1] == 'один' and w[2] == 'два') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.splitWords({}) == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.findCommand('look') == 'look' and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.findCommand('') == nil and 1 or 0"), 1);
}

TEST_F(LuaApiTest, RealTimeReturnsLocalCalendarFields) {
	const std::time_t timestamp = 1700000000;
	std::tm expected{};
	const std::tm *local = std::localtime(&timestamp);
	ASSERT_NE(local, nullptr);
	expected = *local;

	EXPECT_EQ(RunScript(
		"local r = mud.realTime(1700000000)\n"
		"if r.year ~= " + std::to_string(expected.tm_year + 1900) + " then return 1 end\n"
		"if r.month ~= " + std::to_string(expected.tm_mon + 1) + " or r.day ~= "
		+ std::to_string(expected.tm_mday) + " then return 2 end\n"
		"if r.hour ~= " + std::to_string(expected.tm_hour) + " or r.minute ~= "
		+ std::to_string(expected.tm_min) + " or r.second ~= " + std::to_string(expected.tm_sec) + " then return 3 end\n"
		"if r.wday ~= " + std::to_string(expected.tm_wday) + " or r.yday ~= "
		+ std::to_string(expected.tm_yday + 1) + " then return 4 end\n"
		"if r.unix ~= 1700000000 or r.exact ~= 1700000000000 then return 5 end\n"
		"return 1"), 1);
	EXPECT_EQ(RunScript("return type(mud.date('exact')) == 'string' and tonumber(mud.date('exact')) ~= nil and 1 or 0"), 1);
}

TEST_F(LuaApiTest, ObjectNameAliasAndRoomForCarriedAndWornItems) {
	auto *room = MakeRoom();
	owner_->in_room = top_of_world;
	auto *item = MakeObject();
	item->set_short_description("короткое описание");
	item->set_aliases("нож острый");
	const auto id = "mud.objById(" + std::to_string(item->get_uid()) + ")";

	EXPECT_EQ(RunScript("local o = " + id + "\n"
		"return (o.name == 'нож острый' and o.shortdesc == 'короткое описание' and o.alias == 'нож.острый') and 1 or 0"), 1);

	item->set_carried_by(owner_.get());
	EXPECT_EQ(RunScript("local o = " + id + "\n"
		"return (o.roomVnum == 931001 and o.room and o.room.vnum == 931001) and 1 or 0"), 1);
	item->set_carried_by(nullptr);
	item->set_worn_by(owner_.get());
	EXPECT_EQ(RunScript("local o = " + id + "\n"
		"return (o.roomVnum == 931001 and o.room and o.room.vnum == 931001) and 1 or 0"), 1);
	item->set_worn_by(nullptr);
	EXPECT_EQ(room->vnum, 931001);
}

TEST_F(LuaApiTest, ObjectScalarFieldsMatchSetters) {
	auto *item = MakeObject();
	item->set_cost(123);
	item->set_timer(45);
	item->set_current_durability(67);
	item->set_rent_off(89);
	item->set_rent_on(90);
	item->set_crafter_uid(static_cast<int>(owner_->get_uid()));
	const auto id = "mud.objById(" + std::to_string(item->get_uid()) + ")";

	EXPECT_EQ(RunScript("local o = " + id + "\n"
		"return (o.cost == 123 and o.timer == 45 and o.currentDurability == 67"
		" and o.rent == 89 and o.rentEq == 90 and o.maker == 911001) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local o = " + id + "\n"
		"return o:setCost(321) and o:setTimer(54) and o:setCurrentDurability(76)"
		" and o:setRent(98) and o:setRentEq(109) and 1 or 0"), 1);
	EXPECT_EQ(item->get_cost(), 321);
	EXPECT_EQ(item->get_timer(), 54);
	EXPECT_EQ(item->get_current_durability(), 76);
	EXPECT_EQ(item->get_rent_off(), 98);
	EXPECT_EQ(item->get_rent_on(), 109);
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
