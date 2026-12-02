// Admin API: команда зоны T (повесить триггер) -- issue #4274.
//
// В памяти у команды T arg2 -- rnum триггера, arg3 -- rnum комнаты (их переводит загрузчик зоны).
// Выдача отдавала rnum триггера под именем trigger_vnum, а запись ждёт vnum: прочитать команду и
// записать её обратно без изменений значило повесить на зону другой триггер. Комнату выдача брала
// world[arg3] без проверки границ.

#include <gtest/gtest.h>

#include "engine/network/admin_api/crud_handlers.h"
#include "engine/db/db.h"
#include "engine/entities/room_data.h"
#include "engine/scripting/dg_scripts.h"

#include <vector>

namespace {

using admin_api::handlers::kInvalidVnum;
using admin_api::handlers::ResolveTriggerCommand;
using admin_api::handlers::SerializeZoneCommand;

// Подменяет таблицу триггеров и мир на маленькие и возвращает прежние. Номера нарочно не совпадают
// с индексами, чтобы rnum нельзя было спутать с vnum.
class TriggerCommandFixture : public ::testing::Test {
 protected:
	static constexpr int kTrigA = 100;   // rnum 0
	static constexpr int kTrigB = 200;   // rnum 1
	static constexpr int kTrigC = 300;   // rnum 2
	static constexpr int kRoomA = 500;   // rnum 1 (0 -- kNowhere)
	static constexpr int kRoomB = 600;   // rnum 2

	void SetUp() override {
		saved_trig_index_ = trig_index;
		saved_top_of_trigt_ = top_of_trigt;
		saved_world_.assign(world.begin(), world.end());
		saved_top_of_world_ = top_of_world;

		for (const int vnum : {kTrigA, kTrigB, kTrigC}) {
			triggers_.push_back(new IndexData(vnum));
		}
		trig_index = triggers_.data();
		top_of_trigt = static_cast<int>(triggers_.size());

		world.clear();
		for (const int vnum : {0, kRoomA, kRoomB}) {
			auto *room = new RoomData();
			room->vnum = vnum;
			world.push_back(room);
		}
		top_of_world = static_cast<RoomRnum>(world.size() - 1);
	}

	void TearDown() override {
		for (auto *room : world) {
			delete room;
		}
		world.clear();
		for (auto *room : saved_world_) {
			world.push_back(room);
		}
		top_of_world = saved_top_of_world_;
		for (auto *trigger : triggers_) {
			delete trigger;
		}
		trig_index = saved_trig_index_;
		top_of_trigt = saved_top_of_trigt_;
	}

	static reset_com Command(int trigger_type, int trigger_rnum, int room_rnum) {
		reset_com cmd{};
		cmd.command = 'T';
		cmd.arg1 = trigger_type;
		cmd.arg2 = trigger_rnum;
		cmd.arg3 = room_rnum;
		return cmd;
	}

	std::vector<IndexData *> triggers_;

 private:
	IndexData **saved_trig_index_{nullptr};
	int saved_top_of_trigt_{0};
	std::vector<RoomData *> saved_world_;
	RoomRnum saved_top_of_world_{0};
};

TEST_F(TriggerCommandFixture, SendsTriggerVnumNotRnum) {
	const auto json = SerializeZoneCommand(Command(MOB_TRIGGER, 1, -1), 0);
	EXPECT_EQ(json["trigger_vnum"], kTrigB);
	EXPECT_FALSE(json.contains("room_vnum"));   // комната -- только у триггера комнаты
}

TEST_F(TriggerCommandFixture, RoomTriggerSendsRoomVnum) {
	const auto json = SerializeZoneCommand(Command(WLD_TRIGGER, 2, 1), 0);
	EXPECT_EQ(json["trigger_vnum"], kTrigC);
	EXPECT_EQ(json["room_vnum"], kRoomA);
}

TEST_F(TriggerCommandFixture, InvalidTriggerRnumSendsInvalidVnum) {
	EXPECT_EQ(SerializeZoneCommand(Command(MOB_TRIGGER, 3, -1), 0)["trigger_vnum"], kInvalidVnum);    // за концом
	EXPECT_EQ(SerializeZoneCommand(Command(MOB_TRIGGER, -1, -1), 0)["trigger_vnum"], kInvalidVnum);   // отрицательный

	delete triggers_[1];
	triggers_[1] = nullptr;   // пустое место в таблице
	EXPECT_EQ(SerializeZoneCommand(Command(MOB_TRIGGER, 1, -1), 0)["trigger_vnum"], kInvalidVnum);
}

TEST_F(TriggerCommandFixture, InvalidRoomRnumSendsInvalidVnum) {
	EXPECT_EQ(SerializeZoneCommand(Command(WLD_TRIGGER, 0, 3), 0)["room_vnum"], kInvalidVnum);
	EXPECT_EQ(SerializeZoneCommand(Command(WLD_TRIGGER, 0, -1), 0)["room_vnum"], kInvalidVnum);
}

TEST_F(TriggerCommandFixture, ReadWriteReadKeepsTheTrigger) {
	// Прочитали команду, записали её обратно без изменений -- в зоне тот же триггер и та же комната.
	const auto original = Command(WLD_TRIGGER, 1, 2);
	const auto json = SerializeZoneCommand(original, 0);

	reset_com written{};
	written.command = 'T';
	ASSERT_EQ(ResolveTriggerCommand(json["trigger_type"], json["trigger_vnum"], json["room_vnum"], written),
			  nullptr);
	EXPECT_EQ(written.arg1, original.arg1);
	EXPECT_EQ(written.arg2, original.arg2);
	EXPECT_EQ(written.arg3, original.arg3);
	EXPECT_EQ(SerializeZoneCommand(written, 0), json);
}

TEST_F(TriggerCommandFixture, WriteRejectsUnknownTriggerOrRoom) {
	reset_com cmd{};
	EXPECT_NE(ResolveTriggerCommand(MOB_TRIGGER, 250, kInvalidVnum, cmd), nullptr);         // нет такого триггера
	EXPECT_NE(ResolveTriggerCommand(WLD_TRIGGER, kTrigA, 550, cmd), nullptr);     // нет такой комнаты
	EXPECT_NE(ResolveTriggerCommand(WLD_TRIGGER, kTrigA, kInvalidVnum, cmd), nullptr);      // комната не указана
	EXPECT_EQ(ResolveTriggerCommand(MOB_TRIGGER, kTrigA, kInvalidVnum, cmd), nullptr);      // мобу комната не нужна
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
