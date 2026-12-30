#include <gtest/gtest.h>

#if defined(WITH_LUA_SCRIPTING)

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
#include "engine/scripting/lua/lua_trigger_exec.h"

#include <memory>
#include <string>
#include <vector>

namespace {

class LuaTriggerExecTest : public ::testing::Test {
 protected:
	static constexpr int kIndexCapacity = 32;

	void SetUp() override {
		trigger_list = GlobalTriggersStorage();
		trig_index = new IndexData *[kIndexCapacity]{};
		top_of_trigt = 0;

		saved_mob_index_ = mob_index;
		saved_mob_proto_ = mob_proto;
		saved_top_of_mobt_ = top_of_mobt;
		mob_index_storage_.emplace_back(910001);
		mob_index_storage_[0].total_online = 1;
		mob_proto_storage_ = std::make_unique<CharData[]>(1);
		mob_proto_storage_[0].SetNpcAttribute(true);
		mob_proto_storage_[0].player_specials = player_special_data::s_for_mobiles;
		mob_proto_storage_[0].set_rnum(0);
		mob_index = mob_index_storage_.data();
		mob_proto = mob_proto_storage_.get();
		top_of_mobt = 0;

		owner_ = std::make_shared<CharData>();
		owner_->SetNpcAttribute(true);
		owner_->player_specials = player_special_data::s_for_mobiles;
		owner_->set_rnum(0);
		owner_->SetFlag(EMobFlag::kNpc);
		owner_->set_uid(910001);
		character_list.push_front(owner_);
		chardata_by_uid[owner_->get_uid()] = owner_.get();
		ClearWorldVars();
	}

	void TearDown() override {
		if (object_ && world_objects.get_by_raw_ptr(object_.get())) {
			world_objects.AddToExtractedList(object_.get());
			world_objects.PurgeExtractedList();
		}
		object_.reset();
		world_objects.purge();
		lua_scripting::LuaScriptEngine::HeartbeatCleanup();
		ClearWorldVars();

		if (room_) {
			ASSERT_EQ(world.back(), room_);
			world.pop_back();
			delete room_;
			room_ = nullptr;
			if (dummy_room_) {
				ASSERT_EQ(world.back(), dummy_room_);
				world.pop_back();
				delete dummy_room_;
				dummy_room_ = nullptr;
			}
			top_of_world = world.empty() ? kNowhere : static_cast<RoomRnum>(world.size() - 1);
		}
		chardata_by_uid.clear();
		character_list.remove(owner_);
		owner_.reset();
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

	int AddPrototype(int vnum,
		const std::string &source,
		int attach_type = MOB_TRIGGER,
		TriggerScriptLanguage language = TriggerScriptLanguage::Lua) {
		auto *prototype = new Trigger(top_of_trigt, "lua exec test", attach_type, 0);
		prototype->set_script_language(language);
		prototype->set_lua_script_source(source);
		AddTrigIndexEntry(vnum, prototype);
		return top_of_trigt - 1;
	}

	Trigger *Attach(Script *script, int rnum) {
		auto *trigger = read_trigger(rnum);
		EXPECT_TRUE(add_trigger(script, trigger, -1));
		return trigger;
	}

	static size_t CountTriggers(TriggersList &triggers) {
		size_t count = 0;
		for (auto *trigger : triggers) {
			(void) trigger;
			++count;
		}
		return count;
	}

	int Run(int rnum, const lua_scripting::LuaTriggerContext &context) {
		return lua_scripting::LuaScriptEngine::RunTrigger(trig_index[rnum]->proto, context);
	}

	int Eval(const std::string &expression) {
		const int rnum = AddPrototype(990000 + top_of_trigt, "return tonumber(" + expression + ")");
		lua_scripting::LuaTriggerContext context;
		context.trigger = trig_index[rnum]->proto;
		context.owner = owner_.get();
		context.trigger_type = MOB_TRIGGER;
		return Run(rnum, context);
	}

	void ClearWorldVars() {
		const int rnum = AddPrototype(989000 + top_of_trigt, R"(
			mud.world.clearContext(77)
			mud.world.clearContext(78)
			mud.world.clearContext(79)
			mud.world.clearContext(80)
			return true
		)");
		lua_scripting::LuaTriggerContext context;
		context.trigger = trig_index[rnum]->proto;
		context.owner = owner_.get();
		context.trigger_type = MOB_TRIGGER;
		EXPECT_EQ(Run(rnum, context), 1);
	}

	ObjData *MakeObject() {
		constexpr ObjVnum test_vnum = 920001;
		auto rnum = obj_proto.get_rnum(test_vnum);
		if (rnum == kNothing) {
			rnum = static_cast<ObjRnum>(obj_proto.add(
				std::make_shared<CObjectPrototype>(test_vnum), test_vnum));
		}
		object_ = world_objects.create_raw_from_prototype_by_rnum(rnum);
		EXPECT_TRUE(object_);
		object_id_ = object_->get_uid();
		return object_.get();
	}

	RoomData *MakeRoom() {
		if (world.empty()) {
			dummy_room_ = new RoomData();
			dummy_room_->vnum = kNowhere;
			world.push_back(dummy_room_);
		}
		room_ = new RoomData();
		room_->vnum = 930001;
		room_->script = std::make_shared<Script>();
		world.push_back(room_);
		top_of_world = static_cast<RoomRnum>(world.size() - 1);
		return room_;
	}

	std::shared_ptr<CharData> owner_;
	ObjData::shared_ptr object_;
	object_id_t object_id_ = 0;
	RoomData *room_ = nullptr;
	RoomData *dummy_room_ = nullptr;
	IndexData *saved_mob_index_ = nullptr;
	CharData *saved_mob_proto_ = nullptr;
	MobRnum saved_top_of_mobt_ = 0;
	std::vector<IndexData> mob_index_storage_;
	std::unique_ptr<CharData[]> mob_proto_storage_;
};

TEST_F(LuaTriggerExecTest, MobExecInheritsContextAndChildFalseDoesNotStopParent) {
	auto *object = MakeObject();
	const int child = AddPrototype(7001, std::string(R"(
		local ok = ctx.owner.uid == 910001
			and ctx.actor.uid == 910002 and ctx.victim.uid == 910003
			and ctx.object.id == )") + std::to_string(object_id_) + R"(
			and ctx.command == "say" and #ctx.argument == 1 and ctx.argument[1] == "hello"
		mud.world.set(77, "inherited", ok and 41 or 13)
		return false
	)");
	Attach(owner_->script.get(), child);

	auto actor = std::make_shared<CharData>();
	actor->set_uid(910002);
	character_list.push_front(actor);
	chardata_by_uid[actor->get_uid()] = actor.get();
	auto victim = std::make_shared<CharData>();
	victim->set_uid(910003);
	character_list.push_front(victim);
	chardata_by_uid[victim->get_uid()] = victim.get();
	const int parent = AddPrototype(7000, R"(
		if not mud.exec(7001, ctx.owner) then return 9 end
		return 42
	)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.actor = actor.get();
	context.victim = victim.get();
	context.object = object;
	context.command = "say";
	context.argument = "hello";
	context.trigger_type = MOB_TRIGGER;
	EXPECT_EQ(Run(parent, context), 42);
	EXPECT_EQ(Eval("mud.world.get(77, 'inherited', 0)"), 41);
	EXPECT_EQ(owner_->script->script_trig_list.find_by_vnum(7001)->is_runned, false);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 1u);

	character_list.remove(actor);
	character_list.remove(victim);
}

TEST_F(LuaTriggerExecTest, ObjectAndRoomTargetsBecomeChildOwner) {
	auto *object = MakeObject();
	auto *room = MakeRoom();
	const int object_child = AddPrototype(7101,
		"mud.world.set(78, 'object_owner', ctx.owner.id); return true", OBJ_TRIGGER);
	const int room_child = AddPrototype(7102,
		"mud.world.set(78, 'room_owner', ctx.owner.vnum); return true", WLD_TRIGGER);
	Attach(object->get_script().get(), object_child);
	Attach(room->script.get(), room_child);

	const int parent = AddPrototype(7100,
		"local a = mud.exec(7101, mud.objById(" + std::to_string(object_id_) + "))\n"
		"local b = mud.exec(7102, mud.room(930001))\n"
		"return a and b and 1 or 0");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	EXPECT_EQ(Run(parent, context), 1);
	EXPECT_EQ(Eval("mud.world.get(78, 'object_owner', 0)"), object_id_);
	EXPECT_EQ(Eval("mud.world.get(78, 'room_owner', 0)"), 930001);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(object_child).size(), 1u);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(room_child).size(), 1u);
}

TEST_F(LuaTriggerExecTest, DgGetReadsDgVariablesInGivenContext) {
	auto *room = MakeRoom();
	add_var_cntx(worlds_vars, "dgtest", "11", 77);
	add_var_cntx(worlds_vars, "dgtest", "22", 0);
	add_var_cntx(owner_->script->global_vars, "dgtest", "33", 5);
	add_var_cntx(room->script->global_vars, "dgtest", "44", 77);

	EXPECT_EQ(Eval("mud.dg.get(77, 'dgtest')"), 11);
	EXPECT_EQ(Eval("mud.dg.get(0, 'DgTest')"), 22);
	// Поиск строгий: в контексте 78 переменной нет, к нулевому не откатывается.
	EXPECT_EQ(Eval("mud.dg.get(78, 'dgtest') == nil and 1 or 0"), 1);
	EXPECT_EQ(Eval("mud.dg.get(5, 'dgtest', ctx.owner)"), 33);
	EXPECT_EQ(Eval("mud.dg.get(77, 'dgtest', ctx.owner) == nil and 1 or 0"), 1);
	EXPECT_EQ(Eval("mud.dg.get(77, 'dgtest', mud.room(930001))"), 44);
	EXPECT_EQ(Eval("mud.dg.get('x', 'dgtest') == nil and 1 or 0"), 1);

	remove_var_cntx(worlds_vars, "dgtest", 77);
	remove_var_cntx(worlds_vars, "dgtest", 0);
}

TEST_F(LuaTriggerExecTest, RejectsMissingDetachedDgAndInvalidTargetsWithoutClones) {
	const int detached = AddPrototype(7201, "return true");
	const int dg = AddPrototype(7202, "", MOB_TRIGGER, TriggerScriptLanguage::Dg);
	const int lua = AddPrototype(7203, "return true");
	Attach(owner_->script.get(), dg);
	Attach(owner_->script.get(), lua);
	const auto detached_online = trig_index[detached]->total_online;
	const auto dg_online = trig_index[dg]->total_online;

	const int parent = AddPrototype(7200, R"(
		local failures = 0
		if not mud.exec(999999, ctx.owner) then failures = failures + 1 end
		if not mud.exec(7201, ctx.owner) then failures = failures + 1 end
		if not mud.exec(7202, ctx.owner) then failures = failures + 1 end
		if not mud.exec(7202, {}) then failures = failures + 1 end
		if not mud.exec(0, ctx.owner) then failures = failures + 1 end
		return failures
	)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	EXPECT_EQ(Run(parent, context), 5);
	EXPECT_EQ(trig_index[detached]->total_online, detached_online);
	EXPECT_EQ(trig_index[dg]->total_online, dg_online);

	owner_->set_purged(true);
	const int stale_parent = AddPrototype(7204,
		"return mud.exec(7203, ctx.owner) and 0 or 1");
	context.trigger = trig_index[stale_parent]->proto;
	EXPECT_EQ(Run(stale_parent, context), 1);
	EXPECT_EQ(trig_index[lua]->total_online, 1);
	owner_->set_purged(false);
}

TEST_F(LuaTriggerExecTest, ActorTargetRequiresRegisteredViewAndOriginalRoom) {
	auto *room = MakeRoom();
	const int child = AddPrototype(7211, "return true");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7210, R"(
		if mud.exec(7211, { uid = ctx.actor.uid }) then return 99 end
		return mud.exec(7211, ctx.actor) and 42 or 13
	)", WLD_TRIGGER);
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.trigger_type = WLD_TRIGGER;
	context.owner_room = room;
	context.actor = owner_.get();

	owner_->in_room = GetRoomRnum(room->vnum);
	EXPECT_EQ(Run(parent, context), 42);
	owner_->in_room = kNowhere;
	EXPECT_EQ(Run(parent, context), 13);
}

TEST_F(LuaTriggerExecTest, RoomEnterActorFromNeighbourRoomIsVisible) {
	auto *room = MakeRoom();
	auto *from = new RoomData();
	from->vnum = 930000;
	world.insert(world.end() - 1, from);
	top_of_world = static_cast<RoomRnum>(world.size() - 1);
	const int trigger = AddPrototype(7212, R"(
		return ctx.actor.uid == 910001 and ctx.actor.roomVnum == 930000 and 42 or 13
	)", WLD_TRIGGER);
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[trigger]->proto;
	context.trigger_type = WLD_TRIGGER;
	context.owner_room = room;
	context.actor = owner_.get();

	owner_->in_room = GetRoomRnum(from->vnum);
	EXPECT_EQ(Run(trigger, context), 42);
	owner_->in_room = kNowhere;
	world.erase(world.end() - 2);
	delete from;
	top_of_world = static_cast<RoomRnum>(world.size() - 1);
}

TEST_F(LuaTriggerExecTest, WaitingCloneLivesUntilResumeThenIsRemoved) {
	const int child = AddPrototype(7301, R"(
		mud.world.set(79, 'phase', 1)
		mud.wait(1)
		mud.world.set(79, 'phase', 2)
		return true
	)");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7300, "return mud.exec(7301, ctx.owner)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	EXPECT_EQ(Run(parent, context), 1);
	EXPECT_EQ(Eval("mud.world.get(79, 'phase', 0)"), 1);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 2u);

	process_events();
	process_events();
	lua_scripting::LuaScriptEngine::HeartbeatCleanup();
	EXPECT_EQ(Eval("mud.world.get(79, 'phase', 0)"), 2);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 1u);
}

TEST_F(LuaTriggerExecTest, WaitingRoomAndCharViewsSurviveRoomRnumReindex) {
	MakeRoom();
	owner_->in_room = GetRoomRnum(930001);
	const int child = AddPrototype(7311, R"(
		local room = mud.room(930001)
		local actor = ctx.actor
		mud.world.set(79, 'before', room.vnum)
		mud.world.set(79, 'actor_before', actor and actor.uid or 0)
		mud.wait(1)
		mud.world.set(79, 'after', room.vnum)
		mud.world.set(79, 'actor_after', actor and actor.uid or 0)
		return true
	)");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7310, "return mud.exec(7311, ctx.owner)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.actor = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	ASSERT_EQ(Run(parent, context), 1);
	EXPECT_EQ(Eval("mud.world.get(79, 'before', 0)"), 930001);
	EXPECT_EQ(Eval("mud.world.get(79, 'actor_before', 0)"), 910001);

	auto *inserted = new RoomData();
	inserted->vnum = 930000;
	world.insert(world.end() - 1, inserted);
	top_of_world = static_cast<RoomRnum>(world.size() - 1);
	ASSERT_EQ(GetRoomRnum(930001), top_of_world);
	ASSERT_EQ(GetRoomRnum(930000), top_of_world - 1);
	owner_->in_room = GetRoomRnum(930001);

	for (int i = 0; i < 4; ++i)
	{
		process_events();
	}
	lua_scripting::LuaScriptEngine::HeartbeatCleanup();
	EXPECT_EQ(Eval("mud.world.get(79, 'after', 0)"), 930001);
	EXPECT_EQ(Eval("mud.world.get(79, 'actor_after', 0)"), 910001);

	owner_->in_room = kNowhere;
	world.erase(world.end() - 2);
	delete inserted;
	top_of_world = static_cast<RoomRnum>(world.size() - 1);
}

TEST_F(LuaTriggerExecTest, OwnerPurgeCancelsWaitingCloneSafely) {
	const int child = AddPrototype(7401, "mud.wait(10); return true");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7400, "return mud.exec(7401, ctx.owner)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	ASSERT_EQ(Run(parent, context), 1);
	ASSERT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 2u);

	character_list.AddToExtractedList(owner_.get());
	owner_->script = std::make_shared<Script>();
	lua_scripting::LuaScriptEngine::HeartbeatCleanup();
	EXPECT_FALSE(trigger_list.has_triggers_with_rnum(child));
	EXPECT_EQ(trig_index[child]->total_online, 0);
}

TEST_F(LuaTriggerExecTest, ObjectExtractionCancelsWaitingCloneSafely) {
	auto *object = MakeObject();
	const int child = AddPrototype(7451, "mud.wait(10); return true", OBJ_TRIGGER);
	Attach(object->get_script().get(), child);
	const int parent = AddPrototype(7450,
		"return mud.exec(7451, mud.objById(" + std::to_string(object_id_) + "))");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	ASSERT_EQ(Run(parent, context), 1);
	ASSERT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 2u);

	world_objects.AddToExtractedList(object);
	world_objects.PurgeExtractedList();
	object_.reset();
	world_objects.purge();
	lua_scripting::LuaScriptEngine::HeartbeatCleanup();
	EXPECT_FALSE(trigger_list.has_triggers_with_rnum(child));
	EXPECT_EQ(trig_index[child]->total_online, 0);
}

// Триггер снимает свой предмет и работает дальше: поток корутины нельзя освобождать до выхода из нее.
TEST_F(LuaTriggerExecTest, TriggerPurgingItsOwnObjectFinishesSafely) {
	auto *object = MakeObject();
	const int rnum = AddPrototype(7461, R"(
		ctx.owner:purge()
		local sum = 0
		for i = 1, 100 do
			sum = sum + #tostring(i)
		end
		return sum - 185
	)", OBJ_TRIGGER);
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[rnum]->proto;
	context.owner_obj = object;
	context.trigger_type = OBJ_TRIGGER;
	EXPECT_EQ(Run(rnum, context), 7);
	EXPECT_TRUE(object->get_extracted_list());
}

TEST_F(LuaTriggerExecTest, RepeatedLaunchesUseIndependentClones) {
	const int child = AddPrototype(7501, R"(
		local run = tonumber(mud.world.get(80, 'runs', 0)) + 1
		mud.world.set(80, 'runs', run)
		mud.wait(run)
		mud.world.set(80, 'done' .. run, 1)
		return true
	)");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7500, R"(
		return mud.exec(7501, ctx.owner) and mud.exec(7501, ctx.owner) and 2 or 0
	)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	EXPECT_EQ(Run(parent, context), 2);
	EXPECT_EQ(Eval("mud.world.get(80, 'runs', 0)"), 2);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 3u);
	EXPECT_EQ(trig_index[child]->total_online, 3);

	process_events();
	process_events();
	lua_scripting::LuaScriptEngine::HeartbeatCleanup();
	EXPECT_EQ(Eval("mud.world.get(80, 'done1', 0)"), 1);
	EXPECT_EQ(Eval("mud.world.get(80, 'done2', 0)"), 0);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 2u);

	process_events();
	lua_scripting::LuaScriptEngine::HeartbeatCleanup();
	EXPECT_EQ(Eval("mud.world.get(80, 'done2', 0)"), 1);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 1u);
	EXPECT_EQ(trig_index[child]->total_online, 1);
}

TEST_F(LuaTriggerExecTest, FailedGlobalRegistrationRollsBackOwnerListAndOnlineCount) {
	const int child = AddPrototype(7551, "return true");
	Attach(owner_->script.get(), child);
	const auto owner_count = CountTriggers(owner_->script->script_trig_list);
	const auto global_count = trigger_list.get_triggers_with_rnum(child).size();
	const auto online = trig_index[child]->total_online;
	lua_scripting::FailNextMudExecGlobalRegistrationForTesting();

	const int parent = AddPrototype(7550, "return mud.exec(7551, ctx.owner) and 0 or 1");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	EXPECT_EQ(Run(parent, context), 1);
	EXPECT_EQ(CountTriggers(owner_->script->script_trig_list), owner_count);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(child).size(), global_count);
	EXPECT_EQ(trig_index[child]->total_online, online);
}

TEST_F(LuaTriggerExecTest, GlobalRebindDefersWaitingCloneCleanupSafely) {
	const int child = AddPrototype(7571, "mud.wait(10); return true");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7570, "return mud.exec(7571, ctx.owner)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	ASSERT_EQ(Run(parent, context), 1);
	ASSERT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 2u);

	Trigger *clone = nullptr;
	for (auto *trigger : owner_->script->script_trig_list) {
		if (trigger->get_rnum() == child && trigger->is_runned) {
			clone = trigger;
		}
	}
	ASSERT_NE(clone, nullptr);
	trigger_list.remove(clone);
	ASSERT_TRUE(trigger_list.add(clone));
	EXPECT_EQ(CountTriggers(owner_->script->script_trig_list), 2u);

	lua_scripting::LuaScriptEngine::HeartbeatCleanup();
	EXPECT_EQ(CountTriggers(owner_->script->script_trig_list), 1u);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(child).size(), 1u);
	EXPECT_EQ(trig_index[child]->total_online, 1);
}

TEST_F(LuaTriggerExecTest, ExecAndRunReceiveOnlyExplicitArguments) {
	const int child = AddPrototype(7583, R"(
		ctx.out.quest = ctx.args.quest
		ctx.out.delta = ctx.args.delta
		return 0
	)");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7582, R"(
		ctx.args.quest = 206
		ctx.args.delta = 3
		for _, call in ipairs({mud.exec, mud.run}) do
			local ok, empty = call(7583, ctx.owner)
			if not ok or empty.quest ~= nil or empty.delta ~= nil then return 0 end
			local started, out = call(7583, ctx.owner, {delta = ctx.args.delta})
			if not started or out.quest ~= nil or out.delta ~= 3 then return 0 end
		end
		return 42
	)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	EXPECT_EQ(Run(parent, context), 42);
}

TEST_F(LuaTriggerExecTest, ExecCopiesArgumentsAndReturnsPerCallOutputAcrossWait) {
	const int child = AddPrototype(7581, R"(
		ctx.out.before = ctx.args.base + ctx.args.delta
		ctx.args.base = 99
		mud.wait(1)
		ctx.out.after = ctx.args.base
	)");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7580, R"(
		ctx.args.base = 10
		local a, first = mud.exec(7581, ctx.owner, {base = ctx.args.base, delta = 1})
		local b, second = mud.exec(7581, ctx.owner, {base = 20, delta = 2})
		if not a or not b or first.before ~= 11 or second.before ~= 22 then return 0 end
		if ctx.args.base ~= 10 or first.after ~= nil then return 0 end
		mud.wait(2)
		if first.after == 99 and second.after == 99 then mud.world.set(80, "outputs", 1) end
	)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	ASSERT_EQ(Run(parent, context), 1);
	for (int i = 0; i < 4; ++i) process_events();
	EXPECT_EQ(Eval("mud.world.get(80, 'outputs', 0)"), 1);
	EXPECT_EQ(trig_index[child]->total_online, 1);
}

TEST_F(LuaTriggerExecTest, RunContinuesOnZeroAndStopsNestedCallerOnNonzero) {
	const int child = AddPrototype(7591, "ctx.out.seen = ctx.args.code; return ctx.args.code");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7590, R"(
		local ok, out = mud.run(7591, ctx.owner, {code = 0})
		if not ok or out.seen ~= 0 then return 15 end
		local function nested() mud.run(7591, ctx.owner, {code = 7}) end
		nested()
		return 16
	)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	EXPECT_EQ(Run(parent, context), 7);
	EXPECT_EQ(trig_index[child]->total_online, 1);
}

TEST_F(LuaTriggerExecTest, RunOnDeathStopsWithoutWaitingAndRejectsInvalidArguments) {
	const int child = AddPrototype(7595, "return ctx.args.code");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7594, R"(
		local ok, out = mud.exec(7595, ctx.owner, {bad = function() end})
		if ok or out ~= nil then return 14 end
		mud.run(7595, ctx.owner, {code = 0})
		if mud.run(999999, ctx.owner) then return 15 end
		mud.run(7595, ctx.owner, {code = 3})
		return 16
	)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.trigger->set_trigger_type(MTRIG_DEATH);
	context.owner = owner_.get();
	EXPECT_EQ(Run(parent, context), 3);
	EXPECT_EQ(trig_index[child]->total_online, 1);
}

TEST_F(LuaTriggerExecTest, WaitingRunChildSurvivesStoppedParent) {
	const int child = AddPrototype(7593, "mud.wait(1); mud.world.set(80, 'resumed', 1)");
	Attach(owner_->script.get(), child);
	const int parent = AddPrototype(7592, "mud.run(7593, ctx.owner); return 19");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	EXPECT_EQ(Run(parent, context), 1);
	EXPECT_EQ(trig_index[child]->total_online, 2);
	process_events();
	process_events();
	EXPECT_EQ(Eval("mud.world.get(80, 'resumed', 0)"), 1);
	EXPECT_EQ(trig_index[child]->total_online, 1);
}

TEST_F(LuaTriggerExecTest, OnlyLuaBindingsOfTheRightTypeCanBeChanged) {
	auto *object = MakeObject();
	auto *room = MakeRoom();
	const auto mob_dg = AddPrototype(991000, "", MOB_TRIGGER, TriggerScriptLanguage::Dg);
	AddPrototype(991001, "return 0");
	const auto obj_dg = AddPrototype(991002, "", OBJ_TRIGGER, TriggerScriptLanguage::Dg);
	AddPrototype(991003, "return 0", OBJ_TRIGGER);
	const auto room_dg = AddPrototype(991004, "", WLD_TRIGGER, TriggerScriptLanguage::Dg);
	AddPrototype(991005, "return 0", WLD_TRIGGER);
	const int parent = AddPrototype(991006, R"(
		local function check(owner, dg, lua, wrong)
			assert(not owner:attachTrigger(dg))
			assert(not owner:detachTrigger(dg))
			assert(not owner:attachTrigger(wrong))
			assert(not owner:detachTrigger(lua))
			assert(owner:attachTrigger(lua))
			assert(not owner:attachTrigger(lua))
			assert(owner:detachTrigger(lua))
			assert(not owner:detachTrigger(lua))
		end
		check(ctx.owner, 991000, 991001, 991003)
		check(ctx.object, 991002, 991003, 991005)
		check(mud.room(930001), 991004, 991005, 991001)
		return 42
	)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.object = object;
	// Try with absent DG bindings first, then with existing ones.
	EXPECT_EQ(Run(parent, context), 42);
	Attach(owner_->script.get(), mob_dg);
	Attach(object->get_script().get(), obj_dg);
	Attach(room->script.get(), room_dg);
	EXPECT_EQ(Run(parent, context), 42);
	EXPECT_EQ(trig_index[mob_dg]->total_online, 1);
	EXPECT_EQ(trig_index[obj_dg]->total_online, 1);
	EXPECT_EQ(trig_index[room_dg]->total_online, 1);
}

TEST_F(LuaTriggerExecTest, SelfDetachFinishesInsideRoomResetDispatch) {
	auto *room = MakeRoom();
	const int child = AddPrototype(991009, R"(
		assert(ctx.owner:detachTrigger(991009))
		mud.world.set(80, "resets", tonumber(mud.world.get(80, "resets", 0)) + 1)
	)", WLD_TRIGGER);
	auto *prototype = trig_index[child]->proto;
	prototype->set_trigger_type(WTRIG_RESET);
	GET_TRIG_NARG(prototype) = 100;
	Attach(room->script.get(), child);
	reset_wtrigger(room);
	reset_wtrigger(room);
	EXPECT_EQ(Eval("mud.world.get(80, 'resets', 0)"), 1);
	EXPECT_EQ(trig_index[child]->total_online, 0);
	EXPECT_EQ(room->script->types, 0);
}

TEST_F(LuaTriggerExecTest, ActiveBindingCanDetachItselfAndFinishAfterWait) {
	const int child = AddPrototype(991010, R"(
		assert(ctx.owner:detachTrigger(991010))
		assert(not mud.exec(991010, ctx.owner))
		mud.wait(1)
		mud.world.set(80, "self_finished", 1)
	)");
	lua_scripting::LuaTriggerContext context;
	context.trigger = Attach(owner_->script.get(), child);
	context.owner = owner_.get();
	lua_scripting::LuaScriptEngine::RunTrigger(context.trigger, context);
	EXPECT_EQ(owner_->script->script_trig_list.find_by_vnum(991010), nullptr);
	EXPECT_EQ(trig_index[child]->total_online, 1);
	process_events();
	process_events();
	EXPECT_EQ(Eval("mud.world.get(80, 'self_finished', 0)"), 1);
	EXPECT_EQ(trig_index[child]->total_online, 0);
}

TEST_F(LuaTriggerExecTest, ReattachAndRunWhilePreviousInvocationWaits) {
	const int child = AddPrototype(991020, R"(
		if ctx.args.fresh then
			mud.world.set(80, "new_runs", tonumber(mud.world.get(80, "new_runs", 0)) + 1)
			return 0
		end
		mud.wait(1)
		mud.world.set(80, "old_runs", tonumber(mud.world.get(80, "old_runs", 0)) + 1)
	)");
	const int parent = AddPrototype(991021, R"(
		assert(mud.exec(991020, ctx.owner))
		assert(ctx.owner:detachTrigger(991020))
		assert(not mud.exec(991020, ctx.owner))
		assert(ctx.owner:attachTrigger(991020))
		assert(mud.run(991020, ctx.owner, {fresh = true}))
		return 42
	)");
	Attach(owner_->script.get(), child);
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	EXPECT_EQ(Run(parent, context), 42);
	EXPECT_EQ(trig_index[child]->total_online, 2);
	process_events();
	process_events();
	EXPECT_EQ(Eval("mud.world.get(80, 'old_runs', 0)"), 1);
	EXPECT_EQ(Eval("mud.world.get(80, 'new_runs', 0)"), 1);
	EXPECT_EQ(trig_index[child]->total_online, 1);
}

TEST_F(LuaTriggerExecTest, MutualRecursionStopsAtDepthLimitAndCleansEveryClone) {
	const int a = AddPrototype(7601, "return mud.exec(7602, ctx.owner)");
	const int b = AddPrototype(7602, "return mud.exec(7601, ctx.owner)");
	Attach(owner_->script.get(), a);
	Attach(owner_->script.get(), b);
	const int parent = AddPrototype(7600, "mud.exec(7601, ctx.owner); return 7");
	lua_scripting::LuaTriggerContext context;
	context.trigger = trig_index[parent]->proto;
	context.owner = owner_.get();
	context.trigger_type = MOB_TRIGGER;
	EXPECT_EQ(Run(parent, context), 7);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(a).size(), 1u);
	EXPECT_EQ(trigger_list.get_triggers_with_rnum(b).size(), 1u);
	EXPECT_EQ(trig_index[a]->total_online, 1);
	EXPECT_EQ(trig_index[b]->total_online, 1);
}

} // namespace

#endif // WITH_LUA_SCRIPTING

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
