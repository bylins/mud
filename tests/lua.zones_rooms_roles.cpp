#include <gtest/gtest.h>

#if defined(WITH_LUA_SCRIPTING)

#include "lua_trigger_fixture.h"

#include "engine/core/comm.h"
#include "engine/db/obj_prototypes.h"
#include "engine/entities/zone.h"
#include "engine/network/descriptor_data.h"
#include "gameplay/classes/classes_constants.h"

#include <memory>
#include <string>

// Зоны и подземелья, флаги комнаты и роли моба из Lua: аналог DG %world.isdungeon%,
// %world.zonechar%, %world.CanBeLoaded%, %room.flag%, %mob.role%.

namespace {

class LuaZonesRoomsRolesTest : public lua_trigger_test::LuaTriggerTestBase {
 protected:
	void TearDown() override {
		if (player_) {
			player_->in_room = kNowhere;
			chardata_by_uid.erase(player_->get_uid());
			character_list.remove(player_);
			player_.reset();
		}
		if (added_zone_) {
			zone_table.pop_back();
			added_zone_ = false;
		}
		LuaTriggerTestBase::TearDown();
	}

	// Зона из одной комнаты MakeRoom(); владелец триггера -- в этой комнате, если in_zone.
	ZoneVnum MakeZone(ZoneVnum vnum, ZoneVnum copy_from, bool owner_in_zone) {
		auto *room = MakeRoom();
		// Зону с наибольшим vnum добавляем в конец, чтобы не нарушить порядок zone_table.
		EXPECT_TRUE(zone_table.empty() || zone_table.back().vnum < vnum);
		zone_table.emplace_back();
		added_zone_ = true;
		auto &zone = zone_table.back();
		zone.vnum = vnum;
		zone.copy_from_zone = copy_from;
		zone.entrance = vnum * 100 + 1;
		zone.RnumRoomsLocation = {top_of_world, top_of_world};
		room->zone_rn = static_cast<ZoneRnum>(zone_table.size() - 1);
		if (owner_in_zone) {
			owner_->in_room = top_of_world;
			room->people.push_front(owner_.get());
		}
		return vnum;
	}

	CharData *MakePlayer(int invis_level) {
		player_ = std::make_shared<CharData>();
		player_->player_specials = std::make_shared<player_special_data>();
		player_->player_specials->saved.invis_level = invis_level;
		player_->set_uid(911003);
		player_->set_level(10);
		player_->in_room = top_of_world;
		world[top_of_world]->people.push_front(player_.get());
		character_list.push_front(player_);
		chardata_by_uid[player_->get_uid()] = player_.get();
		return player_.get();
	}

	// Тот же Lua-код как триггер предмета-владельца object_.
	int RunObjScript(const std::string &source) {
		auto *prototype = AddPrototype(993000 + top_of_trigt, 0, 0, source, TriggerScriptLanguage::Lua, OBJ_TRIGGER);
		lua_scripting::LuaTriggerContext context;
		context.trigger = prototype;
		context.owner_obj = object_.get();
		context.trigger_type = OBJ_TRIGGER;
		return lua_scripting::LuaScriptEngine::RunTrigger(prototype, context);
	}

	// Зона, в чей диапазон номеров попадает vnum (мобы и предметы подземелья носят номера его зоны).
	bool MakeZoneOwning(int vnum, ZoneVnum copy_from) {
		const ZoneVnum zone_vnum = vnum / 100;
		if (!zone_table.empty() && zone_table.back().vnum >= zone_vnum) {
			return false;
		}
		MakeZone(zone_vnum, copy_from, false);
		zone_table.back().top = zone_vnum * 100 + 99;
		return true;
	}

	static ZoneVnum NextZoneVnum(ZoneVnum at_least) {
		return zone_table.empty() || zone_table.back().vnum < at_least ? at_least : zone_table.back().vnum + 1;
	}

	std::shared_ptr<CharData> player_;
	bool added_zone_ = false;
};

TEST_F(LuaZonesRoomsRolesTest, ZoneDungeonFields) {
	const auto vnum = MakeZone(NextZoneVnum(39001), 207, false);
	const auto zone = "mud.zone(" + std::to_string(vnum) + ")";
	EXPECT_EQ(RunScript("return " + zone + ".copyFrom"), 207);
	EXPECT_EQ(RunScript("return " + zone + ".entrance"), vnum * 100 + 1);
	zone_table.back().copy_from_zone = 0;
	EXPECT_EQ(RunScript("return " + zone + ".copyFrom"), 0);
}

TEST_F(LuaZonesRoomsRolesTest, ZoneCharsListsPlayersButNotMobsOrInvisibleGods) {
	const auto vnum = MakeZone(NextZoneVnum(9321), 0, true);
	MakePlayer(0);
	const auto chars = "mud.zone(" + std::to_string(vnum) + "):chars()";
	EXPECT_EQ(RunScript("return #" + chars), 1);
	EXPECT_EQ(RunScript("return " + chars + "[1].uid"), 911003);
	player_->player_specials->saved.invis_level = 34;
	EXPECT_EQ(RunScript("return #" + chars), 0);
}

TEST_F(LuaZonesRoomsRolesTest, ZoneListsSeparatePlayersMobsAndAll) {
	const auto vnum = MakeZone(NextZoneVnum(9324), 0, true);
	MakePlayer(0);
	DescriptorData *saved_descriptors = descriptor_list;
	DescriptorData descriptor;
	descriptor.state = EConState::kPlaying;
	descriptor.character = player_;
	descriptor.next = descriptor_list;
	descriptor_list = &descriptor;

	const auto zone = "mud.zone(" + std::to_string(vnum) + ")";
	EXPECT_EQ(RunScript("local l = " + zone + ":players()\n"
		"return (#l == 1 and l[1].uid == 911003) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local l = " + zone + ":mobs()\n"
		"return (#l == 1 and l[1].uid == 911001) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return #" + zone + ":all() == 2 and 1 or 0"), 1);

	descriptor_list = saved_descriptors;
	EXPECT_EQ(RunScript("return #" + zone + ":players() == 0 and 1 or 0"), 1);
	player_->player_specials->saved.invis_level = 34;
	EXPECT_EQ(RunScript("return #" + zone + ":all() == 2 and 1 or 0"), 1);
}

TEST_F(LuaZonesRoomsRolesTest, RoomCapacityClampsAndHonorsTunnelLimit) {
	auto *room = MakeRoom();
	EXPECT_EQ(RunScript("local r = mud.room(931001)\n"
		"return (r.capacity == 0 and r:setCapacity(3) and r.capacity == 3) and 1 or 0"), 1);
	EXPECT_EQ(room->capacity, 3);
	EXPECT_EQ(RunScript("local r = mud.room(931001)\n"
		"return (r:setCapacity(-5) and r.capacity == 0) and 1 or 0"), 1);
	EXPECT_EQ(room->capacity, 0);

	room->set_flag(ERoomFlag::kTunnel);
	EXPECT_EQ(RunScript("return mud.room(931001).capacity"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):setCapacity(5) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001).capacity"), 1);
}

TEST_F(LuaZonesRoomsRolesTest, RoomDirectionsExposeExitVnum) {
	auto *room = MakeRoom();
	EXPECT_EQ(RunScript("return mud.room(931001):setExit('north', { toRoom = 931001 }) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001).north == 931001 and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):direction('north') == 931001 and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):direction('south') == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):purgeExit('north') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001).north == nil and 1 or 0"), 1);
	EXPECT_EQ(room->vnum, 931001);
}

TEST_F(LuaZonesRoomsRolesTest, RecalcAndDeleteRefuseOrdinaryZone) {
	const auto vnum = std::to_string(MakeZone(NextZoneVnum(9322), 0, false));
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):recalc(10, 30, 1) and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):deleteDungeon() and 1 or 0"), 0);
	EXPECT_EQ(RunScript("local ok, r = pcall(function() return mud.zone(" + vnum + "):recalc('a', 30, 1) end)\n"
		"return (ok and r == false) and 1 or 0"), 1);
}

// Чистить или удалять зону, где стоит владелец триггера, нельзя: вместе с ней ушёл бы и триггер.
TEST_F(LuaZonesRoomsRolesTest, RecalcAndDeleteRefuseOwnerZone) {
	const auto vnum = std::to_string(MakeZone(NextZoneVnum(39002), 207, true));
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):recalc(10, 30, 1) and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):deleteDungeon() and 1 or 0"), 0);
	EXPECT_EQ(zone_table.back().copy_from_zone, 207);
}

// Пересчитывать незанятый слот подземелья (номер от 30000, копии нет) незачем.
TEST_F(LuaZonesRoomsRolesTest, RecalcRefusesEmptyDungeonSlot) {
	const auto vnum = std::to_string(MakeZone(NextZoneVnum(39003), 0, false));
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):recalc(10, 30, 1) and 1 or 0"), 0);
}

// Перевоплощения и уровень проверяются так же, как у команды пересчитатьзону и DG recalczone.
TEST_F(LuaZonesRoomsRolesTest, RecalcRefusesArgsOutOfMobLimits) {
	const auto vnum = std::to_string(MakeZone(NextZoneVnum(39004), 207, false));
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):recalc(1000, 30, 1) and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):recalc(10, 0, 1) and 1 or 0"), 0);
}

// Удаление подземелья забирает мобов с номерами его зоны в любом месте мира, не только в комнатах.
TEST_F(LuaZonesRoomsRolesTest, RecalcAndDeleteRefuseOwnerMobOfZoneOutsideIt) {
	if (!MakeZoneOwning(911001, 207)) {
		GTEST_SKIP() << "zone_table уже содержит зоны с большими номерами";
	}
	const auto vnum = std::to_string(zone_table.back().vnum);
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):recalc(10, 30, 1) and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return mud.zone(" + vnum + "):deleteDungeon() and 1 or 0"), 0);
	EXPECT_EQ(zone_table.back().copy_from_zone, 207);
}

// Триггер на предмете: и предмет с номером зоны, и предмет у персонажа в зоне защищены так же.
TEST_F(LuaZonesRoomsRolesTest, DeleteRefusesOwnerObjectOfZone) {
	MakeObject();
	if (!MakeZoneOwning(921001, 207)) {
		GTEST_SKIP() << "zone_table уже содержит зоны с большими номерами";
	}
	const auto vnum = std::to_string(zone_table.back().vnum);
	EXPECT_EQ(RunObjScript("return mud.zone(" + vnum + "):deleteDungeon() and 1 or 0"), 0);
	EXPECT_EQ(RunObjScript("return mud.zone(" + vnum + "):recalc(10, 30, 1) and 1 or 0"), 0);
	EXPECT_EQ(zone_table.back().copy_from_zone, 207);
}

TEST_F(LuaZonesRoomsRolesTest, DeleteRefusesOwnerObjectCarriedInZone) {
	MakeObject();
	const auto vnum = std::to_string(MakeZone(NextZoneVnum(39004), 207, false));
	actor_->in_room = top_of_world;
	object_->set_carried_by(actor_.get());
	EXPECT_EQ(RunObjScript("return mud.zone(" + vnum + "):deleteDungeon() and 1 or 0"), 0);
	object_->set_carried_by(nullptr);
	actor_->in_room = kNowhere;
	EXPECT_EQ(zone_table.back().copy_from_zone, 207);
}

// copyFrom и entrance читаются при обращении, а не запоминаются в mud.zone().
TEST_F(LuaZonesRoomsRolesTest, ZoneFieldsAreLive) {
	const auto vnum = std::to_string(MakeZone(NextZoneVnum(39005), 207, false));
	RunScript("local z = mud.zone(" + vnum + ")\n"
		+ SetResult("before", "z.copyFrom")
		+ "mud.wait(1)\n"
		+ SetResult("after", "z.copyFrom"));
	EXPECT_EQ(Result("before"), 207);
	zone_table.back().copy_from_zone = 0;
	RunPulses(3);
	EXPECT_EQ(Result("after"), 0);
}

TEST_F(LuaZonesRoomsRolesTest, CreateDungeonRejectsBadArguments) {
	// GetZoneRnum на пустой zone_table читает zone_table[0]: в тестах таблица бывает пустой.
	MakeZone(NextZoneVnum(9323), 0, false);
	EXPECT_EQ(RunScript("local ok, r = pcall(function() return mud.createDungeon('x') end)\n"
		"return (ok and r == nil) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local ok, r = pcall(function() return mud.createDungeon({}) end)\n"
		"return (ok and r == nil) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local ok, r = pcall(function() return mud.createDungeon({1, 'x'}) end)\n"
		"return (ok and r == nil) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.createDungeon(999999) == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.createDungeon({999998, 999999}) == nil and 1 or 0"), 1);
}

TEST_F(LuaZonesRoomsRolesTest, CanLoadObjFollowsMaxInWorld) {
	MakeObject();    // тестовый прототип 921001, чтобы новый не стал служебным rnum 0
	constexpr ObjVnum kLimited = 921101;
	auto rnum = obj_proto.get_rnum(kLimited);
	if (rnum == kNothing) {
		rnum = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(kLimited), kLimited));
	}
	ASSERT_GT(rnum, 0);
	const auto check = "return mud.canLoadObj(" + std::to_string(kLimited) + ") and 1 or 0";
	obj_proto[rnum]->set_max_in_world(-1);
	EXPECT_EQ(RunScript(check), 1);
	obj_proto[rnum]->set_max_in_world(0);
	EXPECT_EQ(RunScript(check), 0);
	EXPECT_EQ(RunScript("return mud.canLoadObj(999999999) and 1 or 0"), 0);
	EXPECT_EQ(RunScript("local ok, r = pcall(function() return mud.canLoadObj('x') end)\n"
		"return (ok and r == false) and 1 or 0"), 1);
}

// Имена флагов -- из room_bits, как в OLC и DG %room.flag(...)%; второй план битов тоже находится.
TEST_F(LuaZonesRoomsRolesTest, RoomHasFlagByRoomBitsName) {
	auto *room = MakeRoom();
	owner_->in_room = top_of_world;
	room->set_flag(ERoomFlag::kPeaceful);
	EXPECT_EQ(RunScript("return mud.room(931001):hasFlag('мирная') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):hasFlag('нельзя атаковать') and 1 or 0"), 0);
	room->set_flag(ERoomFlag::kNoBattle);
	EXPECT_EQ(RunScript("return mud.room(931001):hasFlag('нельзя атаковать') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return mud.room(931001):hasFlag('нет магии') and 1 or 0"), 0);
	// Префиксы не принимаются, внутренние имена тоже.
	for (const char *bad : {"мирн", "kPeaceful", ""}) {
		EXPECT_EQ(RunScript(std::string("local ok, r = pcall(function() return mud.room(931001):hasFlag('") + bad
			+ "') end)\nreturn (ok and r == nil) and 1 or 0"), 1) << bad;
	}
}

TEST_F(LuaZonesRoomsRolesTest, MobRoles) {
	EXPECT_EQ(RunScript("return #ctx.owner.roles"), 0);
	owner_->set_role(RoleBit(EMobClass::kBoss), true);
	owner_->set_role(RoleBit(EMobClass::kHealer), true);
	EXPECT_EQ(RunScript("return #ctx.owner.roles"), 2);
	EXPECT_EQ(RunScript("return ctx.owner.roles[1] == 'kBoss' and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:hasRole('kBoss') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:hasRole('kTrash') and 1 or 0"), 0);
	for (const auto *bad : {"'kUndefined'", "'kTotal'", "'босс'", "1"}) {
		EXPECT_EQ(RunScript(std::string("local ok, r = pcall(function() return ctx.owner:hasRole(") + bad
			+ ") end)\nreturn (ok and r == nil) and 1 or 0"), 1) << bad;
	}
}

} // namespace

#endif // WITH_LUA_SCRIPTING

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
