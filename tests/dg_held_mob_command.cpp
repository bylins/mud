// Моб под оглушением (kHold и т.п.): мобья команда из его собственного триггера откладывается
// (issue #3523), а строка из чужого триггера -- нет. Раньше откладывалась любая: комнатный
// триггер с «%force% <моб> атак ...» вешался на моба как MOB_TRIGGER, через секунду продолжал
// работу в мобьем контексте, %force% становился mforce, и в лог шло «mforce: forcing self».

#include "engine/db/db.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/scripting/dg_event.h"
#include "engine/scripting/dg_scripts.h"
#include "utils/utils_string.h"

#include <gtest/gtest.h>

#include <memory>

bool mob_script_command_interpreter(CharData *ch, char *argument, Trigger *trig);

class HeldMobCommand : public ::testing::Test {
 protected:
	void SetUp() override {
		saved_trig_index_ = trig_index;
		trig_index = index_;
		index_[0] = new IndexData(970401);

		mob_ = std::make_shared<CharData>();
		mob_->SetNpcAttribute(true);
		mob_->player_specials = player_special_data::s_for_mobiles;
		mob_->SetFlag(EMobFlag::kNpc);
		mob_->SetPosition(EPosition::kStand);
		mob_->set_affect(EAffect::kHold);
	}

	void TearDown() override {
		if (foreign_.wait_event.time_remaining > 0) {
			auto *info = foreign_.wait_event.info;
			remove_event(foreign_.wait_event);
			free(info);
		}
		mob_.reset();    // собственный триггер уходит вместе со Script моба
		delete index_[0];
		trig_index = saved_trig_index_;
	}

	Trigger *AttachOwn() {
		auto *trig = new Trigger(0, "свой", MOB_TRIGGER, MTRIG_FIGHT);
		EXPECT_TRUE(mob_->script->script_trig_list.add(trig));
		return trig;
	}

	bool Run(const char *line, Trigger *trig) {
		char buf[kMaxInputLength];
		strl_cpy(buf, line, sizeof(buf));
		return mob_script_command_interpreter(mob_.get(), buf, trig);
	}

	IndexData *index_[1]{};
	IndexData **saved_trig_index_ = nullptr;
	CharData::shared_ptr mob_;
	Trigger foreign_{0, "комнатный", WLD_TRIGGER, WTRIG_ENTER};
};

TEST_F(HeldMobCommand, OwnTriggerMobCommandIsPostponed) {
	auto *own = AttachOwn();
	EXPECT_FALSE(Run("mecho проверка", own));
	EXPECT_GT(own->wait_event.time_remaining, 0);
}

TEST_F(HeldMobCommand, ForeignTriggerMobCommandIsNotHungOnTheMob) {
	EXPECT_FALSE(Run("mecho проверка", &foreign_));
	EXPECT_EQ(foreign_.wait_event.time_remaining, 0);
}

TEST_F(HeldMobCommand, ForeignTriggerPlainCommandIsNotHungOnTheMob) {
	EXPECT_FALSE(Run("атак .кто-то", &foreign_));
	EXPECT_EQ(foreign_.wait_event.time_remaining, 0);
}

// Строку не из таблицы мобьих команд вызывающий сразу отдает игроцкому интерпретатору.
// Отложенный повтор выполнил бы ее второй раз.
TEST_F(HeldMobCommand, OwnTriggerPlainCommandIsNotPostponed) {
	auto *own = AttachOwn();
	EXPECT_FALSE(Run("атак .кто-то", own));
	EXPECT_EQ(own->wait_event.time_remaining, 0);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
