#ifndef BYLINS_TESTS_LUA_TRIGGER_FIXTURE_H_
#define BYLINS_TESTS_LUA_TRIGGER_FIXTURE_H_

// Общая фикстура тестов Lua-триггеров: моб-владелец и моб-актёр в character_list, свой
// trig_index, тестовые предмет и комната. Результаты скрипты пишут через mud.world.set в
// контекст kResultContext, тест читает их через Result().

#if defined(WITH_LUAJIT_PROTOTYPE)

#include <gtest/gtest.h>

#include "engine/db/db.h"
#include "engine/db/world_characters.h"
#include "engine/db/world_objects.h"
#include "engine/db/obj_prototypes.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/room_data.h"
#include "engine/scripting/dg_event.h"
#include "engine/scripting/dg_scripts.h"
#include "engine/scripting/lua/lua_script_engine.h"

#include <memory>
#include <string>
#include <vector>

namespace lua_trigger_test {

constexpr long kResultContext = 81;

class LuaTriggerTestBase : public ::testing::Test {
 protected:
	static constexpr int kIndexCapacity = 32;

	void SetUp() override {
		trigger_list = GlobalTriggersStorage();
		trig_index = new IndexData *[kIndexCapacity]{};
		top_of_trigt = 0;

		saved_mob_index_ = mob_index;
		saved_mob_proto_ = mob_proto;
		saved_top_of_mobt_ = top_of_mobt;
		mob_index_storage_.emplace_back(911001);
		mob_index_storage_[0].total_online = 2;
		mob_proto_storage_ = std::make_unique<CharData[]>(1);
		mob_proto_storage_[0].SetNpcAttribute(true);
		mob_proto_storage_[0].player_specials = player_special_data::s_for_mobiles;
		mob_proto_storage_[0].set_rnum(0);
		mob_index = mob_index_storage_.data();
		mob_proto = mob_proto_storage_.get();
		top_of_mobt = 0;

		// Lua находит персонажа как find_char -- только стоящего в комнате, поэтому мобам фикстуры
		// нужна своя комната.
		if (world.empty()) {
			dummy_room_ = new RoomData();
			dummy_room_->vnum = kNowhere;
			world.push_back(dummy_room_);
		}
		home_room_ = new RoomData();
		home_room_->vnum = 931000;
		world.push_back(home_room_);
		home_room_rnum_ = static_cast<RoomRnum>(world.size() - 1);
		top_of_world = home_room_rnum_;

		owner_ = MakeMob(911001);
		actor_ = MakeMob(911002);
		ClearResults();
	}

	void TearDown() override {
		owner_->SetEnemy(nullptr);
		owner_->in_room = kNowhere;
		if (object_ && world_objects.get_by_raw_ptr(object_.get())) {
			world_objects.AddToExtractedList(object_.get());
			world_objects.PurgeExtractedList();
		}
		object_.reset();
		for (auto &extra : extra_objects_) {
			if (world_objects.get_by_raw_ptr(extra.get())) {
				world_objects.AddToExtractedList(extra.get());
			}
		}
		world_objects.PurgeExtractedList();
		extra_objects_.clear();
		world_objects.purge();
		lua_scripting::LuaScriptEngine::HeartbeatCleanup();
		ClearResults();

		if (room_) {
			ASSERT_EQ(world.back(), room_);
			world.pop_back();
			delete room_;
			room_ = nullptr;
		}
		ASSERT_EQ(world.back(), home_room_);
		world.pop_back();
		delete home_room_;
		home_room_ = nullptr;
		if (dummy_room_) {
			ASSERT_EQ(world.back(), dummy_room_);
			world.pop_back();
			delete dummy_room_;
			dummy_room_ = nullptr;
		}
		top_of_world = world.empty() ? kNowhere : static_cast<RoomRnum>(world.size() - 1);
		chardata_by_uid.clear();
		character_list.remove(owner_);
		character_list.remove(actor_);
		owner_.reset();
		actor_.reset();
		character_list.purge();
		mob_proto_storage_.reset();
		mob_index = saved_mob_index_;
		mob_proto = saved_mob_proto_;
		top_of_mobt = saved_top_of_mobt_;

		trigger_list = GlobalTriggersStorage();
		for (int i = 0; i < top_of_trigt; ++i) {
			delete trig_index[i]->proto;
			free(trig_index[i]);
		}
		delete[] trig_index;
		trig_index = nullptr;
		top_of_trigt = 0;
	}

	std::shared_ptr<CharData> MakeMob(long uid) {
		auto mob = std::make_shared<CharData>();
		mob->SetNpcAttribute(true);
		mob->player_specials = player_special_data::s_for_mobiles;
		mob->set_rnum(0);
		mob->SetFlag(EMobFlag::kNpc);
		mob->set_uid(uid);
		mob->in_room = home_room_rnum_;
		home_room_->people.push_back(mob.get());
		character_list.push_front(mob);
		chardata_by_uid[uid] = mob.get();
		return mob;
	}

	Trigger *AddPrototype(int vnum, long trigger_type, int narg, const std::string &source,
		TriggerScriptLanguage language = TriggerScriptLanguage::Lua, int attach_type = MOB_TRIGGER) {
		auto *prototype = new Trigger(top_of_trigt, "lua test", attach_type, trigger_type);
		prototype->narg = narg;
		prototype->set_script_language(language);
		if (language == TriggerScriptLanguage::Lua) {
			prototype->set_lua_script_source(source);
		} else {
			auto line = std::make_shared<cmdlist_element>();
			line->cmd = source;
			line->line_num = 1;
			prototype->cmdlist = std::make_shared<cmdlist_element::shared_ptr>(line);
		}
		AddTrigIndexEntry(vnum, prototype);
		return prototype;
	}

	// Прикрепляет триггер к владельцу: вызов события должен его найти сам.
	Trigger *AttachTo(Script *script, int attach_type, int vnum, long trigger_type, int narg,
		const std::string &source, TriggerScriptLanguage language = TriggerScriptLanguage::Lua) {
		AddPrototype(vnum, trigger_type, narg, source, language, attach_type);
		auto *trigger = read_trigger(top_of_trigt - 1);
		EXPECT_TRUE(add_trigger(script, trigger, -1));
		return trigger;
	}

	Trigger *AttachToOwner(int vnum, long trigger_type, int narg, const std::string &source,
		TriggerScriptLanguage language = TriggerScriptLanguage::Lua) {
		return AttachTo(owner_->script.get(), MOB_TRIGGER, vnum, trigger_type, narg, source, language);
	}

	int Result(const std::string &name) {
		auto *prototype = AddPrototype(990000 + top_of_trigt, 0, 0,
			"return tonumber(mud.world.get(" + std::to_string(kResultContext) + ", '" + name + "', 0))");
		lua_scripting::LuaTriggerContext context;
		context.trigger = prototype;
		context.owner = owner_.get();
		context.trigger_type = MOB_TRIGGER;
		return lua_scripting::LuaScriptEngine::RunTrigger(prototype, context);
	}

	// Выполняет произвольный Lua-код как триггер моба-владельца, не прикрепляя его.
	int RunScript(const std::string &source) {
		auto *prototype = AddPrototype(991000 + top_of_trigt, 0, 0, source);
		lua_scripting::LuaTriggerContext context;
		context.trigger = prototype;
		context.owner = owner_.get();
		context.actor = actor_.get();
		context.trigger_type = MOB_TRIGGER;
		return lua_scripting::LuaScriptEngine::RunTrigger(prototype, context);
	}

	void ClearResults() {
		auto *prototype = AddPrototype(989000 + top_of_trigt, 0, 0,
			"mud.world.clearContext(" + std::to_string(kResultContext) + "); return true");
		lua_scripting::LuaTriggerContext context;
		context.trigger = prototype;
		context.owner = owner_.get();
		context.trigger_type = MOB_TRIGGER;
		EXPECT_EQ(lua_scripting::LuaScriptEngine::RunTrigger(prototype, context), 1);
	}

	static std::string SetResult(const std::string &name, const std::string &value) {
		return "mud.world.set(" + std::to_string(kResultContext) + ", '" + name + "', " + value + ")\n";
	}

	ObjData *MakeObject() {
		constexpr ObjVnum test_vnum = 921001;
		auto rnum = obj_proto.get_rnum(test_vnum);
		if (rnum == kNothing) {
			rnum = static_cast<ObjRnum>(obj_proto.add(
				std::make_shared<CObjectPrototype>(test_vnum), test_vnum));
		}
		object_ = world_objects.create_raw_from_prototype_by_rnum(rnum);
		EXPECT_TRUE(object_);
		return object_.get();
	}

	// Ещё один предмет того же тестового прототипа; извлекается в TearDown.
	ObjData *MakeExtraObject() {
		const auto rnum = obj_proto.get_rnum(921001);
		EXPECT_NE(rnum, kNothing) << "сначала MakeObject()";
		extra_objects_.push_back(world_objects.create_raw_from_prototype_by_rnum(rnum));
		return extra_objects_.back().get();
	}

	RoomData *MakeRoom() {
		if (world.empty()) {
			dummy_room_ = new RoomData();
			dummy_room_->vnum = kNowhere;
			world.push_back(dummy_room_);
		}
		room_ = new RoomData();
		room_->vnum = 931001;
		room_->script = std::make_shared<Script>();
		world.push_back(room_);
		top_of_world = static_cast<RoomRnum>(world.size() - 1);
		return room_;
	}

	static void RunPulses(int count) {
		for (int i = 0; i < count; ++i) {
			process_events();
		}
		lua_scripting::LuaScriptEngine::HeartbeatCleanup();
	}

	std::shared_ptr<CharData> owner_;
	std::shared_ptr<CharData> actor_;
	ObjData::shared_ptr object_;
	std::vector<ObjData::shared_ptr> extra_objects_;
	RoomData *room_ = nullptr;
	RoomData *home_room_ = nullptr;
	RoomRnum home_room_rnum_ = kNowhere;
	RoomData *dummy_room_ = nullptr;
	IndexData *saved_mob_index_ = nullptr;
	CharData *saved_mob_proto_ = nullptr;
	MobRnum saved_top_of_mobt_ = 0;
	std::vector<IndexData> mob_index_storage_;
	std::unique_ptr<CharData[]> mob_proto_storage_;
};

} // namespace lua_trigger_test

#endif // WITH_LUAJIT_PROTOTYPE

#endif // BYLINS_TESTS_LUA_TRIGGER_FIXTURE_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
