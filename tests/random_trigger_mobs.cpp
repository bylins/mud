#include <gtest/gtest.h>

#include "engine/db/db.h"
#include "engine/db/world_characters.h"
#include "engine/entities/char_data.h"
#include "engine/scripting/dg_scripts.h"

#include <algorithm>
#include <memory>
#include <vector>

// Список мобов со случайными триггерами: проход идет по нему, а не по всему миру.

namespace {

class RandomTriggerMobs : public ::testing::Test {
 protected:
	static constexpr int kIndexCapacity = 8;

	void SetUp() override {
		trigger_list = GlobalTriggersStorage();
		trig_index = new IndexData *[kIndexCapacity]{};
		top_of_trigt = 0;
	}

	void TearDown() override {
		for (auto &mob : mobs_) {
			if (character_list.get_character_by_address(mob.get())) {
				character_list.remove(mob);
			}
			mob->script->cleanup();
		}
		character_list.purge();
		mobs_.clear();

		trigger_list = GlobalTriggersStorage();
		for (int i = 0; i < top_of_trigt; ++i) {
			delete trig_index[i]->proto;
			free(trig_index[i]);
		}
		delete[] trig_index;
		trig_index = nullptr;
		top_of_trigt = 0;
	}

	CharData *MakeMob(bool in_world = true) {
		auto mob = std::make_shared<CharData>();
		mob->SetNpcAttribute(true);
		mob->player_specials = player_special_data::s_for_mobiles;
		mob->script = std::make_shared<Script>();
		mobs_.push_back(mob);
		if (in_world) {
			character_list.push_front(mob);
		}
		return mob.get();
	}

	void Attach(CharData *mob, long type) {
		ASSERT_LT(top_of_trigt, kIndexCapacity);
		auto *prototype = new Trigger(top_of_trigt, "test", MOB_TRIGGER, type);
		AddTrigIndexEntry(9000 + top_of_trigt, prototype);
		ASSERT_TRUE(add_trigger(mob->script.get(), read_trigger(top_of_trigt - 1), -1));
		character_list.update_random_trigger_mob(mob);
	}

	static std::vector<CharData *> Visited() {
		std::vector<CharData *> visited;
		character_list.foreach_random_trigger_mob([&visited](CharData *ch) { visited.push_back(ch); });
		return visited;
	}

	std::vector<std::shared_ptr<CharData>> mobs_;
};

TEST_F(RandomTriggerMobs, VisitsOnlyMobsWithRandomTriggers) {
	auto *random = MakeMob();
	auto *global = MakeMob();
	auto *greet = MakeMob();
	MakeMob();
	Attach(random, MTRIG_RANDOM);
	Attach(global, MTRIG_RANDOM_GLOBAL);
	Attach(greet, MTRIG_GREET);

	const auto visited = Visited();
	EXPECT_EQ(visited.size(), 2u);
	EXPECT_EQ(std::count(visited.begin(), visited.end(), random), 1);
	EXPECT_EQ(std::count(visited.begin(), visited.end(), global), 1);
}

// Моба вне мира список не берет, а при входе в мир подхватывает сам.
TEST_F(RandomTriggerMobs, TakesMobOnlyWhenItEntersTheWorld) {
	auto *mob = MakeMob(false);
	Attach(mob, MTRIG_RANDOM);
	EXPECT_TRUE(Visited().empty());

	character_list.push_front(mobs_.back());
	EXPECT_EQ(Visited(), std::vector<CharData *>{mob});

	character_list.remove(mob);
	EXPECT_TRUE(Visited().empty());
}

// Раньше первый же убранный моб обрывал весь проход.
TEST_F(RandomTriggerMobs, PurgedMobDoesNotStopThePass) {
	for (int i = 0; i < 3; ++i) {
		Attach(MakeMob(), MTRIG_RANDOM);
	}
	mobs_[1]->set_purged(true);

	const auto visited = Visited();
	EXPECT_EQ(visited.size(), 2u);
	EXPECT_EQ(std::count(visited.begin(), visited.end(), mobs_[1].get()), 0);
	mobs_[1]->set_purged(false);
}

TEST_F(RandomTriggerMobs, DetachedTriggerDropsTheMob) {
	auto *mob = MakeMob();
	Attach(mob, MTRIG_RANDOM);
	mob->script->cleanup();
	EXPECT_TRUE(Visited().empty());
}

// Триггер одного моба убирает всех остальных: к ним проход уже не приходит.
TEST_F(RandomTriggerMobs, MobRemovedDuringThePassIsSkipped) {
	for (int i = 0; i < 4; ++i) {
		Attach(MakeMob(), MTRIG_RANDOM);
	}
	int visited = 0;
	character_list.foreach_random_trigger_mob([this, &visited](CharData *ch) {
		++visited;
		for (auto &mob : mobs_) {
			if (mob.get() != ch) {
				character_list.remove(mob);
			}
		}
	});
	EXPECT_EQ(visited, 1);
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
