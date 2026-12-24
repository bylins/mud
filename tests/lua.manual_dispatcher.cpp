#include "gtest/gtest.h"

#include "gameplay/handlers/spell_handlers.h"
#include "gameplay/magic/lua_manual_dispatcher.h"
#include "gameplay/magic/magic.h"
#include "gameplay/magic/magic_internal.h"
#include "gameplay/magic/spells_info.h"
#include "gameplay/mechanics/condition.h"
#include "gameplay/mechanics/liquid.h"

#include "engine/olc/vedun/enum_registry.h"
#include "engine/core/char_handler.h"
#include "engine/core/obj_handler.h"
#include "engine/db/db.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/world_objects.h"
#include "engine/db/world_characters.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/room_data.h"
#include "engine/entities/zone.h"
#include "engine/scripting/lua/lua_script_engine.h"
#include "gameplay/mechanics/inventory.h"
#include "simulator/character_builder.h"
#include "utils/utils.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace {
// A prototype of our own, outside any zone. Reusing rnum 0 is unsafe: another test may have put
// its prototype there with zone 0, and creating from it then reads zone_table[0], which may not exist.
ObjRnum TestObjectPrototype() {
	constexpr ObjVnum kTestVnum = 920101;
	auto rnum = obj_proto.get_rnum(kTestVnum);
	if (rnum < 0) {
		rnum = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(kTestVnum), kTestVnum));
		obj_proto.zone(rnum, static_cast<std::size_t>(-1));
	}
	return rnum;
}
}  // namespace

TEST(LuaManualDispatcher, EmptyRegistrySelectsCppFallback) {
	ActionContext ctx(nullptr, ESpell::kUndefined, 0, {});
	const auto result = LuaManualDispatcher::Run("SpellCreateWater", ctx);

#if defined(WITH_LUAJIT_PROTOTYPE)
	EXPECT_EQ(ELuaManualStatus::kNotFound, result.status);
#else
	EXPECT_EQ(ELuaManualStatus::kUnavailable, result.status);
#endif
	EXPECT_EQ(EStageResult::kSuccess, result.stage_result);
}

TEST(Holystrike, RemovesOnlyFirstCorpse) {
	const auto saved_world_size = world.size();
	const auto saved_zone_table_size = zone_table.size();
	const auto saved_top_of_world = top_of_world;
	ZoneData zone;
	zone.vnum = 9999;
	zone_table.push_back(std::move(zone));
	const auto zone_rn = static_cast<ZoneRnum>(zone_table.size() - 1);

	// PlaceObjToRoom rejects any rnum below kFirstRoom (1) -- rnum 0 is a reserved slot in the
	// real engine -- so pad `world` up to that floor before pushing the real test room.
	while (world.size() < kFirstRoom) {
		world.push_back(new RoomData());
	}
	auto *room = new RoomData();
	room->vnum = 999900;  // avoid the "%100==99" special-cased vnum branch in PlaceObjToRoom.
	room->zone_rn = zone_rn;
	world.push_back(room);
	const auto room_rn = static_cast<RoomRnum>(world.size() - 1);
	top_of_world = room_rn;

	const auto proto_rnum = TestObjectPrototype();

	std::vector<ObjData::shared_ptr> corpses;
	std::vector<ObjData::shared_ptr> non_corpses;
	for (int i = 0; i < 3; ++i) {
		auto corpse = world_objects.create_from_prototype_by_rnum(proto_rnum);
		corpse->set_type(EObjType::kContainer);
		corpse->set_val(3, ObjData::CORPSE_INDICATOR);
		PlaceObjToRoom(corpse.get(), room_rn);
		corpses.push_back(corpse);
	}
	auto keepsake = world_objects.create_from_prototype_by_rnum(proto_rnum);
	keepsake->set_type(EObjType::kContainer);
	PlaceObjToRoom(keepsake.get(), room_rn);
	non_corpses.push_back(keepsake);

	ASSERT_EQ(4u, world[room_rn]->contents.size()) << "setup: objects were not placed in the room";

	handlers::ExtractFirstCorpseFromRoom(world[room_rn]);

	int remaining_corpses = 0;
	bool keepsake_survived = false;
	for (const auto &obj : world[room_rn]->contents) {
		if (IS_CORPSE(obj)) {
			++remaining_corpses;
		}
		if (obj == keepsake.get()) {
			keepsake_survived = true;
		}
	}
	EXPECT_EQ(2, remaining_corpses);
	EXPECT_TRUE(keepsake_survived);

	for (auto &obj : corpses) {
		if (obj->get_in_room() != kNowhere) ExtractObjFromWorld(obj.get());
	}
	for (auto &obj : non_corpses) {
		if (obj->get_in_room() != kNowhere) {
			ExtractObjFromWorld(obj.get());
		}
	}
	world_objects.purge();
	top_of_world = saved_top_of_world;
	while (world.size() > saved_world_size) {
		delete world.back();
		world.pop_back();
	}
	while (zone_table.size() > saved_zone_table_size) {
		zone_table.pop_back();
	}
}

#if defined(WITH_LUAJIT_PROTOTYPE)

class LuaManualRegistryTest : public testing::Test {
 protected:
	void SetUp() override {
		const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
		directory_ = std::filesystem::temp_directory_path()
				/ ("bylins-lua-manual-registry-" + std::to_string(unique));
		std::filesystem::create_directories(directory_);
	}

	void TearDown() override {
		for (const auto &object : objects_) {
			if (object->get_carried_by()) {
				RemoveObjFromChar(object.get());
			}
			world_objects.remove(object);
		}
		objects_.clear();
		world_objects.purge();
		for (const auto &character : characters_) {
			if (character->in_room != kNowhere) {
				RemoveCharFromRoom(character.get());
			}
			chardata_by_uid.erase(character->get_uid());
			character_list.remove(character);
		}
		if (test_room_ != kNowhere) {
			top_of_world = saved_top_of_world_;
			while (world.size() > saved_world_size_) {
				delete world.back();
				world.pop_back();
			}
			while (zone_table.size() > saved_zone_table_size_) {
				zone_table.pop_back();
			}
			test_room_ = kNowhere;
		}
		std::filesystem::remove_all(directory_);
		auto empty = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
		ASSERT_TRUE(empty.success) << empty.error;
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(empty.candidate));
	}

	void Write(const std::string &name, const std::string &source) const {
		std::ofstream output(directory_ / name, std::ios::binary);
		ASSERT_TRUE(output) << name;
		output << source;
		ASSERT_TRUE(output) << name;
	}

	CharData *MakeCharacter(long uid, const std::string &name) {
		simulator::CharacterBuilder builder;
		builder.create_new();
		auto character = builder.get();
		character->SetNpcAttribute(false);
		character->set_uid(uid);
		character->set_name(name.c_str());
		character_list.push_front(character);
		chardata_by_uid[uid] = character.get();
		characters_.push_back(character);
		PlaceInTestRoom(character.get());
		return character.get();
	}

	static constexpr RoomVnum kTestRoomVnum = 999800;

	// Lua looks characters up like find_char, which refuses one outside any room.
	void PlaceInTestRoom(CharData *character) {
		if (test_room_ == kNowhere) {
			saved_world_size_ = world.size();
			saved_zone_table_size_ = zone_table.size();
			saved_top_of_world_ = top_of_world;
			ZoneData zone;
			zone.vnum = 9998;
			zone_table.push_back(std::move(zone));
			// rnum 0 is a reserved slot in the engine; PlaceCharToRoom rejects it.
			while (world.size() < kFirstRoom) {
				world.push_back(new RoomData());
			}
			auto *room = new RoomData();
			room->vnum = kTestRoomVnum;
			room->zone_rn = static_cast<ZoneRnum>(zone_table.size() - 1);
			world.push_back(room);
			test_room_ = static_cast<RoomRnum>(world.size() - 1);
			top_of_world = test_room_;
		}
		PlaceCharToRoom(character, test_room_, false);
	}

	ObjData *MakeObject() {
		auto object = world_objects.create_from_prototype_by_rnum(TestObjectPrototype());
		objects_.push_back(object);
		return object.get();
	}

	std::filesystem::path PilotDirectory() const {
		return std::filesystem::path(__FILE__).parent_path().parent_path()
				/ "lib.template/cfg/spells/lua";
	}

	std::filesystem::path directory_;
	std::vector<CharData::shared_ptr> characters_;
	std::vector<ObjData::shared_ptr> objects_;
	RoomRnum test_room_{kNowhere};
	std::size_t saved_world_size_{0};
	std::size_t saved_zone_table_size_{0};
	RoomRnum saved_top_of_world_{kNowhere};
};

TEST_F(LuaManualRegistryTest, DisableAndEnableRenameFileAndRebuildRegistry) {
	Write("TestToggle.lua", "return function(ctx) return true end\n");
	Write("TestKeep.lua", "return function(ctx) return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto off = spells::SetLuaSpellHandlerEnabled("TestToggle", false, directory_);
	ASSERT_TRUE(off.success) << off.error;
	EXPECT_FALSE(std::filesystem::exists(directory_ / "TestToggle.lua"));
	EXPECT_TRUE(std::filesystem::exists(directory_ / "TestToggle.lua.off"));
	EXPECT_EQ(std::vector<std::string>{"TestKeep"}, lua_scripting::LuaScriptEngine::SpellHandlerNames());
	EXPECT_EQ(std::vector<std::string>{"TestToggle"},
			lua_scripting::LuaScriptEngine::DisabledSpellHandlerNames(directory_));

	EXPECT_FALSE(spells::SetLuaSpellHandlerEnabled("TestToggle", false, directory_).success);

	const auto on = spells::SetLuaSpellHandlerEnabled("TestToggle", true, directory_);
	ASSERT_TRUE(on.success) << on.error;
	EXPECT_TRUE(std::filesystem::exists(directory_ / "TestToggle.lua"));
	EXPECT_FALSE(std::filesystem::exists(directory_ / "TestToggle.lua.off"));
	EXPECT_EQ((std::vector<std::string>{"TestKeep", "TestToggle"}),
			lua_scripting::LuaScriptEngine::SpellHandlerNames());
	EXPECT_TRUE(lua_scripting::LuaScriptEngine::DisabledSpellHandlerNames(directory_).empty());
}

TEST_F(LuaManualRegistryTest, DisableAndEnableRefreshEditorHandlerList) {
	Write("TestEditorToggle.lua", "return function(ctx) return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));
	vedun::RegisterEditorEnums();
	const auto &editor = vedun::EnumRegistry::Instance();
	ASSERT_TRUE(editor.ValueOf("ManualHandler", "TestEditorToggle").has_value());

	const auto off = spells::SetLuaSpellHandlerEnabled("TestEditorToggle", false, directory_);
	ASSERT_TRUE(off.success) << off.error;
	EXPECT_FALSE(editor.ValueOf("ManualHandler", "TestEditorToggle").has_value());
	EXPECT_TRUE(editor.ValueOf("ManualHandler", "SpellCreateWater").has_value());

	const auto on = spells::SetLuaSpellHandlerEnabled("TestEditorToggle", true, directory_);
	ASSERT_TRUE(on.success) << on.error;
	EXPECT_TRUE(editor.ValueOf("ManualHandler", "TestEditorToggle").has_value());
}

TEST_F(LuaManualRegistryTest, EnablingBrokenHandlerKeepsItDisabled) {
	Write("TestKeep.lua", "return function(ctx) return true end\n");
	Write("TestBroken.lua.off", "return function(ctx) if then end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto on = spells::SetLuaSpellHandlerEnabled("TestBroken", true, directory_);
	EXPECT_FALSE(on.success);
	EXPECT_FALSE(on.error.empty());
	EXPECT_TRUE(std::filesystem::exists(directory_ / "TestBroken.lua.off"));
	EXPECT_FALSE(std::filesystem::exists(directory_ / "TestBroken.lua"));
	EXPECT_EQ(std::vector<std::string>{"TestKeep"}, lua_scripting::LuaScriptEngine::SpellHandlerNames());
}

TEST_F(LuaManualRegistryTest, ToggleRefusesWhenBothVersionsExist) {
	Write("TestDup.lua", "return function(ctx) return true end\n");
	Write("TestDup.lua.off", "return function(ctx) return false end\n");

	EXPECT_FALSE(spells::SetLuaSpellHandlerEnabled("TestDup", false, directory_).success);
	EXPECT_FALSE(spells::SetLuaSpellHandlerEnabled("TestDup", true, directory_).success);
	EXPECT_TRUE(std::filesystem::exists(directory_ / "TestDup.lua"));
	EXPECT_TRUE(std::filesystem::exists(directory_ / "TestDup.lua.off"));
}

TEST_F(LuaManualRegistryTest, DropRemovesStaleDisabledCopyOnly) {
	Write("TestDup.lua", "return function(ctx) return true end\n");
	Write("TestDup.lua.off", "return function(ctx) return false end\n");
	const auto dropped = spells::DropDisabledLuaSpellHandler("TestDup", directory_);
	ASSERT_TRUE(dropped.success) << dropped.error;
	EXPECT_TRUE(std::filesystem::exists(directory_ / "TestDup.lua"));
	EXPECT_FALSE(std::filesystem::exists(directory_ / "TestDup.lua.off"));

	EXPECT_FALSE(spells::DropDisabledLuaSpellHandler("TestDup", directory_).success);

	Write("TestOnly.lua.off", "return function(ctx) return true end\n");
	const auto only = spells::DropDisabledLuaSpellHandler("TestOnly", directory_);
	EXPECT_FALSE(only.success);
	EXPECT_TRUE(std::filesystem::exists(directory_ / "TestOnly.lua.off"));
}

TEST_F(LuaManualRegistryTest, SavingDisabledHandlerWritesOffFileOnly) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto saved = spells::SaveDisabledLuaSpellHandler(
			"TestOff", "return function(ctx) return true end\n", directory_);
	ASSERT_TRUE(saved.success) << saved.error;
	EXPECT_TRUE(std::filesystem::exists(directory_ / "TestOff.lua.off"));
	EXPECT_FALSE(std::filesystem::exists(directory_ / "TestOff.lua"));
	EXPECT_TRUE(lua_scripting::LuaScriptEngine::SpellHandlerNames().empty());

	EXPECT_FALSE(spells::SaveDisabledLuaSpellHandler(
			"TestBad", "return function(ctx) if then end\n", directory_).success);
	EXPECT_FALSE(std::filesystem::exists(directory_ / "TestBad.lua.off"));
}

namespace {
std::string ReadFileText(const std::filesystem::path &path) {
	std::ifstream input(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
}  // namespace

// A save the registry does not take (here: a broken file next to it) must leave the disk as it
// was, so the file never differs from what the server runs.
TEST_F(LuaManualRegistryTest, SaveThatRegistryRejectsLeavesFileAsItWas) {
	const std::string v1 = "return function(ctx) return true end\n";
	const std::string v2 = "return function(ctx) return false end\n";
	Write("TestSaved.lua", v1);
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));
	Write("TestBroken.lua", "return function(ctx) if then end\n");

	const auto changed = spells::SaveAndReloadLuaSpellHandler("TestSaved", v2, directory_);
	EXPECT_FALSE(changed.success);
	EXPECT_NE(std::string::npos, changed.error.find("файл не изменен")) << changed.error;
	EXPECT_EQ(v1, ReadFileText(directory_ / "TestSaved.lua"));

	const auto fresh = spells::SaveAndReloadLuaSpellHandler("TestFresh", v1, directory_);
	EXPECT_FALSE(fresh.success);
	EXPECT_FALSE(std::filesystem::exists(directory_ / "TestFresh.lua"));
	EXPECT_EQ(std::vector<std::string>{"TestSaved"}, lua_scripting::LuaScriptEngine::SpellHandlerNames());

	std::filesystem::remove(directory_ / "TestBroken.lua");
	const auto saved = spells::SaveAndReloadLuaSpellHandler("TestSaved", v2, directory_);
	ASSERT_TRUE(saved.success) << saved.error;
	EXPECT_EQ(v2, ReadFileText(directory_ / "TestSaved.lua"));
}

// A broken .lua must not hold back a spells.xml reload: the live registry stays and its names
// are what <manual_cast> is checked against.
TEST_F(LuaManualRegistryTest, SpellsReloadKeepsLiveLuaRegistryWhenDirectoryIsBroken) {
	Write("TestLive.lua", "return function(ctx) return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	Write("TestNew.lua", "return function(ctx) return true end\n");
	Write("TestBroken.lua", "return function(ctx) if then end\n");
	const auto kept = spells::PrepareLuaRegistryForSpellsReload(directory_);
	EXPECT_FALSE(kept.rebuilt);
	EXPECT_EQ(std::vector<std::string>{"TestLive"}, kept.handler_names);

	std::filesystem::remove(directory_ / "TestBroken.lua");
	const auto rebuilt = spells::PrepareLuaRegistryForSpellsReload(directory_);
	EXPECT_TRUE(rebuilt.rebuilt);
	EXPECT_EQ((std::vector<std::string>{"TestLive", "TestNew"}), rebuilt.handler_names);
	// Preparing does not commit: Reload commits only after the XML is accepted.
	EXPECT_EQ(std::vector<std::string>{"TestLive"}, lua_scripting::LuaScriptEngine::SpellHandlerNames());
}

TEST_F(LuaManualRegistryTest, RuntimeErrorCarriesLuaErrorText) {
	Write("TestBoom.lua", "return function(ctx) error(\"boom-marker\") end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	lua_scripting::LuaSpellContext ctx;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("TestBoom", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
	EXPECT_NE(std::string::npos, result.error.find("boom-marker")) << result.error;
}

TEST(LuaRuntimeErrorThrottle, ReportsEachHandlerOncePerInterval) {
	LuaRuntimeErrorThrottle throttle;
	const auto start = LuaRuntimeErrorThrottle::Clock::time_point{} + std::chrono::hours(1);
	EXPECT_TRUE(throttle.Allow("SpellA", start));
	EXPECT_FALSE(throttle.Allow("SpellA", start + std::chrono::seconds(59)));
	EXPECT_TRUE(throttle.Allow("SpellB", start + std::chrono::seconds(1)));
	EXPECT_TRUE(throttle.Allow("SpellA", start + LuaRuntimeErrorThrottle::kInterval));
	EXPECT_FALSE(throttle.Allow("SpellA", start + LuaRuntimeErrorThrottle::kInterval + std::chrono::seconds(1)));
}

TEST(LuaCasterErrorNotice, TellsEachCasterOncePerPulse) {
	LuaCasterErrorNotice notice;
	EXPECT_TRUE(notice.Allow(1, 100));
	EXPECT_FALSE(notice.Allow(1, 100));	// следующая цель того же площадного каста
	EXPECT_TRUE(notice.Allow(2, 100));
	EXPECT_TRUE(notice.Allow(1, 101));	// новый каст
	EXPECT_FALSE(notice.Allow(1, 101));
}

TEST_F(LuaManualRegistryTest, CompilesCachesAndExecutesHandler) {
	Write("TestSuccess.lua", "return function(ctx) return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	ASSERT_EQ(std::vector<std::string>{"TestSuccess"}, loaded.handler_names);
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));
	EXPECT_EQ(std::vector<std::string>{"TestSuccess"},
			lua_scripting::LuaScriptEngine::SpellHandlerNames());
	EXPECT_TRUE(IsManualHandlerRegistered("TestSuccess"));
	EXPECT_TRUE(IsManualHandlerRegistered("SpellCreateWater"));
	std::filesystem::remove(directory_ / "TestSuccess.lua");

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("TestSuccess", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, LuaHandlerTakesPriorityOverSameNamedCppHandler) {
	Write("SpellCreateWater.lua", "return function(ctx) return false end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	ActionContext ctx(nullptr, ESpell::kUndefined, 0, {});
	const auto result = LuaManualDispatcher::Run("SpellCreateWater", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kBreak, result.stage_result);
}

TEST_F(LuaManualRegistryTest, PilotCanBeHotReloadedAndRemovedForFallback) {
	Write("SpellCreateWater.lua", "return function(ctx) return false end\n");
	auto first = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(first.success) << first.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(first.candidate));
	ActionContext ctx(nullptr, ESpell::kCreateWater, 0, {});
	auto result = LuaManualDispatcher::Run("SpellCreateWater", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kBreak, result.stage_result);

	Write("SpellCreateWater.lua", "return function(ctx) return true end\n");
	auto second = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(second.success) << second.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(second.candidate));
	result = LuaManualDispatcher::Run("SpellCreateWater", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kSuccess, result.stage_result);

	std::filesystem::remove(directory_ / "SpellCreateWater.lua");
	auto empty = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(empty.success) << empty.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(empty.candidate));
	result = LuaManualDispatcher::Run("SpellCreateWater", ctx);
	EXPECT_EQ(ELuaManualStatus::kNotFound, result.status);
	EXPECT_EQ(EStageResult::kSuccess, RunCppManualHandler("SpellCreateWater", ctx));
}

TEST_F(LuaManualRegistryTest, ExposesSpellContextAndReturnsValidatedOutputs) {
	Write("ContextAbi.lua", R"(
return function(ctx)
	if ctx.spellId ~= 17 or ctx.level ~= 23 or ctx.baseLevel ~= 19 then return false end
	if ctx.argument ~= "test argument" or ctx.potency ~= 42.5 then return false end
	if ctx.areaCoefficient ~= 0.75 or ctx.isEntryAction ~= false then return false end
	if not ctx.event.valid or ctx.event.trigger ~= 4 or ctx.event.amount ~= 91 then return false end
	if ctx.event.skill ~= 8 or ctx.event.pointsCategory ~= 3 then return false end
	if ctx.caster ~= nil or ctx.cvict ~= nil or ctx.ovict ~= nil or ctx.rvict ~= nil then return false end
	ctx.tickDuration = 7
	ctx.triggerReturn = 0
	return "success"
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	lua_scripting::LuaSpellContext ctx;
	ctx.spell_id = 17;
	ctx.level = 23;
	ctx.base_level = 19;
	ctx.argument = "test argument";
	ctx.potency = 42.5;
	ctx.area_coefficient = 0.75;
	ctx.is_entry_action = false;
	ctx.event = {true, 4, 91, 0, 8, 0, 3};
	ctx.tick_duration = 2;
	ctx.trigger_return = 1;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("ContextAbi", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(7, result.tick_duration);
	ASSERT_TRUE(result.trigger_return);
	EXPECT_EQ(0, *result.trigger_return);
}

TEST_F(LuaManualRegistryTest, AppliesSpellContextOutputsBackToActionContext) {
	Write("ContextOutputs.lua", R"(
return function(ctx)
	if ctx.argument ~= "dispatcher argument" then return false end
	if ctx.caster.uid ~= 73011 or ctx.cvict.uid ~= 73012 then return false end
	if ctx.spellId ~= 17 or ctx.level ~= 23 or ctx.baseLevel ~= 19 then return false end
	if ctx.potency ~= 12.5 or ctx.areaCoefficient ~= 0.75 or ctx.isEntryAction ~= false then return false end
	if not ctx.event.valid or ctx.event.amount ~= 91 or ctx.event.actor.uid ~= 73012 then return false end
	ctx.tickDuration = 9
	ctx.triggerReturn = nil
	return "break"
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(73011, "DispatcherCaster");
	auto *target = MakeCharacter(73012, "DispatcherTarget");
	RollResult potency;
	potency.skill_coeff = 10.0;
	potency.stat_coeff = 2.5;
	ActionContext ctx(caster, static_cast<ESpell>(17), 19, potency);
	ctx.cvict = target;
	ctx.level = 23;
	ctx.area_coeff = 0.75;
	ctx.is_entry_action = false;
	ctx.SetArgument("dispatcher argument");
	ctx.SetTickDuration(2);
	ctx.SetTriggerReturn(1);
	EventContext event;
	event.trigger = talents_actions::EActionTrigger::kPostHit;
	event.amount = 91;
	event.actor = target;
	ctx.SetEvent(event);
	const auto result = LuaManualDispatcher::Run("ContextOutputs", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kBreak, result.stage_result);
	EXPECT_EQ(9, ctx.GetTickDuration());
	EXPECT_FALSE(ctx.GetTriggerReturn());
}

TEST_F(LuaManualRegistryTest, PreservesZeroTriggerReturnThroughDispatcher) {
	Write("ZeroTriggerReturn.lua", R"(
return function(ctx)
	ctx.triggerReturn = 0
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	ActionContext ctx(nullptr, ESpell::kUndefined, 5, {});
	const auto result = LuaManualDispatcher::Run("ZeroTriggerReturn", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	ASSERT_TRUE(ctx.GetTriggerReturn());
	EXPECT_EQ(0, *ctx.GetTriggerReturn());
}

TEST_F(LuaManualRegistryTest, RuntimeErrorDoesNotApplyPartialOutputs) {
	Write("PartialOutputs.lua", R"(
return function(ctx)
	ctx.tickDuration = 7
	ctx.triggerReturn = 0
	error("after outputs")
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	ActionContext ctx(nullptr, ESpell::kUndefined, 5, {});
	ctx.SetTickDuration(2);
	ctx.SetTriggerReturn(1);
	const auto result = LuaManualDispatcher::Run("PartialOutputs", ctx);
	EXPECT_EQ(ELuaManualStatus::kRuntimeError, result.status);
	EXPECT_EQ(2, ctx.GetTickDuration());
	ASSERT_TRUE(ctx.GetTriggerReturn());
	EXPECT_EQ(1, *ctx.GetTriggerReturn());
}

// Lua operations find characters by uid like the engine's find_char: only through the uid index (a
// stale uid must not cost a walk over the whole world), and never one already taken out of its room.
TEST_F(LuaManualRegistryTest, RuntimeCharacterLookupMatchesFindChar) {
	Write("LookupCaster.lua", "return function(ctx) ctx:lookAtRoom(\"caster\") return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto run_for = [](CharData *caster) {
		ActionContext ctx(caster, ESpell::kUndefined, 10, {});
		return LuaManualDispatcher::Run("LookupCaster", ctx).status;
	};

	auto *indexed = MakeCharacter(75401, "IndexedCaster");
	EXPECT_EQ(ELuaManualStatus::kExecuted, run_for(indexed));

	// Still in character_list but gone from the index (extracted): not found, no fallback scan.
	auto *unindexed = MakeCharacter(75402, "UnindexedCaster");
	chardata_by_uid.erase(unindexed->get_uid());
	EXPECT_EQ(ELuaManualStatus::kRuntimeError, run_for(unindexed));

	indexed->set_purged(true);
	EXPECT_EQ(ELuaManualStatus::kRuntimeError, run_for(indexed));
	indexed->set_purged(false);

	// Taken out of its room but still in the index and the lists (a killed character before the end
	// of the pulse): not found.
	RemoveCharFromRoom(indexed);
	EXPECT_EQ(ELuaManualStatus::kRuntimeError, run_for(indexed));
}

// A cast has one instruction budget: a handler nested in another (here through castAreaInRoom) spends
// the outer handler's budget instead of getting a fresh one at each nesting level.
TEST_F(LuaManualRegistryTest, NestedHandlerSharesOuterInstructionBudget) {
	// Both burn ctx.tickDuration loop iterations; the outer one then casts the inner one.
	Write("BurnInner.lua", R"(
return function(ctx)
  local x = 0
  for i = 1, ctx.tickDuration do x = x + i end
  return true
end
)");
	Write("BurnOuter.lua", R"(
return function(ctx)
  local x = 0
  for i = 1, ctx.tickDuration do x = x + i end
  ctx:castAreaInRoom("inner", 1)
  return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto run_inner = [](int iterations) {
		lua_scripting::LuaSpellContext ctx;
		ctx.tick_duration = iterations;
		return lua_scripting::LuaScriptEngine::RunSpellHandler("BurnInner", ctx).status;
	};
	// Find how many iterations one handler gets on its own, so the test does not depend on how many
	// VM instructions an iteration costs.
	int fits = 1000;
	int fails = 10000000;
	ASSERT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, run_inner(fits));
	ASSERT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, run_inner(fails));
	while (fails - fits > fits / 50) {
		const int middle = fits + (fails - fits) / 2;
		(run_inner(middle) == lua_scripting::ELuaSpellHandlerStatus::kExecuted ? fits : fails) = middle;
	}
	// Each handler alone fits; together they do not.
	const int share = fits * 7 / 10;
	ASSERT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, run_inner(share));

	std::optional<lua_scripting::ELuaSpellHandlerStatus> inner_status;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->cast_area_in_room = [&](std::string_view, int) -> std::optional<bool> {
		inner_status = run_inner(share);
		return true;
	};
	lua_scripting::LuaSpellContext outer_ctx;
	outer_ctx.tick_duration = share;
	outer_ctx.operations = operations;
	lua_scripting::LuaScriptEngine::RunSpellHandler("BurnOuter", outer_ctx);
	ASSERT_TRUE(inner_status.has_value());
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, *inner_status);
}

TEST_F(LuaManualRegistryTest, RetainedContextDoesNotReferenceExpiredStackState) {
	// `saved` is a global of the handler's environment, so it outlives the cast (a file-level local
	// does not: the body runs anew on every cast).
	Write("RetainedContext.lua", R"(
if saved then
  saved.tickDuration = 12
end
saved = ctx
return true
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	lua_scripting::LuaSpellContext first_ctx;
	first_ctx.tick_duration = 3;
	const auto first = lua_scripting::LuaScriptEngine::RunSpellHandler("RetainedContext", first_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, first.status);
	EXPECT_EQ(3, first.tick_duration);

	lua_scripting::LuaSpellContext second_ctx;
	second_ctx.tick_duration = 4;
	const auto second = lua_scripting::LuaScriptEngine::RunSpellHandler("RetainedContext", second_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, second.status);
	EXPECT_EQ(4, second.tick_duration);
}

TEST_F(LuaManualRegistryTest, RunsSpellStagesInLuaOrderAndMapsBreak) {
	Write("StageOrder.lua", R"(
return function(ctx)
	if ctx:runDamage() ~= "success" then return false end
	if ctx:runUnaffects() ~= "success" then return false end
	if ctx:runAffects() == "break" then
		ctx:setStageResult("break")
		ctx:setStageResult("success")
		return "success"
	end
	ctx:runPoints()
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	std::vector<lua_scripting::ELuaSpellStage> stages;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->run_stage = [&stages](lua_scripting::ELuaSpellStage stage, long uid) {
		EXPECT_EQ(75001, uid);
		stages.push_back(stage);
		return stage == lua_scripting::ELuaSpellStage::kAffects
				? std::optional{lua_scripting::ELuaSpellStageResult::kBreak}
				: std::optional{lua_scripting::ELuaSpellStageResult::kSuccess};
	};
	lua_scripting::LuaSpellContext ctx;
	ctx.cvict_uid = 75001;
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("StageOrder", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_FALSE(result.success);
	EXPECT_EQ((std::vector<lua_scripting::ELuaSpellStage>{
			lua_scripting::ELuaSpellStage::kDamage,
			lua_scripting::ELuaSpellStage::kUnaffects,
			lua_scripting::ELuaSpellStage::kAffects}), stages);
}

TEST_F(LuaManualRegistryTest, ExposesMessagingSavingAndPkPrimitives) {
	Write("CommonApis.lua", R"(
return function(ctx)
	if not ctx:sendSpellMessage("kCustomMsgOne", "caster") then return false end
	if not ctx:spellAct("kItemCreatedToChar", "caster", "cvict", nil) then return false end
	if not ctx:saving("cvict", "kWill", 7) then return false end
	return ctx:pkActionType("cvict") == "revenge"
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->send_spell_message = [](std::string_view key, long uid) {
		return key == "kCustomMsgOne" && uid == 75011;
	};
	operations->spell_act = [](std::string_view key, long actor, long target, std::uint64_t object, bool, bool,
			std::string_view) {
		return key == "kItemCreatedToChar" && actor == 75011 && target == 75012 && object == 0;
	};
	operations->saving = [](long uid, std::string_view saving, int modifier) -> std::optional<bool> {
		return uid == 75012 && saving == "kWill" && modifier == 7 ? std::optional{true} : std::nullopt;
	};
	operations->pk_action_type = [](long uid) -> std::optional<int> {
		return uid == 75012 ? std::optional{2} : std::nullopt;
	};
	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = 75011;
	ctx.cvict_uid = 75012;
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("CommonApis", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, PilotCreateWaterMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	ASSERT_EQ((std::vector<std::string>{
			"HandleThunderstormTick", "SpellAnimateDead", "SpellCharm", "SpellControlWeather",
			"SpellCreateWater", "SpellEnergydrain", "SpellFear", "SpellFullIdentify", "SpellHolystrike",
			"SpellIdentify", "SpellLocateObject", "SpellMentalShadow", "SpellPortal", "SpellRecall",
			"SpellRelocate", "SpellResurrection", "SpellSummon", "SpellTeleport", "SummonTutelar"}),
			loaded.handler_names);
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75101, "PilotCaster");
	auto *target = MakeCharacter(75102, "PilotTarget");
	auto *object = MakeObject();
	object->set_type(EObjType::kLiquidContainer);
	object->set_val(0, 10);
	object->set_val(1, 3);
	object->set_val(2, LIQ_WATER);
	object->set_weight(4);
	GET_COND(target, condition::kThirst) = 31;

	int lua_amount = 3;
	int lua_liquid = LIQ_WATER;
	int lua_weight = 4;
	int lua_thirst = 31;
	bool filled = false;
	bool thirst_reset = false;
	bool fill_message = false;
	bool thirst_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->drink_container = [object, &lua_amount, &lua_liquid](std::uint64_t id)
			-> std::optional<lua_scripting::LuaDrinkContainerState> {
		EXPECT_EQ(static_cast<std::uint64_t>(object->get_uid()), id);
		return lua_scripting::LuaDrinkContainerState{10, lua_amount, lua_liquid, lua_liquid == LIQ_WATER};
	};
	operations->fill_drink_container = [object, &filled, &lua_amount, &lua_liquid, &lua_weight, &fill_message](
			std::uint64_t id, std::string_view liquid, int amount, bool announce) {
		fill_message = announce;
		filled = id == static_cast<std::uint64_t>(object->get_uid())
				&& liquid == "water" && amount == 7;
		if (filled) {
			lua_amount += amount;
			lua_liquid = LIQ_WATER;
			lua_weight += amount;
		}
		return filled;
	};
	operations->set_thirst = [target, &thirst_reset, &lua_thirst](long uid, int value) {
		thirst_reset = uid == target->get_uid() && value == 0;
		if (thirst_reset) lua_thirst = value;
		return thirst_reset;
	};
	operations->send_spell_message = [caster, target, &thirst_message](std::string_view key, long uid) {
		if (key == "kThirstToVict" && uid == target->get_uid()) {
			thirst_message = true;
			return true;
		}
		return key == "kItemCreationFailToChar" && uid == caster->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = target->get_uid();
	ctx.ovict_id = object->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellCreateWater", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(filled);
	EXPECT_TRUE(fill_message);
	EXPECT_TRUE(thirst_reset);
	EXPECT_TRUE(thirst_message);
	EXPECT_EQ(10, lua_amount);
	EXPECT_EQ(LIQ_WATER, lua_liquid);
	EXPECT_EQ(11, lua_weight);
	EXPECT_EQ(0, lua_thirst);
}

TEST_F(LuaManualRegistryTest, PilotCreateWaterRejectsMixedLiquidBeforeThirst) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75121, "MixedLiquidCaster");
	auto *target = MakeCharacter(75122, "MixedLiquidTarget");
	auto *object = MakeObject();
	bool failure_message = false;
	bool mutated = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->drink_container = [](std::uint64_t)
			-> std::optional<lua_scripting::LuaDrinkContainerState> {
		return lua_scripting::LuaDrinkContainerState{10, 2, LIQ_BEER, false};
	};
	operations->send_spell_message = [caster, &failure_message](std::string_view key, long uid) {
		failure_message = key == "kItemCreationFailToChar" && uid == caster->get_uid();
		return failure_message;
	};
	operations->fill_drink_container = [&mutated](std::uint64_t, std::string_view, int, bool) {
		mutated = true;
		return true;
	};
	operations->set_thirst = [&mutated](long, int) {
		mutated = true;
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = target->get_uid();
	ctx.ovict_id = object->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellCreateWater", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(failure_message);
	EXPECT_FALSE(mutated);
}

TEST_F(LuaManualRegistryTest, ManualHandlersCanBeHotReloadedAndRemoved) {
	for (const auto *name : {"SpellIdentify", "SpellFullIdentify", "SpellFear", "SpellEnergydrain",
			"SpellTeleport", "SpellRecall", "SpellRelocate", "SpellControlWeather", "SpellPortal",
			"SpellSummon", "SpellLocateObject", "SpellAnimateDead", "SpellResurrection",
			"SpellMentalShadow", "SummonTutelar", "SpellHolystrike", "SpellCharm"}) {
		const auto file = std::string(name) + ".lua";
		Write(file, "return function(ctx) return false end\n");
		auto first = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
		ASSERT_TRUE(first.success) << first.error;
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(first.candidate));
		auto result = lua_scripting::LuaScriptEngine::RunSpellHandler(name, {});
		EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status) << name;
		EXPECT_FALSE(result.success) << name;

		Write(file, "return function(ctx) return true end\n");
		auto second = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
		ASSERT_TRUE(second.success) << second.error;
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(second.candidate));
		result = lua_scripting::LuaScriptEngine::RunSpellHandler(name, {});
		EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status) << name;
		EXPECT_TRUE(result.success) << name;

		std::filesystem::remove(directory_ / file);
		auto removed = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
		ASSERT_TRUE(removed.success) << removed.error;
		lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(removed.candidate));
		result = lua_scripting::LuaScriptEngine::RunSpellHandler(name, {});
		EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kNotFound, result.status) << name;
	}
}

TEST_F(LuaManualRegistryTest, IdentifyHandlersMatchCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75201, "IdentifyCaster");
	caster->set_level(3);
	auto *object = MakeObject();
	int object_power = 0;
	int character_power = 0;
	bool wrong_target = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->identify_object = [object, &object_power](std::uint64_t id, int power) {
		object_power = id == static_cast<std::uint64_t>(object->get_uid()) ? power : -1;
		return object_power >= 0;
	};
	operations->identify_character = [caster, &character_power](long uid, int power) {
		character_power = uid == caster->get_uid() ? power : -1;
		return character_power >= 0;
	};
	operations->tester_identify_character = [](long) -> std::optional<bool> { return false; };
	operations->send_spell_message = [caster, &wrong_target](std::string_view key, long uid) {
		wrong_target = key == "kWrongTarget" && uid == caster->get_uid();
		return wrong_target;
	};

	lua_scripting::LuaSpellContext object_ctx;
	object_ctx.caster_uid = caster->get_uid();
	object_ctx.ovict_id = object->get_uid();
	object_ctx.operations = operations;
	auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellIdentify", object_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(100, object_power);

	result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellFullIdentify", object_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(400, object_power);

	lua_scripting::LuaSpellContext character_ctx;
	character_ctx.caster_uid = caster->get_uid();
	character_ctx.cvict_uid = caster->get_uid();
	character_ctx.operations = operations;
	result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellIdentify", character_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(100, character_power);

	result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellFullIdentify", character_ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(wrong_target);
}

TEST_F(LuaManualRegistryTest, FearMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75211, "FearCaster");
	auto *target = MakeCharacter(75212, "FearTarget");
	bool pk_checked = false;
	bool fled = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->pk_agro_action = [target, &pk_checked](long uid) -> std::optional<bool> {
		pk_checked = uid == target->get_uid();
		return pk_checked;
	};
	operations->anti_saving_modifier = [target](long uid) -> std::optional<int> {
		return uid == target->get_uid() ? std::optional{37} : std::nullopt;
	};
	operations->fear_immune = [target](long uid) -> std::optional<bool> {
		return uid == target->get_uid() ? std::optional{false} : std::nullopt;
	};
	operations->saving = [target](long uid, std::string_view saving, int modifier) -> std::optional<bool> {
		return uid == target->get_uid() && saving == "kWill" && modifier == 37
				? std::optional{false} : std::nullopt;
	};
	operations->flee = [target, &fled](long uid) {
		fled = uid == target->get_uid();
		return fled;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = target->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellFear", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(pk_checked);
	EXPECT_TRUE(fled);
}

TEST_F(LuaManualRegistryTest, EnergyDrainMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75221, "DrainCaster");
	auto *target = MakeCharacter(75222, "DrainTarget");
	bool forgotten = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->pk_agro_action = [target](long uid) -> std::optional<bool> {
		return uid == target->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->anti_saving_modifier = [target](long uid) -> std::optional<int> {
		return uid == target->get_uid() ? std::optional{19} : std::nullopt;
	};
	operations->saving = [target](long uid, std::string_view saving, int modifier) -> std::optional<bool> {
		return uid == target->get_uid() && saving == "kWill" && modifier == 19
				? std::optional{false} : std::nullopt;
	};
	operations->forget_spells = [target, &forgotten](long uid) {
		forgotten = uid == target->get_uid();
		return forgotten;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = target->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellEnergydrain", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(forgotten);
}

TEST_F(LuaManualRegistryTest, SpellActForwardsHideAndArenaFlagsPastNilPlaceholders) {
	// Regression test: explicit nil for target/object used to shift the trailing hide/arena
	// bool arguments off by two.
	Write("SpellActProbe.lua",
			"return function(ctx)\n\tctx:spellAct(\"kCastDisappearToRoom\", ctx.caster, nil, nil, true, true)\n\treturn true\nend\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75999, "SpellActProbeCaster");
	bool captured_hide = false, captured_arena = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->spell_act = [&](std::string_view, long, long, std::uint64_t, bool hide, bool arena, std::string_view) {
		captured_hide = hide;
		captured_arena = arena;
		return true;
	};
	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellActProbe", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(captured_hide);
	EXPECT_TRUE(captured_arena);
}

TEST_F(LuaManualRegistryTest, TeleportMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75301, "TeleportCaster");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->random_zone_room = [caster, &sequence](long uid, int) -> std::optional<int> {
		sequence.emplace_back("randomZoneRoom");
		return uid == caster->get_uid() ? std::optional{9950} : std::nullopt;
	};
	operations->enter_room_allowed = [caster, &sequence](long uid, int room) -> std::optional<bool> {
		sequence.emplace_back("enterRoomAllowed");
		return uid == caster->get_uid() && room == 9950 ? std::optional{true} : std::nullopt;
	};
	operations->spell_act = [caster, &sequence](std::string_view key, long actor, long, std::uint64_t,
			bool hide_invisible, bool arena_listen, std::string_view) {
		if (actor == caster->get_uid()) {
			EXPECT_FALSE(hide_invisible) << key;
			EXPECT_FALSE(arena_listen) << key;
			sequence.emplace_back(key);
		}
		return true;
	};
	operations->move_character = [caster, &sequence](long uid, int room, bool dismount) -> std::optional<bool> {
		EXPECT_TRUE(dismount);
		sequence.emplace_back("moveCharacter");
		return uid == caster->get_uid() && room == 9950 ? std::optional{true} : std::nullopt;
	};
	operations->look_at_room = [caster, &sequence](long uid) {
		sequence.emplace_back("lookAtRoom");
		return uid == caster->get_uid();
	};
	operations->run_greet_triggers = [caster, &sequence](long uid) {
		sequence.emplace_back("runGreetTriggers");
		return uid == caster->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellTeleport", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"randomZoneRoom", "enterRoomAllowed", "kCastDisappearToRoom",
			"moveCharacter", "kCastAppearToRoom", "lookAtRoom", "runGreetTriggers"}), sequence);
}

TEST_F(LuaManualRegistryTest, TeleportStopsWhenEnterTriggerRefuses) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75302, "TeleportBlockedCaster");
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->random_zone_room = [caster](long uid, int) -> std::optional<int> {
		return uid == caster->get_uid() ? std::optional{9951} : std::nullopt;
	};
	operations->enter_room_allowed = [](long, int) -> std::optional<bool> {
		return false;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellTeleport", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, RecallSelfCastMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75311, "RecallSelfCaster");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_at_least_immortal_level = [caster, &sequence](long uid) -> std::optional<bool> {
		sequence.emplace_back("isAtLeastImmortalLevel");
		return uid == caster->get_uid() ? std::optional{false} : std::nullopt;
	};
	operations->recall_load_room = [caster, &sequence](long uid) -> std::optional<int> {
		sequence.emplace_back("recallLoadRoom");
		return uid == caster->get_uid() ? std::optional{3001} : std::nullopt;
	};
	operations->random_zone_room = [caster, &sequence](long uid, int room) -> std::optional<int> {
		sequence.emplace_back("randomZoneRoom");
		return uid == caster->get_uid() && room == 3001 ? std::optional{3002} : std::nullopt;
	};
	operations->recall_enemy_agro_allowed = [caster, &sequence](long uid) -> std::optional<bool> {
		sequence.emplace_back("recallEnemyAgroAllowed");
		return uid == caster->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->enter_room_allowed = [caster, &sequence](long uid, int room) -> std::optional<bool> {
		sequence.emplace_back("enterRoomAllowed");
		return uid == caster->get_uid() && room == 3002 ? std::optional{true} : std::nullopt;
	};
	operations->spell_act = [caster, &sequence](std::string_view key, long actor, long, std::uint64_t,
			bool hide_invisible, bool arena_listen, std::string_view) {
		if (actor == caster->get_uid()) {
			EXPECT_TRUE(hide_invisible) << key;
			EXPECT_EQ(key == "kCastDisappearToRoom", arena_listen) << key;
			sequence.emplace_back(key);
		}
		return true;
	};
	operations->move_character = [caster, &sequence](long uid, int room, bool dismount) -> std::optional<bool> {
		EXPECT_TRUE(dismount);
		sequence.emplace_back("moveCharacter");
		return uid == caster->get_uid() && room == 3002 ? std::optional{true} : std::nullopt;
	};
	operations->look_at_room = [caster, &sequence](long uid) {
		sequence.emplace_back("lookAtRoom");
		return uid == caster->get_uid();
	};
	operations->run_greet_triggers = [caster, &sequence](long uid) {
		sequence.emplace_back("runGreetTriggers");
		return uid == caster->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellRecall", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"isAtLeastImmortalLevel", "recallLoadRoom", "randomZoneRoom",
			"recallEnemyAgroAllowed", "enterRoomAllowed", "kCastDisappearToRoom", "moveCharacter",
			"kCastAppearToRoom", "lookAtRoom", "runGreetTriggers"}), sequence);
}

TEST_F(LuaManualRegistryTest, RecallRejectsNonGroupPlayerCaster) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75312, "RecallOutsiderCaster");
	auto *victim = MakeCharacter(75313, "RecallOutsiderVictim");
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_at_least_immortal_level = [](long) -> std::optional<bool> {
		return false;
	};
	operations->same_group = [](long, long) -> std::optional<bool> {
		return false;
	};
	operations->is_autonomous_npc = [caster](long uid) -> std::optional<bool> {
		return uid == caster->get_uid() ? std::optional{false} : std::nullopt;
	};
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kSummonFail" && uid == caster->get_uid();
		return fail_message;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellRecall", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

TEST_F(LuaManualRegistryTest, RelocateMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75321, "RelocateCaster");
	auto *victim = MakeCharacter(75322, "RelocateVictim");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->relocate_target_room = [victim, &sequence](long uid) -> std::optional<int> {
		sequence.emplace_back("relocateTargetRoom");
		return uid == victim->get_uid() ? std::optional{4002} : std::nullopt;
	};
	operations->enter_room_allowed = [caster, &sequence](long uid, int room) -> std::optional<bool> {
		sequence.emplace_back("enterRoomAllowed");
		return uid == caster->get_uid() && room == 4002 ? std::optional{true} : std::nullopt;
	};
	operations->spell_act = [caster, &sequence](std::string_view key, long actor, long, std::uint64_t,
			bool hide_invisible, bool arena_listen, std::string_view) {
		if (actor == caster->get_uid()) {
			EXPECT_TRUE(hide_invisible) << key;
			EXPECT_FALSE(arena_listen) << key;
			sequence.emplace_back(key);
		}
		return true;
	};
	operations->send_spell_message = [caster, &sequence](std::string_view key, long uid) {
		if (key == "kCustomMsgOne" && uid == caster->get_uid()) sequence.emplace_back(key);
		return true;
	};
	operations->move_character = [caster, &sequence](long uid, int room, bool dismount) -> std::optional<bool> {
		EXPECT_TRUE(dismount);
		sequence.emplace_back("moveCharacter");
		return uid == caster->get_uid() && room == 4002 ? std::optional{true} : std::nullopt;
	};
	operations->look_at_room = [caster, &sequence](long uid) {
		sequence.emplace_back("lookAtRoom");
		return uid == caster->get_uid();
	};
	operations->set_battle_lag = [caster, &sequence](long uid, int pulses) {
		sequence.emplace_back("setBattleLag");
		return uid == caster->get_uid() && pulses == 2;
	};
	operations->run_greet_triggers = [caster, &sequence](long uid) {
		sequence.emplace_back("runGreetTriggers");
		return uid == caster->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellRelocate", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"relocateTargetRoom", "enterRoomAllowed", "kCastDisappearToRoom",
			"kCustomMsgOne", "moveCharacter", "lookAtRoom", "kCastAppearToRoom", "setBattleLag",
			"runGreetTriggers"}), sequence);
}

TEST_F(LuaManualRegistryTest, RelocateSilentlyStopsWithoutVictim) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75323, "RelocateNoVictimCaster");
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellRelocate", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, ControlWeatherMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75331, "WeatherCaster");
	caster->set_level(40);
	const int expected_duration = std::max(GetRealLevel(caster) / 8, 2);
	bool zone_weather_applied = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->resolve_sky_argument = [](std::string_view argument) -> std::optional<int> {
		return argument.empty() ? std::optional{2} : std::nullopt;
	};
	operations->current_month = [] { return 6; };
	operations->roll_precipitation = [](std::string_view flag, int, int, int) {
		return flag == "kWeatherLightrain" ? 4 : 0;
	};
	operations->apply_zone_weather = [&zone_weather_applied, expected_duration](
			int sky_type, int weather_type, int duration, std::string_view message) {
		zone_weather_applied = sky_type == 2 && weather_type == 4 && duration == expected_duration
				&& !message.empty();
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellControlWeather", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(zone_weather_applied);
}

TEST_F(LuaManualRegistryTest, ControlWeatherRejectsUnknownArgument) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75332, "WeatherBadArgCaster");
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->resolve_sky_argument = [](std::string_view) -> std::optional<int> {
		return std::nullopt;
	};
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kNoTarget" && uid == caster->get_uid();
		return fail_message;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.argument = "bogus";
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellControlWeather", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

// HandleThunderstormTick is a room-affect tick, not a spell cast: ctx.spellId stays kUndefined,
// matching how RunRoomCycledAction builds the context.
TEST_F(LuaManualRegistryTest, ThunderstormControlWeatherTickMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75341, "ThunderstormCaster");
	caster->set_level(30);

	bool cast_called = false;
	int observed_level = 0;
	bool sky_set_to_cloudy = false;
	bool message_sent = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->cast_self_spell = [&](std::string_view spell_name, int level) -> std::optional<bool> {
		cast_called = spell_name == "kControlWeather";
		observed_level = level;
		return true;
	};
	operations->set_sky = [&sky_set_to_cloudy](int value) {
		sky_set_to_cloudy = value == 1;
		return true;
	};
	operations->send_room_affect_message = [&message_sent](
			std::string_view spell_name, std::string_view key) -> std::optional<bool> {
		message_sent = spell_name == "kThunderstorm" && key == "kCustomMsgOne";
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.tick_duration = 7;
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("HandleThunderstormTick", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(7, result.tick_duration);
	EXPECT_TRUE(cast_called);
	EXPECT_EQ(GetRealLevel(caster), observed_level);
	EXPECT_TRUE(sky_set_to_cloudy);
	EXPECT_TRUE(message_sent);
}

TEST_F(LuaManualRegistryTest, ThunderstormAbortsWhenControlWeatherFizzlesMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75342, "ThunderstormFizzleCaster");
	caster->set_level(20);

	bool message_sent = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->cast_self_spell = [](std::string_view, int) -> std::optional<bool> {
		return false;
	};
	operations->send_room_affect_message = [&message_sent](
			std::string_view, std::string_view) -> std::optional<bool> {
		message_sent = true;
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.tick_duration = 7;
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("HandleThunderstormTick", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_FALSE(result.success);
	EXPECT_EQ(0, result.tick_duration);
	EXPECT_FALSE(message_sent);
}

TEST_F(LuaManualRegistryTest, ThunderstormAreaTicksCastCorrectSpellsMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75343, "ThunderstormAreaCaster");
	caster->set_level(25);

	const std::vector<std::tuple<int, std::string, std::string>> ticks = {
			{6, "kDeafness", "kCustomMsgTwo"},
			{5, "kColdWind", "kCustomMsgThree"},
			{4, "kAcid", "kCustomMsgFour"},
			{3, "kLightingBolt", "kCustomMsgFive"},
			{2, "kCallLighting", "kCustomMsgSix"},
			{1, "kWhirlwind", "kCustomMsgSeven"},
	};

	for (const auto &[tick, expected_spell, expected_key] : ticks) {
		std::string cast_spell;
		int cast_level = 0;
		std::string sent_key;
		auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
		operations->cast_area_in_room = [&](std::string_view spell_name, int level) -> std::optional<bool> {
			cast_spell = std::string(spell_name);
			cast_level = level;
			return true;
		};
		operations->send_room_affect_message = [&](
				std::string_view, std::string_view key) -> std::optional<bool> {
			sent_key = std::string(key);
			return true;
		};

		lua_scripting::LuaSpellContext ctx;
		ctx.caster_uid = caster->get_uid();
		ctx.tick_duration = tick;
		ctx.operations = operations;
		const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("HandleThunderstormTick", ctx);
		EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status) << "tick=" << tick;
		EXPECT_TRUE(result.success) << "tick=" << tick;
		EXPECT_EQ(expected_spell, cast_spell) << "tick=" << tick;
		EXPECT_EQ(GetRealLevel(caster), cast_level) << "tick=" << tick;
		EXPECT_EQ(expected_key, sent_key) << "tick=" << tick;
	}
}

TEST_F(LuaManualRegistryTest, ThunderstormFinalTickClearsSkyMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75344, "ThunderstormEndCaster");

	bool sky_cleared = false;
	std::string sent_key;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->set_sky = [&sky_cleared](int value) {
		sky_cleared = value == 0;
		return true;
	};
	operations->send_room_affect_message = [&sent_key](
			std::string_view, std::string_view key) -> std::optional<bool> {
		sent_key = std::string(key);
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.tick_duration = 0;
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("HandleThunderstormTick", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(sky_cleared);
	EXPECT_EQ("kCustomMsgEight", sent_key);
}

TEST_F(LuaManualRegistryTest, ThunderstormNoCasterIsNoopMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	// caster_uid left at default (0, no character); no operations stubbed.
	lua_scripting::LuaSpellContext ctx;
	ctx.tick_duration = 7;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("HandleThunderstormTick", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

// Regression: the loop guard used to only start tracking once first called, so a handler could
// cast itself once (A -> A allowed) and a two-hop A -> B -> A cycle went unchecked.
TEST_F(LuaManualRegistryTest, NestedCastRejectsDirectSelfRepeat) {
	Write("SelfCastingHandler.lua", "return function(ctx) return ctx:castSelfSpell(\"kCreateWater\", 10) end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75351, "SelfRepeatCaster");
	ActionContext ctx(caster, ESpell::kCreateWater, 10, {});
	ctx.casting.insert(ESpell::kCreateWater);   // as BuildActionContext seeds for a real top-level cast

	const auto result = LuaManualDispatcher::Run("SelfCastingHandler", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kBreak, result.stage_result);
}

TEST_F(LuaManualRegistryTest, NestedCastRejectsIndirectAncestorTwoHopsUp) {
	// Simulates the "B" step of an A -> B -> A cycle: own spell is kIdentify (B), but casting has
	// already inherited kCreateWater (A) from the outer cast.
	Write("ReentersAncestorHandler.lua",
			"return function(ctx) return ctx:castSelfSpell(\"kCreateWater\", 10) end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75352, "IndirectCycleCaster");
	ActionContext ctx(caster, ESpell::kIdentify, 10, {});
	ctx.casting.insert(ESpell::kCreateWater);   // A: the outer entry spell
	ctx.casting.insert(ESpell::kIdentify);      // B: this handler's own spell

	const auto result = LuaManualDispatcher::Run("ReentersAncestorHandler", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kBreak, result.stage_result);
}

TEST_F(LuaManualRegistryTest, PortalOpensGateForGroupMemberMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75341, "PortalCaster");
	auto *victim = MakeCharacter(75342, "PortalVictim");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_summonable = [](long) -> std::optional<bool> { return false; };
	operations->same_group = [caster, victim, &sequence](long a, long b) -> std::optional<bool> {
		sequence.emplace_back("sameGroup");
		return a == caster->get_uid() && b == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->remort = [](long) -> std::optional<int> { return 9; };
	operations->portal_target_room = [victim, &sequence](long uid) -> std::optional<int> {
		sequence.emplace_back("portalTargetRoom");
		return uid == victim->get_uid() ? std::optional{5002} : std::nullopt;
	};
	operations->pk_action_type_summon = [victim, &sequence](long uid) -> std::optional<std::string> {
		sequence.emplace_back("pkActionTypeSummon");
		return uid == victim->get_uid() ? std::optional<std::string>{"none"} : std::nullopt;
	};
	operations->is_godscursed = [](long) -> std::optional<bool> { return false; };
	operations->is_charmice = [](long) -> std::optional<bool> { return false; };
	operations->open_portal = [victim, &sequence](long uid, bool pk_portal) -> std::optional<bool> {
		sequence.emplace_back("openPortal");
		return uid == victim->get_uid() && !pk_portal ? std::optional{true} : std::nullopt;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellPortal", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"portalTargetRoom", "pkActionTypeSummon", "sameGroup", "openPortal"}),
			sequence);
}

TEST_F(LuaManualRegistryTest, PortalRejectsHigherLevelNonSummonableSoloVictim) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75343, "PortalLowCaster");
	auto *victim = MakeCharacter(75344, "PortalHighVictim");
	victim->set_level(50);
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_summonable = [](long) -> std::optional<bool> { return false; };
	operations->same_group = [](long, long) -> std::optional<bool> { return false; };
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kSummonFail" && uid == caster->get_uid();
		return fail_message;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellPortal", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

TEST_F(LuaManualRegistryTest, PortalIncrementsPkRevengeBeforeOpeningOnFightAction) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75345, "PortalPkCaster");
	auto *victim = MakeCharacter(75346, "PortalPkVictim");
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_summonable = [](long) -> std::optional<bool> { return true; };
	operations->same_group = [](long, long) -> std::optional<bool> { return false; };
	operations->remort = [](long) -> std::optional<int> { return 9; };
	operations->portal_target_room = [victim](long uid) -> std::optional<int> {
		return uid == victim->get_uid() ? std::optional{5010} : std::nullopt;
	};
	operations->pk_action_type_summon = [victim](long uid) -> std::optional<std::string> {
		return uid == victim->get_uid() ? std::optional<std::string>{"fight"} : std::nullopt;
	};
	operations->is_godscursed = [](long) -> std::optional<bool> { return false; };
	operations->is_charmice = [](long) -> std::optional<bool> { return false; };
	operations->increment_pk_revenge = [victim, &sequence](long uid) -> std::optional<bool> {
		sequence.emplace_back("incrementPkRevenge");
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->open_portal = [victim, &sequence](long uid, bool pk_portal) -> std::optional<bool> {
		sequence.emplace_back("openPortal");
		return uid == victim->get_uid() && pk_portal ? std::optional{true} : std::nullopt;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellPortal", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"incrementPkRevenge", "openPortal"}), sequence);
}

TEST_F(LuaManualRegistryTest, PortalSendsRawTextWhenTargetingOwnRoom) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75347, "PortalSelfCaster");
	auto *victim = MakeCharacter(75348, "PortalSelfVictim");
	bool sent_raw = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_summonable = [](long) -> std::optional<bool> { return false; };
	operations->same_group = [](long, long) -> std::optional<bool> { return true; };
	operations->remort = [](long) -> std::optional<int> { return 9; };
	operations->portal_target_room = [](long) -> std::optional<int> {
		// The caster stands in the fixture's test room: a portal there is the
		// "casting a portal to your own room" short-circuit.
		return std::optional{static_cast<int>(kTestRoomVnum)};
	};
	operations->send_raw_text = [caster, &sent_raw](std::string_view text, long uid) {
		sent_raw = uid == caster->get_uid() && !text.empty();
		return sent_raw;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellPortal", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(sent_raw);
}

TEST_F(LuaManualRegistryTest, SummonMovesVictimForGroupMemberMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75351, "SummonCaster");
	auto *victim = MakeCharacter(75352, "SummonVictim");
	victim->SetPosition(EPosition::kStand);
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->has_descriptor = [victim](long uid) -> std::optional<bool> {
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->has_valid_room = [](long) -> std::optional<bool> { return true; };
	operations->is_summonable = [](long) -> std::optional<bool> { return false; };
	operations->same_group = [](long, long) -> std::optional<bool> { return true; };
	operations->is_no_rentable = [](long) -> std::optional<bool> { return false; };
	operations->has_enemy = [](long) -> std::optional<bool> { return false; };
	operations->get_wait = [](long) -> std::optional<int> { return 0; };
	operations->summon_rooms_check = [caster, victim, &sequence](long a, long b) -> std::optional<std::string> {
		sequence.emplace_back("summonRoomsCheck");
		return a == caster->get_uid() && b == victim->get_uid()
				? std::optional<std::string>{"ok"} : std::nullopt;
	};
	operations->enter_room_allowed = [caster, &sequence](long uid, int) -> std::optional<bool> {
		sequence.emplace_back("enterRoomAllowed");
		return uid == caster->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->spell_act = [caster, victim, &sequence](std::string_view key, long actor, long, std::uint64_t,
			bool, bool, std::string_view) {
		if (actor == caster->get_uid() || actor == victim->get_uid()) sequence.emplace_back(key);
		return true;
	};
	operations->move_character = [victim, &sequence](long uid, int, bool dismount) -> std::optional<bool> {
		EXPECT_FALSE(dismount);
		sequence.emplace_back("moveCharacter");
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->prepare_summon_arrival = [victim, &sequence](long uid) -> std::optional<bool> {
		sequence.emplace_back("prepareSummonArrival");
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->finish_summon_arrival = [victim, &sequence](long uid, int) -> std::optional<bool> {
		sequence.emplace_back("finishSummonArrival");
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->run_greet_triggers = [victim, &sequence](long uid) {
		sequence.emplace_back("runGreetTriggers");
		return uid == victim->get_uid();
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellSummon", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"summonRoomsCheck", "enterRoomAllowed", "kCastDisappearToRoom",
			"moveCharacter", "prepareSummonArrival", "kCastAppearToRoom", "kCustomMsgTwo",
			"finishSummonArrival", "runGreetTriggers"}), sequence);
}

TEST_F(LuaManualRegistryTest, SummonRejectsWhenBothCasterAndVictimAreNpcs) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75353, "SummonNpcCaster");
	caster->SetNpcAttribute(true);
	auto *victim = MakeCharacter(75354, "SummonNpcVictim");
	victim->SetNpcAttribute(true);
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->send_to_testers = [](std::string_view text) { return text == "Да ты МОБ!!!!!"; };
	operations->has_descriptor = [](long) -> std::optional<bool> { return true; };
	operations->has_valid_room = [](long) -> std::optional<bool> { return true; };
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kSummonFail" && uid == caster->get_uid();
		return fail_message;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellSummon", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

TEST_F(LuaManualRegistryTest, SummonRejectsCharmieNotMasteredByCaster) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75355, "SummonOutsiderCaster");
	auto *victim = MakeCharacter(75356, "SummonUnownedCharmie");
	victim->SetNpcAttribute(true);
	bool fail_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->send_to_testers = [](std::string_view text) { return text == "Чармис не ваш"; };
	operations->has_descriptor = [](long) -> std::optional<bool> { return true; };
	operations->has_valid_room = [](long) -> std::optional<bool> { return true; };
	operations->master_uid = [](long) -> std::optional<long> { return std::nullopt; };
	operations->send_spell_message = [caster, &fail_message](std::string_view key, long uid) {
		fail_message = key == "kSummonFail" && uid == caster->get_uid();
		return fail_message;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellSummon", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(fail_message);
}

TEST_F(LuaManualRegistryTest, SummonSendsNoticeForNpcCasterBlockedRoom) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75357, "SummonNoticeNpcCaster");
	caster->SetNpcAttribute(true);
	auto *victim = MakeCharacter(75358, "SummonNoticeVictim");
	bool notice_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->has_descriptor = [](long) -> std::optional<bool> { return true; };
	operations->has_valid_room = [](long) -> std::optional<bool> { return true; };
	operations->is_charmice = [](long) -> std::optional<bool> { return false; };
	operations->get_wait = [](long) -> std::optional<int> { return 0; };
	operations->summon_rooms_check = [](long, long) -> std::optional<std::string> {
		return std::optional<std::string>{"notice"};
	};
	operations->send_spell_message = [caster, &notice_message](std::string_view key, long uid) {
		notice_message = key == "kCustomMsgOne" && uid == caster->get_uid();
		return notice_message;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellSummon", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(notice_message);
}

TEST_F(LuaManualRegistryTest, LocateObjectSendsMatchesWithoutScanningClanChestsTwice) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75401, "LocateCaster");
	auto *object = MakeObject();
	std::vector<std::string> sent;
	bool clan_chest_called = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->locate_object_candidates = [](std::string_view, int, int)
			-> std::optional<lua_scripting::LuaLocateObjectResult> {
		lua_scripting::LuaLocateObjectResult out;
		out.candidates = {{"first item found\r\n", false, false}, {"second item found\r\n", false, false}};
		out.remaining_budget = 3;
		return out;
	};
	operations->locate_clan_chest_candidates = [&clan_chest_called](std::string_view, int, int budget)
			-> std::optional<lua_scripting::LuaLocateChestResult> {
		clan_chest_called = true;
		lua_scripting::LuaLocateChestResult out;
		out.remaining_budget = budget;
		return out;
	};
	operations->send_raw_text = [caster, &sent](std::string_view text, long uid) {
		if (uid == caster->get_uid()) sent.emplace_back(text);
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = object->get_uid();
	ctx.level = 5;
	ctx.argument = "sword";
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellLocateObject", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"first item found\r\n", "second item found\r\n"}), sent);
	EXPECT_FALSE(clan_chest_called);
}

TEST_F(LuaManualRegistryTest, LocateObjectSendsCustomMsgOneWhenNothingFound) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75403, "LocateNothingCaster");
	auto *object = MakeObject();
	bool nothing_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->locate_object_candidates = [](std::string_view, int, int budget)
			-> std::optional<lua_scripting::LuaLocateObjectResult> {
		lua_scripting::LuaLocateObjectResult out;
		out.matched = 1;
		out.remaining_budget = budget;
		return out;
	};
	operations->locate_clan_chest_candidates = [](std::string_view, int, int budget)
			-> std::optional<lua_scripting::LuaLocateChestResult> {
		lua_scripting::LuaLocateChestResult out;
		out.remaining_budget = budget;
		return out;
	};
	operations->send_spell_message = [caster, &nothing_message](std::string_view key, long uid) {
		nothing_message = key == "kCustomMsgOne" && uid == caster->get_uid();
		return nothing_message;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = object->get_uid();
	ctx.level = 5;
	ctx.argument = "nothing";
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellLocateObject", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(nothing_message);
}

TEST_F(LuaManualRegistryTest, LocateObjectReportsUnknownNameWithoutOvict) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75404, "LocateNoObjectCaster");
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();

	bool reported = false;
	operations->locate_object_candidates = [](std::string_view, int, int) {
		return lua_scripting::LuaLocateObjectResult{};
	};
	operations->send_raw_text = [&](std::string_view text, long uid) {
		reported = text == "Тяжеловато найти цель вашего заклинания!\r\n" && uid == caster->get_uid();
		return true;
	};
	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellLocateObject", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(reported);
}

TEST_F(LuaManualRegistryTest, AnimateDeadSpawnsSkeletonFromEmptyCorpseMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75501, "AnimateCaster");
	auto *corpse = MakeObject();
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->fit_undead_tier = [](int tier) { EXPECT_EQ(3001, tier); return tier; };
	operations->setup_undead_stats = [](std::uint64_t handle) { return handle == 42; };
	operations->apply_undead_grants = [](std::uint64_t handle, int duration) { return handle == 42 && duration == 15; };
	operations->roll = [](int, int) { return 50; };
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 0; };
	operations->create_necro_mob = [&sequence](int vnum) -> std::optional<std::uint64_t> {
		sequence.emplace_back("createNecroMob");
		return vnum == 3001 ? std::optional<std::uint64_t>{42} : std::nullopt;
	};
	operations->check_summon_protection = [&sequence](std::uint64_t handle) -> std::optional<bool> {
		sequence.emplace_back("checkSummonProtection");
		return handle == 42 ? std::optional{false} : std::nullopt;
	};
	operations->check_charmice_limit = [&sequence](std::uint64_t handle) -> std::optional<bool> {
		sequence.emplace_back("checkCharmiceLimit");
		return handle == 42 ? std::optional{true} : std::nullopt;
	};
	operations->finalize_necro_mob = [&sequence](std::uint64_t handle) -> std::optional<int> {
		sequence.emplace_back("finalizeSummonedMob");
		return handle == 42 ? std::optional{15} : std::nullopt;
	};
	operations->set_mob_flag = [&sequence](std::uint64_t handle, std::string_view flag) -> std::optional<bool> {
		if (handle != 42 || flag != "kUndead") return std::nullopt;
		sequence.emplace_back("setMobFlag");
		return true;
	};
	operations->has_feat = [](long, std::string_view) -> std::optional<bool> { return false; };
	// Below the wis>=75 IceShield threshold.
	operations->effective_wis = [](long) -> std::optional<double> { return 0.0; };
	operations->finish_necro_mob = [&sequence](std::uint64_t handle, std::uint64_t) {
		sequence.emplace_back("finishNecroMob");
		return handle == 42;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellAnimateDead", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"createNecroMob", "checkSummonProtection", "checkCharmiceLimit",
			"finalizeSummonedMob", "setMobFlag", "finishNecroMob"}), sequence);
}

TEST_F(LuaManualRegistryTest, AnimateDeadAbortsWhenCharmiceLimitFails) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75502, "AnimateAbortCaster");
	auto *corpse = MakeObject();
	bool aborted = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->fit_undead_tier = [](int tier) { EXPECT_EQ(3001, tier); return tier; };
	operations->setup_undead_stats = [](std::uint64_t handle) { return handle == 7; };
	operations->roll = [](int, int) { return 50; };
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 0; };
	operations->create_necro_mob = [](int vnum) -> std::optional<std::uint64_t> {
		return vnum == 3001 ? std::optional<std::uint64_t>{7} : std::nullopt;
	};
	operations->check_summon_protection = [](std::uint64_t handle) -> std::optional<bool> {
		return handle == 7 ? std::optional{false} : std::nullopt;
	};
	operations->check_charmice_limit = [](std::uint64_t handle) -> std::optional<bool> {
		return handle == 7 ? std::optional{false} : std::nullopt;
	};
	operations->abort_necro_mob = [&aborted](std::uint64_t handle, std::uint64_t) {
		aborted = handle == 7;
		return aborted;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellAnimateDead", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(aborted);
}

TEST_F(LuaManualRegistryTest, ResurrectionRejectsCorpseWithoutMobVnum) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75503, "ResurrectBadCorpseCaster");
	auto *corpse = MakeObject();
	bool bad_corpse_message = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 0; };
	operations->send_spell_message = [caster, &bad_corpse_message](std::string_view key, long uid) {
		bad_corpse_message = key == "kResurrectBadCorpse" && uid == caster->get_uid();
		return bad_corpse_message;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellResurrection", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(bad_corpse_message);
}

TEST_F(LuaManualRegistryTest, ResurrectionHappyPathMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75504, "ResurrectCaster");
	auto *corpse = MakeObject();
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	// pfail = 10 + con*2 - roll(1, level) - castSuccess - remort*5 = 10 + 30 - 1 = 39 (below
	// the fail-check roll below, so the pfail branch is never taken).
	operations->roll = [](int, int max) { return max == 101 ? 100 : 1; };
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 100; };
	operations->mob_prototype_stats = [](int vnum) -> std::optional<lua_scripting::LuaMobPrototypeStats> {
		return vnum == 100 ? std::optional<lua_scripting::LuaMobPrototypeStats>{{20, 15}} : std::nullopt;
	};
	operations->cast_success = [](long) -> std::optional<int> { return 0; };
	operations->remort = [](long) -> std::optional<int> { return 0; };
	operations->create_necro_mob = [&sequence](int vnum) -> std::optional<std::uint64_t> {
		sequence.emplace_back("createNecroMob");
		return vnum == 100 ? std::optional<std::uint64_t>{9} : std::nullopt;
	};
	operations->rename_as_undead = [&sequence](std::uint64_t handle) {
		sequence.emplace_back("renameAsUndead");
		return handle == 9;
	};
	// No kFuryOfDarkness here, so the getMobStat/setMobStat dr/hp/hr bonus is never reached.
	operations->has_feat = [](long, std::string_view name) -> std::optional<bool> {
		return name == "kFuryOfDarkness" ? std::optional<bool>{false} : std::nullopt;
	};
	operations->check_summon_protection = [&sequence](std::uint64_t handle) -> std::optional<bool> {
		sequence.emplace_back("checkSummonProtection");
		return handle == 9 ? std::optional{false} : std::nullopt;
	};
	operations->check_charmice_limit = [&sequence](std::uint64_t handle) -> std::optional<bool> {
		sequence.emplace_back("checkCharmiceLimit");
		return handle == 9 ? std::optional{true} : std::nullopt;
	};
	operations->finalize_necro_mob = [&sequence](std::uint64_t handle) -> std::optional<int> {
		sequence.emplace_back("finalizeSummonedMob");
		return handle == 9 ? std::optional{10} : std::nullopt;
	};
	operations->finish_necro_mob = [&sequence](std::uint64_t handle, std::uint64_t) {
		sequence.emplace_back("finishNecroMob");
		return handle == 9;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellResurrection", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"createNecroMob", "renameAsUndead", "checkSummonProtection",
			"checkCharmiceLimit", "finalizeSummonedMob", "finishNecroMob"}), sequence);
}

TEST_F(LuaManualRegistryTest, AnimateDeadRejectsCorpseWhenNoConfiguredTierFits) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75510, "AnimateNecrodamagerCaster");
	caster->set_level(35);
	auto *corpse = MakeObject();
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->roll = [](int, int max) { return max == 101 ? 100 : 1; };
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 500; };
	operations->mob_prototype_stats = [](int vnum) -> std::optional<lua_scripting::LuaMobPrototypeStats> {
		// corpse_level = 40 (> 34) reaches the necrodamager/necrobreather tier-selection branch.
		return vnum == 500 ? std::optional<lua_scripting::LuaMobPrototypeStats>{{40, 10}} : std::nullopt;
	};
	operations->cast_success = [](long) -> std::optional<int> { return 0; };
	operations->remort = [](long) -> std::optional<int> { return 0; };
	bool refused = false;
	bool consumed = false;
	operations->pick_undead_tier = [](int level) { EXPECT_EQ(40, level); return 3007; };
	operations->fit_undead_tier = [](int tier) { EXPECT_EQ(3007, tier); return 0; };
	operations->send_raw_text = [&](std::string_view text, long uid) {
		refused = text == "Вы не сможете управлять столькими последователями.\r\n" && uid == caster->get_uid();
		return refused;
	};
	operations->extract_corpse_object = [&](std::uint64_t id) { return consumed = id == corpse->get_uid(); };

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellAnimateDead", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(refused);
	EXPECT_TRUE(consumed);
}

TEST_F(LuaManualRegistryTest, AnimateDeadSkeletonGrantsLoyalAssistRescueAndIceShieldMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75511, "AnimateBlessedCaster");
	auto *corpse = MakeObject();
	bool rescue_granted = false;
	std::optional<int> ice_shield_duration;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->fit_undead_tier = [](int tier) { EXPECT_EQ(3001, tier); return tier; };
	operations->setup_undead_stats = [](std::uint64_t handle) { return handle == 33; };
	operations->apply_undead_grants = [](std::uint64_t handle, int duration) { return handle == 33 && duration == 18; };
	operations->roll = [](int, int) { return 50; };
	operations->is_corpse = [](std::uint64_t) -> std::optional<bool> { return true; };
	operations->corpse_mob_vnum = [](std::uint64_t) -> std::optional<int> { return 0; };  // -> kMobSkeleton directly, pfail=0.
	operations->create_necro_mob = [](int vnum) -> std::optional<std::uint64_t> {
		return vnum == 3001 ? std::optional<std::uint64_t>{33} : std::nullopt;
	};
	operations->check_summon_protection = [](std::uint64_t handle) -> std::optional<bool> {
		return handle == 33 ? std::optional{false} : std::nullopt;
	};
	operations->check_charmice_limit = [](std::uint64_t handle) -> std::optional<bool> {
		return handle == 33 ? std::optional{true} : std::nullopt;
	};
	operations->finalize_necro_mob = [](std::uint64_t handle) -> std::optional<int> {
		return handle == 33 ? std::optional{18} : std::nullopt;
	};
	operations->set_mob_flag = [](std::uint64_t handle, std::string_view flag) -> std::optional<bool> {
		return (handle == 33 && flag == "kUndead") ? std::optional{true} : std::nullopt;
	};
	// kMobSkeleton only ever checks kLoyalAssist (kMobBonespirit's kHauntingSpirit check is
	// short-circuited by the mob_num equality test), so only this feat name needs a stub.
	operations->has_feat = [](long, std::string_view name) -> std::optional<bool> {
		return name == "kLoyalAssist" ? std::optional<bool>{true} : std::nullopt;
	};
	operations->set_mob_skill = [&](std::uint64_t handle, std::string_view name, int value) -> std::optional<bool> {
		if (handle != 33 || name != "kRescue" || value != 100) return std::nullopt;
		rescue_granted = true;
		return true;
	};
	operations->effective_wis = [](long) -> std::optional<double> { return 80.0; };
	operations->remort = [](long) -> std::optional<int> { return 2; };
	operations->add_mob_affect = [&](std::uint64_t handle, std::string_view affect, int duration,
			bool charm_bonded) -> std::optional<bool> {
		if (handle != 33 || affect != "kIceShield" || !charm_bonded) return std::nullopt;
		ice_shield_duration = duration;
		return true;
	};
	operations->finish_necro_mob = [](std::uint64_t handle, std::uint64_t) { return handle == 33; };

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.ovict_id = corpse->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellAnimateDead", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(rescue_granted);
	ASSERT_TRUE(ice_shield_duration.has_value());
	EXPECT_EQ(54, *ice_shield_duration);
}

TEST_F(LuaManualRegistryTest, HolystrikeHitsEligibleRoomMembersOnlyMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75601, "HolystrikeCaster");
	auto *corpse_npc = MakeCharacter(75602, "HolystrikeCorpseNpc");
	corpse_npc->SetNpcAttribute(true);
	auto *zombie_npc = MakeCharacter(75603, "HolystrikeZombieNpc");
	zombie_npc->SetNpcAttribute(true);
	auto *plain_npc = MakeCharacter(75604, "HolystrikePlainNpc");
	plain_npc->SetNpcAttribute(true);
	auto *pc_with_feat = MakeCharacter(75605, "HolystrikePcWithFeat");
	auto *pc_without_feat = MakeCharacter(75606, "HolystrikePcWithoutFeat");

	std::vector<std::string> messages;
	std::set<long> hit_uids;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->spell_act = [caster, &messages](std::string_view key, long actor, long, std::uint64_t, bool,
			bool arena_listen, std::string_view recipient) {
		if (actor != caster->get_uid() || !arena_listen) return false;
		messages.emplace_back(std::string(key) + "/" + std::string(recipient));
		return true;
	};
	operations->room_character_uids = [&](long uid) -> std::optional<std::vector<long>> {
		if (uid != caster->get_uid()) return std::nullopt;
		return std::vector<long>{corpse_npc->get_uid(), zombie_npc->get_uid(), plain_npc->get_uid(),
				pc_with_feat->get_uid(), pc_without_feat->get_uid()};
	};
	operations->has_mob_flag = [corpse_npc](long uid, std::string_view flag) -> std::optional<bool> {
		if (flag != "kCorpse") return std::nullopt;
		return uid == corpse_npc->get_uid();
	};
	operations->npc_race_name = [&](long uid) -> std::optional<std::string> {
		if (uid == zombie_npc->get_uid()) return std::string("kZombie");
		if (uid == corpse_npc->get_uid() || uid == plain_npc->get_uid()) return std::string("kHuman");
		return std::nullopt;
	};
	operations->has_feat = [pc_with_feat](long uid, std::string_view feat) -> std::optional<bool> {
		if (feat != "kZombieDrover") return std::nullopt;
		return uid == pc_with_feat->get_uid();
	};
	operations->run_holystrike_hit = [caster, &hit_uids](long caster_uid, long target_uid) {
		if (caster_uid != caster->get_uid()) return false;
		hit_uids.insert(target_uid);
		return true;
	};
	bool extracted = false;
	operations->extract_corpses_in_room = [caster, &extracted](long uid) {
		extracted = uid == caster->get_uid();
		return extracted;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellHolystrike", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ((std::vector<std::string>{"kCustomMsgOne/toChar", "kCustomMsgOne/toRoom",
			"kCustomMsgTwo/toChar", "kCustomMsgTwo/toRoom"}), messages);
	EXPECT_EQ((std::set<long>{corpse_npc->get_uid(), zombie_npc->get_uid(), pc_with_feat->get_uid()}), hit_uids);
	EXPECT_FALSE(hit_uids.count(plain_npc->get_uid()));
	EXPECT_FALSE(hit_uids.count(pc_without_feat->get_uid()));
	EXPECT_TRUE(extracted);
}

TEST_F(LuaManualRegistryTest, MentalShadowRejectsLowIntellectMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75611, "ShadowLowIntCaster");
	bool stopped_followers = false;
	bool rejected = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->stop_followers_with_flag = [caster, &stopped_followers](
			long uid, std::string_view flag, std::string_view mode) {
		stopped_followers = uid == caster->get_uid() && flag == "kMentalShadow" && mode == "none";
		return stopped_followers;
	};
	operations->effective_int = [caster](long uid) -> std::optional<double> {
		return uid == caster->get_uid() ? std::optional{25.0} : std::nullopt;
	};
	operations->send_spell_message = [caster, &rejected](std::string_view key, long uid) {
		rejected = key == "kCustomMsgOne" && uid == caster->get_uid();
		return rejected;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellMentalShadow", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(stopped_followers);
	EXPECT_TRUE(rejected);
}

TEST_F(LuaManualRegistryTest, MentalShadowAppliesShadowCloakTierMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75612, "ShadowTierCaster");
	caster->set_hit(13);
	std::vector<std::string> sequence;
	int captured_rank = -1;
	bool captured_cloak = false;
	bool captured_chains = false;
	double captured_hp = -1.0;
	double captured_ac = 0.0;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->stop_followers_with_flag = [](long, std::string_view, std::string_view) { return true; };
	// eff_int = 34.5 -> the [32, 38) tier: removeSilenceRank = 1, shadowCloak = true, no chains.
	operations->effective_int = [caster](long uid) -> std::optional<double> {
		return uid == caster->get_uid() ? std::optional{34.5} : std::nullopt;
	};
	operations->create_summoned_mob = [](int vnum) -> std::optional<std::uint64_t> {
		return vnum == 3020 ? std::optional<std::uint64_t>{55} : std::nullopt;
	};
	operations->calc_mob_duration = [](std::uint64_t handle, int base) -> std::optional<double> {
		// duration_base = 5 + clamp((34 - 16) / 2, 0, 50) = 5 + 9 = 14.
		return (handle == 55 && base == 14) ? std::optional{14.0} : std::nullopt;
	};
	operations->add_mob_affect = [&](std::uint64_t handle, std::string_view affect,
			int duration, bool charm_bonded) -> std::optional<bool> {
		if (handle != 55 || duration != 14 || !charm_bonded) return std::nullopt;
		sequence.emplace_back("addMobAffect:" + std::string(affect));
		if (affect == "kShadowCloak") captured_cloak = true;
		return true;
	};
	operations->set_mob_stat = [&](std::uint64_t handle, std::string_view name,
			double value) -> std::optional<bool> {
		if (handle != 55) return std::nullopt;
		sequence.emplace_back("setMobStat:" + std::string(name));
		if (name == "hp") captured_hp = value;
		if (name == "ac") captured_ac = value;
		return true;
	};
	operations->set_mob_spell_memory = [&](std::uint64_t handle, std::string_view spell,
			int value) -> std::optional<bool> {
		if (handle != 55 || spell != "kRemoveSilence") return std::nullopt;
		sequence.emplace_back("setMobSpellMemory");
		captured_rank = value;
		return true;
	};
	operations->set_mob_have_spell = [&](std::uint64_t handle) {
		if (handle != 55) return false;
		sequence.emplace_back("setMobHaveSpell");
		return true;
	};
	operations->sync_awake_preference = [&](std::uint64_t handle) {
		if (handle != 55) return false;
		sequence.emplace_back("syncAwakePreference");
		return true;
	};
	operations->set_mob_flag = [&](std::uint64_t handle, std::string_view flag) -> std::optional<bool> {
		if (handle != 55) return std::nullopt;
		sequence.emplace_back("setMobFlag:" + std::string(flag));
		return true;
	};
	operations->place_summoned_mob = [caster, &sequence](std::uint64_t handle, long caster_uid, bool follow_now) {
		EXPECT_TRUE(follow_now);
		if (handle != 55 || caster_uid != caster->get_uid()) return false;
		sequence.emplace_back("placeSummonedMob");
		return true;
	};
	operations->set_mob_protecting = [caster, &sequence](std::uint64_t handle, long caster_uid) {
		if (handle != 55 || caster_uid != caster->get_uid()) return false;
		sequence.emplace_back("setMobProtecting");
		return true;
	};
	operations->mob_spell_act = [&](std::uint64_t handle, std::string_view key, bool hide, bool arena) {
		if (handle != 55 || key != "kSummonToRoom" || !hide || !arena) return false;
		sequence.emplace_back("mobSpellAct");
		return true;
	};
	operations->finish_summoned_mob = [&](std::uint64_t handle, bool follow_now) {
		EXPECT_FALSE(follow_now);
		if (handle != 55) return false;
		sequence.emplace_back("finishSummonedMob");
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellMentalShadow", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(1, captured_rank);
	EXPECT_TRUE(captured_cloak);
	EXPECT_FALSE(captured_chains);
	EXPECT_DOUBLE_EQ(320, captured_hp);
	EXPECT_DOUBLE_EQ(48, captured_ac);
	EXPECT_EQ((std::vector<std::string>{"addMobAffect:kHelper", "setMobStat:hp", "setMobStat:ac",
			"setMobSpellMemory", "addMobAffect:kShadowCloak", "setMobHaveSpell", "syncAwakePreference",
			"setMobStat:level", "setMobFlag:kCorpse", "setMobFlag:kMentalShadow", "setMobFlag:kSummoned",
			"setMobFlag:kCompanion", "placeSummonedMob", "setMobProtecting", "mobSpellAct",
			"finishSummonedMob"}), sequence);
}

TEST_F(LuaManualRegistryTest, TutelarFailedRollMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75621, "TutelarFailCaster");
	bool stopped_followers = false;
	std::vector<std::string> sequence;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->stop_followers_with_flag = [caster, &stopped_followers](
			long uid, std::string_view flag, std::string_view mode) {
		stopped_followers = uid == caster->get_uid() && flag == "kTutelar" && mode == "charmlost";
		return stopped_followers;
	};
	operations->effective_cha = [caster](long uid) -> std::optional<double> {
		return uid == caster->get_uid() ? std::optional{static_cast<double>(56.0f / 3.0f)} : std::nullopt;
	};
	// At 56.f/3 charisma native float arithmetic gives 54 (double gives 53).
	operations->roll = [](int, int) { return 55; };
	operations->send_room_text = [caster, &sequence](long actor, std::string_view text, bool awake_only) {
		if (actor != caster->get_uid() || !awake_only) return false;
		sequence.emplace_back(text);
		return true;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SummonTutelar", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(stopped_followers);
	EXPECT_EQ((std::vector<std::string>{"Яркая вспышка света! Несколько белых перьев кружась легли на землю..."}), sequence);

	operations->roll = [](int, int) { return 54; };
	bool attempted_summon = false;
	operations->create_summoned_mob = [&](int vnum) -> std::optional<std::uint64_t> {
		attempted_summon = vnum == 108;
		return std::nullopt;
	};
	operations->send_spell_message = [](std::string_view key, long) { return key == "kCustomMsgTwo"; };
	EXPECT_EQ(lua_scripting::LuaScriptEngine::RunSpellHandler("SummonTutelar", ctx).status,
			lua_scripting::ELuaSpellHandlerStatus::kExecuted);
	EXPECT_TRUE(attempted_summon);
}

TEST_F(LuaManualRegistryTest, TutelarHappyPathMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75622, "TutelarHappyCaster");
	std::map<std::string, double> stats;
	std::vector<std::string> flags_set;
	std::optional<lua_scripting::LuaMobIdentity> captured_identity;
	bool finished = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->stop_followers_with_flag = [](long, std::string_view, std::string_view) { return true; };
	operations->effective_cha = [caster](long uid) -> std::optional<double> {
		return uid == caster->get_uid() ? std::optional{16.0} : std::nullopt;
	};
	operations->roll = [](int, int) { return 1; };  // always passes the success roll.
	operations->create_summoned_mob = [](int vnum) -> std::optional<std::uint64_t> {
		return vnum == 108 ? std::optional<std::uint64_t>{77} : std::nullopt;
	};
	operations->clear_minion_talents = [](std::uint64_t handle) { return handle == 77; };
	operations->calc_mob_duration = [](std::uint64_t handle, int base) -> std::optional<double> {
		// durationBase = floor(10 + 0.25*16) = 14.
		return (handle == 77 && base == 14) ? std::optional{14.0} : std::nullopt;
	};
	operations->add_mob_affect = [](std::uint64_t handle, std::string_view, int duration,
			bool charm_bonded) -> std::optional<bool> {
		return (handle == 77 && duration == 14 && charm_bonded) ? std::optional{true} : std::nullopt;
	};
	operations->is_female = [caster](long uid) -> std::optional<bool> {
		return uid == caster->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->set_mob_identity = [&](std::uint64_t handle, const lua_scripting::LuaMobIdentity &identity) {
		if (handle != 77) return false;
		captured_identity = identity;
		return true;
	};
	operations->set_mob_stat = [&](std::uint64_t handle, std::string_view name,
			double value) -> std::optional<bool> {
		if (handle != 77) return std::nullopt;
		stats[std::string(name)] = value;
		return true;
	};
	operations->set_mob_damage_dice = [](std::uint64_t handle, int n, int s, int e) {
		return handle == 77 && n == 1 && s == 1 && e == 0;
	};
	operations->zero_summoned_mob_resources = [](std::uint64_t handle) { return handle == 77; };
	operations->set_mob_standing_position = [](std::uint64_t handle) { return handle == 77; };
	operations->set_mob_skill = [&](std::uint64_t handle, std::string_view name, int value) -> std::optional<bool> {
		if (handle != 77) return std::nullopt;
		stats[std::string(name)] = value;
		return true;
	};
	operations->set_mob_spell_memory = [&](std::uint64_t handle, std::string_view name,
			int value) -> std::optional<bool> {
		if (handle != 77) return std::nullopt;
		stats[std::string(name)] = value;
		return true;
	};
	operations->set_mob_have_spell = [](std::uint64_t handle) { return handle == 77; };
	operations->sync_awake_preference = [](std::uint64_t handle) { return handle == 77; };
	operations->set_mob_flag = [&](std::uint64_t handle, std::string_view flag) -> std::optional<bool> {
		if (handle != 77) return std::nullopt;
		flags_set.emplace_back(flag);
		return true;
	};
	operations->place_summoned_mob = [caster](std::uint64_t handle, long caster_uid, bool follow_now) {
		EXPECT_FALSE(follow_now);
		return handle == 77 && caster_uid == caster->get_uid();
	};
	operations->mob_spell_act = [](std::uint64_t handle, std::string_view key, bool hide, bool arena) {
		return handle == 77 && key == "kCustomMsgThree" && hide && arena;
	};
	operations->finish_summoned_mob = [&](std::uint64_t handle, bool follow_now) {
		EXPECT_TRUE(follow_now);
		finished = handle == 77;
		return finished;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SummonTutelar", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	// At eff_cha = 16: hp=floor(360+40*16)=1000, awake=floor(2+4*16)=66,
	// multiparry=floor(2+2*16)=34, rescue=floor(20+2.5*16)=60, heal=floor(0.12*16)=1,
	// shieldsCount=floor(16*0.0454)=0, baseSpell=2, ac=floor(100-2.5*16)=60, armour=floor(0.5*16)=8.
	EXPECT_DOUBLE_EQ(1000.0, stats["hp"]);
	EXPECT_DOUBLE_EQ(66.0, stats["kAwake"]);
	EXPECT_DOUBLE_EQ(34.0, stats["kMultiparry"]);
	EXPECT_DOUBLE_EQ(60.0, stats["kRescue"]);
	EXPECT_DOUBLE_EQ(1.0, stats["kHeal"]);
	EXPECT_DOUBLE_EQ(2.0, stats["kCureBlind"]);
	EXPECT_DOUBLE_EQ(2.0, stats["kRemoveHold"]);
	EXPECT_DOUBLE_EQ(2.0, stats["kRemovePoison"]);
	EXPECT_DOUBLE_EQ(60.0, stats["ac"]);
	EXPECT_DOUBLE_EQ(8.0, stats["armour"]);
	ASSERT_TRUE(captured_identity.has_value());
	EXPECT_EQ("male", captured_identity->sex);  // caster is female -> opposite-gender guardian.
	EXPECT_EQ((std::vector<std::string>{"kCorpse", "kTutelar", "kSummoned", "kCompanion", "kLightingBreath"}),
			flags_set);
	EXPECT_TRUE(finished);
}

TEST_F(LuaManualRegistryTest, CharmSelfCastMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75631, "CharmSelfCaster");
	bool self_message = false;
	bool refreshed = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->send_spell_message = [caster, &self_message](std::string_view key, long uid) {
		self_message = key == "kCustomMsgOne" && uid == caster->get_uid();
		return self_message;
	};
	operations->refresh_charmice_stuff = [caster, &refreshed](
			long uid, std::string_view skill_name, int percent) -> std::optional<bool> {
		refreshed = uid == caster->get_uid() && skill_name == "kUndefined" && percent == 0;
		return refreshed;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = caster->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellCharm", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(self_message);
	EXPECT_TRUE(refreshed);
}

TEST_F(LuaManualRegistryTest, CharmRejectsProtectedVictimMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75632, "CharmProtectCaster");
	auto *victim = MakeCharacter(75633, "CharmProtectVictim");
	victim->SetNpcAttribute(true);
	bool rejected = false;
	bool refreshed = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->has_mob_flag = [victim](long uid, std::string_view flag) -> std::optional<bool> {
		if (uid != victim->get_uid()) return std::nullopt;
		return flag == "kProtect" ? std::optional{true} : std::optional{false};
	};
	operations->send_spell_message = [caster, &rejected](std::string_view key, long uid) {
		rejected = key == "kResurrectConsecrated" && uid == caster->get_uid();
		return rejected;
	};
	operations->refresh_charmice_stuff = [victim, &refreshed](
			long uid, std::string_view skill_name, int percent) -> std::optional<bool> {
		refreshed = uid == victim->get_uid() && skill_name == "kUndefined" && percent == 0;
		return refreshed;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellCharm", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(rejected);
	EXPECT_TRUE(refreshed);
}

TEST_F(LuaManualRegistryTest, CharmPcTargetStopsWithoutRefreshWhenPkAgroActionRefuses) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75634, "CharmPcCaster");
	auto *victim = MakeCharacter(75635, "CharmPcVictim");
	bool message_sent = false;
	bool refreshed = false;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->send_spell_message = [caster, &message_sent](std::string_view key, long uid) {
		message_sent = key == "kCustomMsgTwo" && uid == caster->get_uid();
		return message_sent;
	};
	operations->pk_agro_action = [victim](long uid) -> std::optional<bool> {
		return uid == victim->get_uid() ? std::optional{false} : std::nullopt;
	};
	operations->refresh_charmice_stuff = [&refreshed](long, std::string_view, int) -> std::optional<bool> {
		refreshed = true;
		return true;
	};
	// victim.isNpc reads the real (test) CharData directly, not through operations -- MakeCharacter
	// already creates a PC (SetNpcAttribute(false) in the fixture helper).

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellCharm", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_TRUE(message_sent);
	EXPECT_FALSE(refreshed);
}

TEST_F(LuaManualRegistryTest, CharmHappyPathSequencesAtomicPrimitivesMatchesCppFallbackSemantics) {
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(PilotDirectory());
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75636, "CharmHappyCaster");
	auto *victim = MakeCharacter(75637, "CharmHappyVictim");
	victim->SetNpcAttribute(true);
	victim->SetPosition(EPosition::kStand);
	std::vector<std::string> sequence;
	int bonded_duration = -1;
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->has_mob_flag = [](long, std::string_view) -> std::optional<bool> { return false; };
	operations->is_horse = [](long) -> std::optional<bool> { return false; };
	operations->has_enemy = [](long) -> std::optional<bool> { return false; };
	operations->circle_follow = [](long, long) -> std::optional<bool> { return false; };
	operations->saving = [](long, std::string_view saving_name, int) -> std::optional<bool> {
		return saving_name == "kWill" ? std::optional{false} : std::nullopt;
	};
	operations->charmice_limit_ok = [victim, &sequence](long, long target_uid) -> std::optional<bool> {
		sequence.emplace_back("charmiceLimitOk");
		return target_uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->release_previous_master = [victim, &sequence](long uid) -> std::optional<bool> {
		sequence.emplace_back("releasePreviousMaster");
		return uid == victim->get_uid() ? std::optional{true} : std::nullopt;
	};
	operations->remember_caster_if_visible = [caster, victim, &sequence](long target_uid, long caster_uid) {
		sequence.emplace_back("rememberCasterIfVisible");
		return target_uid == victim->get_uid() && caster_uid == caster->get_uid();
	};
	operations->unset_mob_flag = [victim, &sequence](long uid, std::string_view flag) {
		sequence.emplace_back("unsetMobFlag");
		return uid == victim->get_uid() && flag == "kNoGroup";
	};
	operations->remove_charm_bond = [victim, &sequence](long uid) {
		sequence.emplace_back("removeCharmBond");
		return uid == victim->get_uid();
	};
	operations->real_int = [caster, victim](long uid) -> std::optional<int> {
		if (uid == victim->get_uid()) return 20;
		if (uid == caster->get_uid()) return 25;  // caster's real Int > victim's -> "else" duration branch.
		return std::nullopt;
	};
	operations->real_cha = [caster](long uid) -> std::optional<int> {
		return uid == caster->get_uid() ? std::optional{20} : std::nullopt;
	};
	operations->remort = [caster](long uid) -> std::optional<int> {
		return uid == caster->get_uid() ? std::optional{2} : std::nullopt;
	};
	operations->roll = [](int, int) { return 4; };
	operations->calc_duration = [victim, &sequence](long uid, int base) -> std::optional<double> {
		sequence.emplace_back("calcDuration");
		// caster real_cha(20) + roll(4) + remort(2)*2 = 28.
		if (uid == victim->get_uid() && base == 28) return 12.0;
		return std::nullopt;
	};
	operations->apply_animal_master_if_eligible = [caster, victim, &sequence](long caster_uid, long target_uid,
			int duration) -> std::optional<lua_scripting::LuaAnimalMasterResult> {
		sequence.emplace_back("applyAnimalMasterIfEligible");
		if (caster_uid != caster->get_uid() || target_uid != victim->get_uid() || duration != 12) {
			return std::nullopt;
		}
		lua_scripting::LuaAnimalMasterResult result;
		result.applied = false;
		result.skill_name = "kUndefined";
		result.percent = 0;
		return result;
	};
	operations->clear_summon_helpers = [victim, &sequence](long uid) {
		sequence.emplace_back("clearSummonHelpers");
		return uid == victim->get_uid();
	};
	operations->mark_as_companion = [victim, &sequence](long uid) {
		sequence.emplace_back("markAsCompanion");
		return uid == victim->get_uid();
	};
	operations->setup_charmee_equipment = [victim, &sequence](long uid) {
		sequence.emplace_back("setupCharmeeEquipment");
		return uid == victim->get_uid();
	};
	operations->record_charmee_and_save = [caster, victim, &sequence](long caster_uid, long target_uid) {
		sequence.emplace_back("recordCharmeeAndSave");
		return caster_uid == caster->get_uid() && target_uid == victim->get_uid();
	};
	operations->add_charmed_affect = [victim, &sequence, &bonded_duration](long uid, int duration) {
		sequence.emplace_back("addCharmedAffect");
		bonded_duration = duration;
		return uid == victim->get_uid();
	};
	operations->add_follower = [caster, victim, &sequence](long leader_uid, long follower_uid) {
		sequence.emplace_back("addFollower");
		return leader_uid == caster->get_uid() && follower_uid == victim->get_uid();
	};
	operations->refresh_charmice_stuff = [victim, &sequence](
			long uid, std::string_view skill_name, int percent) -> std::optional<bool> {
		sequence.emplace_back("refreshCharmiceStuff");
		return (uid == victim->get_uid() && skill_name == "kUndefined" && percent == 0)
				? std::optional{true} : std::nullopt;
	};

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	ctx.cvict_uid = victim->get_uid();
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SpellCharm", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
	EXPECT_EQ(12, bonded_duration);
	EXPECT_EQ((std::vector<std::string>{"charmiceLimitOk", "releasePreviousMaster", "rememberCasterIfVisible",
			"unsetMobFlag", "removeCharmBond", "calcDuration", "applyAnimalMasterIfEligible",
			"clearSummonHelpers", "markAsCompanion", "setupCharmeeEquipment", "recordCharmeeAndSave",
			"addCharmedAffect", "addFollower", "refreshCharmiceStuff"}), sequence);
}

TEST_F(LuaManualRegistryTest, DispatcherClearsSpellMemoryAndCasterLevel) {
	Write("ForgetSpells.lua", R"(
return function(ctx)
	ctx:forgetSpells(ctx.cvict)
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75231, "ForgetCaster");
	auto *target = MakeCharacter(75232, "ForgetTarget");
	GET_SPELL_MEM(target, ESpell::kFear) = 3;
	GET_SPELL_MEM(target, ESpell::kEnergyDrain) = 2;
	target->caster_level = 17;
	ActionContext ctx(caster, ESpell::kEnergyDrain, 1, {});
	ctx.cvict = target;
	const auto result = LuaManualDispatcher::Run("ForgetSpells", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kSuccess, result.stage_result);
	EXPECT_EQ(0, GET_SPELL_MEM(target, ESpell::kFear));
	EXPECT_EQ(0, GET_SPELL_MEM(target, ESpell::kEnergyDrain));
	EXPECT_EQ(0, target->caster_level);
}

TEST_F(LuaManualRegistryTest, DispatcherMutatesDrinkContainerAndThirst) {
	Write("DomainPrimitives.lua", R"(
return function(ctx)
	local container = ctx:drinkContainer(ctx.ovict)
	if container == nil or not container.isWater then return false end
	ctx:fillDrinkContainer(ctx.ovict, "water", container.capacity - container.amount)
	ctx:setThirst(ctx.cvict, 0)
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75111, "DomainCaster");
	auto *target = MakeCharacter(75112, "DomainTarget");
	GET_COND(target, condition::kThirst) = 31;
	auto *object = MakeObject();
	object->set_type(EObjType::kLiquidContainer);
	object->set_val(0, 10);
	object->set_val(1, 3);
	object->set_val(2, LIQ_WATER);
	object->set_weight(4);
	PlaceObjToInventory(object, caster);

	ActionContext ctx(caster, ESpell::kCreateWater, 1, {});
	ctx.cvict = target;
	ctx.ovict = object;
	const auto result = LuaManualDispatcher::Run("DomainPrimitives", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, result.status);
	EXPECT_EQ(EStageResult::kSuccess, result.stage_result);
	EXPECT_EQ(10, object->get_val(1));
	EXPECT_EQ(LIQ_WATER, object->get_val(2));
	EXPECT_EQ(11, object->get_weight());
	EXPECT_EQ(0, GET_COND(target, condition::kThirst));
}

TEST_F(LuaManualRegistryTest, GarbageCollectorReleasesSpellMethodsWithDifferentCaptures) {
	Write("MethodLifetime.lua", R"(
return function(ctx)
	for i = 1, 32 do
		local a, b, c = ctx.portalTargetRoom, ctx.roomCharacters, ctx.effectiveCha
	end
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	std::weak_ptr<lua_scripting::LuaSpellOperations> first;
	for (int cast = 0; cast < 256; ++cast) {
		lua_scripting::LuaSpellContext ctx;
		ctx.operations = std::make_shared<lua_scripting::LuaSpellOperations>();
		if (cast == 0) first = ctx.operations;
		ASSERT_EQ(lua_scripting::LuaScriptEngine::RunSpellHandler("MethodLifetime", ctx).status,
				lua_scripting::ELuaSpellHandlerStatus::kExecuted);
	}
	EXPECT_TRUE(first.expired());
}

TEST_F(LuaManualRegistryTest, RetainedSpellApiRejectsInactiveRuntime) {
	// `saved` is a global of the handler's environment, so it outlives the cast.
	Write("RetainedApi.lua", R"(
if saved then saved:sendSpellMessage("kCustomMsgOne", "caster") end
saved = ctx
return true
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto *caster = MakeCharacter(75021, "RetainedApiCaster");
	ActionContext ctx(caster, ESpell::kUndefined, 1, {});
	const auto first = LuaManualDispatcher::Run("RetainedApi", ctx);
	EXPECT_EQ(ELuaManualStatus::kExecuted, first.status);
	const auto second = LuaManualDispatcher::Run("RetainedApi", ctx);
	EXPECT_EQ(ELuaManualStatus::kRuntimeError, second.status);
}

TEST_F(LuaManualRegistryTest, NestedSpellHandlerRestoresOuterInstructionBudget) {
	Write("InnerBudget.lua", "return function(ctx) return true end\n");
	Write("OuterBudget.lua", R"(
return function(ctx)
	ctx:runDamage()
	while true do end
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->run_stage = [](lua_scripting::ELuaSpellStage, long) {
		const auto nested = lua_scripting::LuaScriptEngine::RunSpellHandler("InnerBudget", {});
		return nested.status == lua_scripting::ELuaSpellHandlerStatus::kExecuted
				? std::optional{lua_scripting::ELuaSpellStageResult::kSuccess}
				: std::optional{lua_scripting::ELuaSpellStageResult::kFail};
	};
	lua_scripting::LuaSpellContext ctx;
	ctx.cvict_uid = 75031;
	ctx.operations = operations;
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("OuterBudget", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, NestedSpellHandlerHonorsRecursionLimit) {
	Write("RecursiveStage.lua", "return function(ctx) ctx:runDamage() return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	lua_scripting::LuaSpellContext ctx;
	ctx.cvict_uid = 75041;
	ctx.operations = operations;
	operations->run_stage = [&ctx](lua_scripting::ELuaSpellStage, long)
			-> std::optional<lua_scripting::ELuaSpellStageResult> {
		const auto nested = lua_scripting::LuaScriptEngine::RunSpellHandler("RecursiveStage", ctx);
		return nested.status == lua_scripting::ELuaSpellHandlerStatus::kExecuted
				? std::optional{lua_scripting::ELuaSpellStageResult::kSuccess}
				: std::nullopt;
	};
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("RecursiveStage", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, EntityViewsExposeOnlySafeLiveSurface) {
	auto *caster = MakeCharacter(73001, "StageThreeCaster");
	Write("SafeView.lua", R"(
return function(ctx)
	if not (ctx.caster.name == "StageThreeCaster"
		and ctx.caster.uid == 73001
		and ctx.caster:isValid()
		and ctx.caster.send ~= nil
		and ctx.caster.teleport == nil
		and ctx.caster.purge == nil
		and getmetatable(ctx.caster) == "locked") then return false end
	ctx.caster:send("stage three message smoke")
	return true
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	lua_scripting::LuaSpellContext ctx;
	ctx.caster_uid = caster->get_uid();
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("SafeView", ctx);
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_TRUE(result.success);
}

TEST_F(LuaManualRegistryTest, RejectsWritesToReadOnlyContextFields) {
	Write("ReadonlyContext.lua", "return function(ctx) ctx.level = 1 return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("ReadonlyContext", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, RejectsInvalidTickDuration) {
	Write("InvalidTick.lua", "return function(ctx) ctx.tickDuration = -2 return true end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("InvalidTick", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
	EXPECT_EQ(-1, result.tick_duration);
}

TEST_F(LuaManualRegistryTest, MudWaitIsUnavailable) {
	Write("NoWait.lua", R"(
return function(ctx)
	if type(mud) ~= "table" or getmetatable(mud) ~= "locked" then return false end
	return mud.wait(1)
end
)");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("NoWait", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, MapsBreakResult) {
	Write("TestBreak.lua", "return function(ctx) return 'break' end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("TestBreak", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
	EXPECT_FALSE(result.success);
}

TEST_F(LuaManualRegistryTest, RuntimeErrorDoesNotBecomeNotFound) {
	Write("TestError.lua", "return function(ctx) error('stage2 runtime failure') end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("TestError", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, InstructionBudgetStopsHandler) {
	Write("TestBudget.lua", "return function(ctx) while true do end end\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("TestBudget", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, result.status);
}

TEST_F(LuaManualRegistryTest, InvalidReloadPreservesPreviousRegistry) {
	Write("Working.lua", "return function(ctx) return true end\n");
	auto working = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(working.success) << working.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(working.candidate));

	Write("Broken.lua", "return function(\n");
	const auto broken = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	EXPECT_FALSE(broken.success);
	EXPECT_NE(std::string::npos, broken.error.find("Broken.lua"));
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler("Working", {});
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, result.status);
}

TEST_F(LuaManualRegistryTest, RejectsCaseInsensitiveDuplicateNames) {
	Write("Duplicate.lua", "return function(ctx) return true end\n");
	Write("duplicate.lua", "return function(ctx) return true end\n");
	std::error_code error;
	if (std::filesystem::equivalent(directory_ / "Duplicate.lua", directory_ / "duplicate.lua", error)) {
		GTEST_SKIP() << "filesystem is case-insensitive";
	}
	ASSERT_FALSE(error) << error.message();
	const auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	EXPECT_FALSE(loaded.success);
	EXPECT_NE(std::string::npos, loaded.error.find("case-insensitive"));
}

TEST_F(LuaManualRegistryTest, RejectsInvalidHandlerName) {
	Write("invalid-name.lua", "return function(ctx) return true end\n");
	const auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	EXPECT_FALSE(loaded.success);
	EXPECT_NE(std::string::npos, loaded.error.find("invalid Lua manual handler name"));
}

// The file is the handler's body, with the cast's context in `ctx`; the older form, a file that
// returns function(ctx) ... end, still works. Both keep the file's line numbers in errors.
TEST_F(LuaManualRegistryTest, BodyFormAndFunctionFormBothRun) {
	Write("BodyForm.lua", R"(
ctx.tickDuration = 5
if ctx.tickDuration ~= 5 then
  return false
end
return true
)");
	Write("BodyEarlyBreak.lua", "if ctx then return \"break\" end\nreturn true\n");
	Write("BodyNoReturn.lua", "ctx.tickDuration = 6\n");
	Write("FunctionForm.lua", "return function(ctx)\n  ctx.tickDuration = 7\n  return true\nend\n");
	Write("BodyError.lua", "local x = 1\n\nerror(\"body-line-three\")\n");
	Write("FunctionError.lua", "return function(ctx)\n  error(\"function-line-two\")\nend\n");
	Write("BodyWithBom.lua", "\xEF\xBB\xBF" "ctx.tickDuration = 8\nreturn true\n");
	auto loaded = lua_scripting::LuaScriptEngine::BuildSpellHandlerRegistry(directory_);
	ASSERT_TRUE(loaded.success) << loaded.error;
	lua_scripting::LuaScriptEngine::CommitSpellHandlerRegistry(std::move(loaded.candidate));

	const auto run = [](const char *name) {
		lua_scripting::LuaSpellContext ctx;
		return lua_scripting::LuaScriptEngine::RunSpellHandler(name, ctx);
	};
	const auto body = run("BodyForm");
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, body.status);
	EXPECT_TRUE(body.success);
	EXPECT_EQ(5, body.tick_duration);

	const auto early = run("BodyEarlyBreak");
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, early.status);
	EXPECT_FALSE(early.success);

	const auto no_return = run("BodyNoReturn");
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, no_return.status);
	EXPECT_TRUE(no_return.success);
	EXPECT_EQ(6, no_return.tick_duration);

	const auto function = run("FunctionForm");
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, function.status);
	EXPECT_TRUE(function.success);
	EXPECT_EQ(7, function.tick_duration);

	const auto bom = run("BodyWithBom");
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kExecuted, bom.status);
	EXPECT_EQ(8, bom.tick_duration);

	const auto body_error = run("BodyError");
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, body_error.status);
	EXPECT_NE(std::string::npos, body_error.error.find("BodyError.lua:3:")) << body_error.error;
	const auto function_error = run("FunctionError");
	EXPECT_EQ(lua_scripting::ELuaSpellHandlerStatus::kRuntimeError, function_error.status);
	EXPECT_NE(std::string::npos, function_error.error.find("FunctionError.lua:2:")) << function_error.error;
}

// ValidateSpellHandlerSource validates a single source string without touching the live registry;
// results must stay consistent with the directory-scan tests above.
TEST(LuaSpellHandlerValidation, AcceptsValidSource) {
	const auto result = lua_scripting::LuaScriptEngine::ValidateSpellHandlerSource(
			"TestValidateOk", "return function(ctx) return true end\n");
	EXPECT_TRUE(result.success) << result.error;
}

TEST(LuaSpellHandlerValidation, RejectsSyntaxError) {
	const auto result = lua_scripting::LuaScriptEngine::ValidateSpellHandlerSource(
			"TestValidateSyntaxError", "return function(\n");
	EXPECT_FALSE(result.success);
	EXPECT_FALSE(result.error.empty());
}

TEST(LuaSpellHandlerValidation, AcceptsBodyWithoutFunction) {
	const auto result = lua_scripting::LuaScriptEngine::ValidateSpellHandlerSource(
			"TestValidateBody", "return true\n");
	EXPECT_TRUE(result.success) << result.error;
}

TEST(LuaSpellHandlerValidation, CompileErrorKeepsFileLineNumber) {
	const auto result = lua_scripting::LuaScriptEngine::ValidateSpellHandlerSource(
			"TestValidateLine", "local x = 1\nif then end\n");
	EXPECT_FALSE(result.success);
	EXPECT_NE(std::string::npos, result.error.find(":2:")) << result.error;
}

TEST(LuaSpellHandlerValidation, RejectsInvalidHandlerName) {
	const auto result = lua_scripting::LuaScriptEngine::ValidateSpellHandlerSource(
			"invalid-name", "return function(ctx) return true end\n");
	EXPECT_FALSE(result.success);
	EXPECT_NE(std::string::npos, result.error.find("invalid Lua manual handler name"));
}

#endif // WITH_LUAJIT_PROTOTYPE

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
