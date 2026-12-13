#include <gtest/gtest.h>

#if defined(WITH_LUAJIT_PROTOTYPE)

#include "engine/core/comm.h"
#include "engine/db/db.h"
#include "engine/db/global_objects.h"
#include "engine/db/world_characters.h"
#include "engine/db/world_objects.h"
#include "engine/db/obj_prototypes.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/room_data.h"
#include "engine/scripting/dg_event.h"
#include "engine/scripting/dg_scripts.h"
#include "engine/scripting/lua/lua_script_engine.h"
#include "gameplay/magic/spells_info.h"

#include <memory>
#include <string>
#include <vector>

// Данные событий в ctx Lua-триггера: события моба bribe, income, act, hitprcnt, start_fight,
// round_num, cast и timechange, которые раньше не доходили до Lua, и поля, которых Lua не хватало
// у остальных событий (round, mode, damageKind, hand, killList).

extern int dg_act_check;

namespace {

constexpr long kResultContext = 81;

class LuaMobEventsTest : public ::testing::Test {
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
		world_objects.purge();
		lua_scripting::LuaScriptEngine::HeartbeatCleanup();
		ClearResults();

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
		character_list.push_front(mob);
		return mob;
	}

	Trigger *AddPrototype(int vnum, long trigger_type, int narg, const std::string &source,
		TriggerScriptLanguage language = TriggerScriptLanguage::Lua, int attach_type = MOB_TRIGGER) {
		auto *prototype = new Trigger(top_of_trigt, "lua mob events test", attach_type, trigger_type);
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
	RoomData *room_ = nullptr;
	RoomData *dummy_room_ = nullptr;
	IndexData *saved_mob_index_ = nullptr;
	CharData *saved_mob_proto_ = nullptr;
	MobRnum saved_top_of_mobt_ = 0;
	std::vector<IndexData> mob_index_storage_;
	std::unique_ptr<CharData[]> mob_proto_storage_;
};

TEST_F(LuaMobEventsTest, BribeRunsFromNargAndPassesAmount) {
	AttachToOwner(8001, MTRIG_BRIBE, 100,
		SetResult("runs", "(tonumber(mud.world.get(81, 'runs', 0)) or 0) + 1")
		+ SetResult("amount", "ctx.amount")
		+ SetResult("short", "tgAmount")
		+ SetResult("actor", "ctx.actor.uid"));

	bribe_mtrigger(owner_.get(), actor_.get(), 99);
	EXPECT_EQ(Result("runs"), 0);

	bribe_mtrigger(owner_.get(), actor_.get(), 150);
	EXPECT_EQ(Result("runs"), 1);
	EXPECT_EQ(Result("amount"), 150);
	EXPECT_EQ(Result("short"), 150);
	EXPECT_EQ(Result("actor"), 911002);
}

TEST_F(LuaMobEventsTest, IncomeWithoutPlayersHasNoActorAndPassesDirection) {
	auto *room = MakeRoom();
	owner_->in_room = GetRoomRnum(room->vnum);
	AttachToOwner(8011, MTRIG_INCOME, 100,
		SetResult("runs", "1")
		+ SetResult("no_actor", "ctx.actor == nil and 1 or 0")
		+ SetResult("direction", "ctx.direction == 'south' and 1 or 0"));
	AttachToOwner(8012, MTRIG_INCOME_PC, 100, SetResult("income_pc", "1"));

	income_mtrigger(owner_.get(), EDirection::kNorth);
	EXPECT_EQ(Result("runs"), 1);
	EXPECT_EQ(Result("no_actor"), 1);
	EXPECT_EQ(Result("direction"), 1);
	EXPECT_EQ(Result("income_pc"), 0);
}

TEST_F(LuaMobEventsTest, ActPassesParticipantsTargetAndArgument) {
	auto *object = MakeObject();
	auto victim = MakeMob(911003);
	auto *trigger = AttachToOwner(8021, MTRIG_ACT, 0,
		SetResult("actor", "ctx.actor.uid")
		+ SetResult("victim", "ctx.victim.uid")
		+ SetResult("object", "ctx.object.id")
		+ SetResult("target", "ctx.target.id")
		+ SetResult("short_target", "tgTarget.id")
		+ SetResult("argument", "ctx.argument == 'кому-то' and 1 or 0"));
	trigger->arglist = "*";

	char text[] = "Моб кланяется.";
	char arg[] = "  кому-то";
	act_mtrigger(owner_.get(), text, actor_.get(), victim.get(), object, object, arg);
	EXPECT_EQ(Result("actor"), 911002);
	EXPECT_EQ(Result("victim"), 911003);
	EXPECT_EQ(Result("object"), object->get_id());
	EXPECT_EQ(Result("target"), object->get_id());
	EXPECT_EQ(Result("short_target"), object->get_id());
	EXPECT_EQ(Result("argument"), 1);

	character_list.remove(victim);
}

// Через настоящий разбор act(): $O и $P -- предмет, он должен попасть в ctx.target, а не в
// ctx.victim. Раньше perform_act клал указатель на предмет в dg_victim как персонажа.
TEST_F(LuaMobEventsTest, ActFromPerformActPutsObjectArgumentIntoTarget) {
	auto *knife = MakeObject();
	auto bag = world_objects.create_raw_from_prototype_by_rnum(obj_proto.get_rnum(921001));
	ASSERT_TRUE(bag);
	auto *trigger = AttachToOwner(8023, MTRIG_ACT, 0,
		SetResult("object", "ctx.object and ctx.object.id or 0")
		+ SetResult("target", "ctx.target and ctx.target.id or 0")
		+ SetResult("victim", "ctx.victim == nil and 1 or 0"));
	trigger->arglist = "*";
	// act() включает act-триггеры этим флагом перед вызовом perform_act.
	const int saved_act_check = dg_act_check;
	dg_act_check = 1;

	perform_act("$n положил$g $o3 в $O3.", actor_.get(), knife, bag.get(), owner_.get());
	EXPECT_EQ(Result("object"), knife->get_id());
	EXPECT_EQ(Result("target"), bag->get_id());
	EXPECT_EQ(Result("victim"), 1);

	ClearResults();
	perform_act("$n смотрит на $P.", actor_.get(), nullptr, bag.get(), owner_.get());
	EXPECT_EQ(Result("target"), bag->get_id());
	EXPECT_EQ(Result("victim"), 1);

	dg_act_check = saved_act_check;
	world_objects.AddToExtractedList(bag.get());
	world_objects.PurgeExtractedList();
}

TEST_F(LuaMobEventsTest, ActTargetIsNilAfterWaitWhenObjectExtracted) {
	auto *object = MakeObject();
	auto *trigger = AttachToOwner(8022, MTRIG_ACT, 0,
		SetResult("before", "ctx.target and 1 or 0")
		+ "mud.wait(1)\n"
		+ SetResult("after", "ctx.target == nil and 1 or 0"));
	trigger->arglist = "*";

	char text[] = "Моб кланяется.";
	act_mtrigger(owner_.get(), text, actor_.get(), nullptr, nullptr, object, nullptr);
	EXPECT_EQ(Result("before"), 1);

	world_objects.AddToExtractedList(object);
	world_objects.PurgeExtractedList();
	object_.reset();
	RunPulses(3);
	EXPECT_EQ(Result("after"), 1);
}

TEST_F(LuaMobEventsTest, HitPercentDoesNotStartSecondCopyWhileWaiting) {
	owner_->set_max_hit(100);
	owner_->set_hit(30);
	owner_->SetEnemy(actor_.get());
	AttachToOwner(8031, MTRIG_HITPRCNT, 50,
		SetResult("runs", "(tonumber(mud.world.get(81, 'runs', 0)) or 0) + 1")
		+ SetResult("actor", "ctx.actor.uid")
		+ "mud.wait(2)\n"
		+ "return true");

	hitprcnt_mtrigger(owner_.get());
	hitprcnt_mtrigger(owner_.get());
	EXPECT_EQ(Result("runs"), 1);
	EXPECT_EQ(Result("actor"), 911002);

	RunPulses(4);
	hitprcnt_mtrigger(owner_.get());
	EXPECT_EQ(Result("runs"), 2);
	RunPulses(4);
}

TEST_F(LuaMobEventsTest, HitPercentAboveNargDoesNotRun) {
	owner_->set_max_hit(100);
	owner_->set_hit(80);
	owner_->SetEnemy(actor_.get());
	AttachToOwner(8032, MTRIG_HITPRCNT, 50, SetResult("runs", "1"));

	hitprcnt_mtrigger(owner_.get());
	EXPECT_EQ(Result("runs"), 0);
}

TEST_F(LuaMobEventsTest, StartFightReturnCancelsFight) {
	AttachToOwner(8041, MTRIG_START_FIGHT, 100,
		SetResult("actor", "ctx.actor.uid") + "return false");
	EXPECT_EQ(start_fight_mtrigger(owner_.get(), actor_.get()), 0);
	EXPECT_EQ(Result("actor"), 911002);
}

TEST_F(LuaMobEventsTest, StartFightWithoutReturnAllowsFight) {
	AttachToOwner(8042, MTRIG_START_FIGHT, 100, SetResult("runs", "1"));
	EXPECT_EQ(start_fight_mtrigger(owner_.get(), actor_.get()), 1);
	EXPECT_EQ(Result("runs"), 1);
}

TEST_F(LuaMobEventsTest, RoundNumRunsOnlyOnMatchingRound) {
	AttachToOwner(8051, MTRIG_ROUND_NUM, 3,
		SetResult("runs", "(tonumber(mud.world.get(81, 'runs', 0)) or 0) + 1")
		+ SetResult("actor", "ctx.actor.uid")
		+ SetResult("round", "ctx.round"));

	owner_->round_counter = 2;
	round_num_mtrigger(owner_.get(), actor_.get());
	EXPECT_EQ(Result("runs"), 0);

	owner_->round_counter = 3;
	round_num_mtrigger(owner_.get(), actor_.get());
	EXPECT_EQ(Result("runs"), 1);
	EXPECT_EQ(Result("actor"), 911002);
	EXPECT_EQ(Result("round"), 3);
}

TEST_F(LuaMobEventsTest, CastPassesSpellAndReturnCancelsCast) {
	const auto spell = ESpell::kCureLight;
	const std::string name = MUD::Spell(spell).GetCName();
	const bool violent = MUD::Spell(spell).IsViolentAgainst(actor_.get(), owner_.get());
	AttachToOwner(8061, MTRIG_CAST, 100,
		SetResult("spell_id", "ctx.spellId")
		+ SetResult("short_spell_id", "tgSpellId")
		+ SetResult("spell_name", "ctx.spellName == [[" + name + "]] and 1 or 0")
		+ SetResult("violent", "ctx.violent == " + std::string(violent ? "true" : "false") + " and 1 or 0")
		+ SetResult("actor", "ctx.actor.uid")
		+ "return false");

	EXPECT_EQ(cast_mtrigger(owner_.get(), actor_.get(), spell), 0);
	EXPECT_EQ(Result("spell_id"), to_underlying(spell));
	EXPECT_EQ(Result("short_spell_id"), to_underlying(spell));
	EXPECT_EQ(Result("spell_name"), 1);
	EXPECT_EQ(Result("violent"), 1);
	EXPECT_EQ(Result("actor"), 911002);
}

TEST_F(LuaMobEventsTest, TimeChangePassesTime) {
	AttachToOwner(8071, MTRIG_TIMECHANGE, 0,
		SetResult("time", "ctx.time")
		+ SetResult("time_day", "ctx.timeDay"));

	timechange_mtrigger(owner_.get(), 7, 2);
	EXPECT_EQ(Result("time"), 7);
	EXPECT_EQ(Result("time_day"), 2);
}

TEST_F(LuaMobEventsTest, FightPassesRound) {
	owner_->SetEnemy(actor_.get());
	owner_->round_counter = 4;
	AttachToOwner(8091, MTRIG_FIGHT, 100,
		SetResult("round", "ctx.round")
		+ SetResult("short_round", "tgRound")
		+ SetResult("actor", "ctx.actor.uid"));

	fight_mtrigger(owner_.get());
	EXPECT_EQ(Result("round"), 4);
	EXPECT_EQ(Result("short_round"), 4);
	EXPECT_EQ(Result("actor"), 911002);
}

// ctx.damageKind -- то же число, что DG %is_skill%; яд, чистый и неопределённый урон не
// склеиваются с физическим.
TEST_F(LuaMobEventsTest, DamagePassesDamageKind) {
	AttachToOwner(8092, MTRIG_DAMAGE, 100,
		SetResult("kind", "ctx.damageKind")
		+ SetResult("short_kind", "tgDamageKind")
		+ SetResult("amount", "ctx.damageAmount"));

	for (int kind = 0; kind <= 4; ++kind) {
		ClearResults();
		damage_mtrigger(actor_.get(), owner_.get(), 10 + kind, "урон", kind, nullptr);
		EXPECT_EQ(Result("kind"), kind);
		EXPECT_EQ(Result("short_kind"), kind);
		EXPECT_EQ(Result("amount"), 10 + kind);
	}
}

TEST_F(LuaMobEventsTest, KillPassesKillListOfCharactersStillInGame) {
	owner_->kill_list = {911002, 999999};
	AttachToOwner(8093, MTRIG_KILL, 0,
		SetResult("count", "#ctx.killList")
		+ SetResult("first", "ctx.killList[1].uid")
		+ SetResult("short_count", "#tgKillList"));

	kill_mtrigger(owner_.get(), actor_.get());
	EXPECT_EQ(Result("count"), 1);
	EXPECT_EQ(Result("first"), 911002);
	EXPECT_EQ(Result("short_count"), 1);
}

TEST_F(LuaMobEventsTest, ObjectOpenAndCloseTellLockFromOpen) {
	auto *object = MakeObject();
	AttachTo(object->get_script().get(), OBJ_TRIGGER, 8094, OTRIG_OPEN | OTRIG_UNLOCK, 100,
		SetResult("open_mode", "ctx.mode") + SetResult("open_short", "tgMode"));
	AttachTo(object->get_script().get(), OBJ_TRIGGER, 8095, OTRIG_CLOSE | OTRIG_LOCK, 100,
		SetResult("close_mode", "ctx.mode"));

	open_otrigger(object, actor_.get(), 1);
	EXPECT_EQ(Result("open_mode"), 1);
	EXPECT_EQ(Result("open_short"), 1);
	open_otrigger(object, actor_.get(), 0);
	EXPECT_EQ(Result("open_mode"), 0);

	close_otrigger(object, actor_.get(), 1);
	EXPECT_EQ(Result("close_mode"), 1);
	close_otrigger(object, actor_.get(), 0);
	EXPECT_EQ(Result("close_mode"), 0);
}

TEST_F(LuaMobEventsTest, RoomOpenAndCloseTellLockFromOpen) {
	auto *room = MakeRoom();
	AttachTo(room->script.get(), WLD_TRIGGER, 8096, WTRIG_OPEN | WTRIG_UNLOCK, 100,
		SetResult("open_mode", "ctx.mode") + SetResult("direction", "ctx.direction == 'east' and 1 or 0"));
	AttachTo(room->script.get(), WLD_TRIGGER, 8097, WTRIG_CLOSE | WTRIG_LOCK, 100,
		SetResult("close_mode", "ctx.mode"));

	open_wtrigger(room, actor_.get(), EDirection::kEast, 1);
	EXPECT_EQ(Result("open_mode"), 1);
	EXPECT_EQ(Result("direction"), 1);
	open_wtrigger(room, actor_.get(), EDirection::kEast, 0);
	EXPECT_EQ(Result("open_mode"), 0);

	close_wtrigger(room, actor_.get(), EDirection::kEast, 1);
	EXPECT_EQ(Result("close_mode"), 1);
	close_wtrigger(room, actor_.get(), EDirection::kEast, 0);
	EXPECT_EQ(Result("close_mode"), 0);
}

TEST_F(LuaMobEventsTest, WeaponHitPassesRoundAndHand) {
	auto *weapon = MakeObject();
	actor_->round_counter = 3;
	AttachTo(weapon->get_script().get(), OBJ_TRIGGER, 8098, OTRIG_WEAPON_HIT, 100,
		SetResult("round", "ctx.round")
		+ SetResult("hand", "ctx.hand == 'правая' and 1 or 0")
		+ SetResult("short_hand", "tgHand == 'правая' and 1 or 0")
		+ SetResult("amount", "ctx.damageAmount"));

	weapon_hit_otrigger(weapon, actor_.get(), owner_.get(), 25);
	EXPECT_EQ(Result("round"), 3);
	EXPECT_EQ(Result("hand"), 1);
	EXPECT_EQ(Result("short_hand"), 1);
	EXPECT_EQ(Result("amount"), 25);
}

// DG-триггер тех же типов идёт через DispatchTrigger в прежний script_driver:
// его результат по-прежнему отменяет бой и заклинание.
TEST_F(LuaMobEventsTest, DgTriggersStillReturnTheirResult) {
	// DG не исполняет триггер моба вне комнаты (issue #3523).
	auto *room = MakeRoom();
	owner_->in_room = GetRoomRnum(room->vnum);
	AttachToOwner(8081, MTRIG_START_FIGHT, 100, "return 0", TriggerScriptLanguage::Dg);
	EXPECT_EQ(start_fight_mtrigger(owner_.get(), actor_.get()), 0);

	AttachToOwner(8082, MTRIG_CAST, 100, "return 0", TriggerScriptLanguage::Dg);
	EXPECT_EQ(cast_mtrigger(owner_.get(), actor_.get(), ESpell::kCureLight), 0);
}

} // namespace

#endif // WITH_LUAJIT_PROTOTYPE

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
