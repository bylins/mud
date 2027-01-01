#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "engine/core/comm.h"
#include "engine/db/db.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/ui/cmd/do_gen_comm.h"
#include "gameplay/communication/remember.h"

namespace {
// Мобы орут и болтают в свой канал: его слышат все, кто не выключил "режим мобы", независимо от
// "режим орать"/"болтать", и строка попадает во "вспомнить мобы", а не в общий список болтовни.
class MobChannelTest : public ::testing::Test {
 protected:
	IndexData *saved_index_ = mob_index;
	CharData *saved_proto_ = mob_proto;
	DescriptorData *saved_descriptors_ = descriptor_list;
	std::size_t saved_world_size_ = world.size();
	std::vector<IndexData> index_{IndexData(9704)};
	std::unique_ptr<CharData[]> proto_{new CharData[1]};
	std::vector<std::unique_ptr<DescriptorData>> descriptors_;
	std::vector<CharData::shared_ptr> chars_;
	RoomRnum here{0};

	void SetUp() override {
		proto_[0].SetNpcAttribute(true);
		proto_[0].player_specials = player_special_data::s_for_mobiles;
		mob_index = index_.data();
		mob_proto = proto_.get();
		while (world.size() < saved_world_size_ + 1 || world.size() < 2) {
			world.push_back(new RoomData());
		}
		here = static_cast<RoomRnum>(world.size() - 1);
		descriptor_list = nullptr;
	}

	void TearDown() override {
		descriptor_list = saved_descriptors_;
		for (auto &d : descriptors_) {
			d->character.reset();
		}
		while (world.size() > saved_world_size_) {
			delete world.back();
			world.pop_back();
		}
		mob_index = saved_index_;
		mob_proto = saved_proto_;
	}

	CharData *MakeMob() {
		auto mob = std::make_shared<CharData>();
		mob->SetNpcAttribute(true);
		mob->player_specials = player_special_data::s_for_mobiles;
		mob->set_rnum(0);
		mob->SetFlag(EMobFlag::kNpc);
		mob->set_npc_name("бирюч");
		mob->set_level(30);
		mob->SetPosition(EPosition::kStand);
		mob->in_room = here;
		chars_.push_back(mob);
		return mob.get();
	}

	// Слушатель с подключением: вывод копится в его буфере.
	DescriptorData *MakeListener() {
		auto ch = std::make_shared<CharData>();
		ch->player_specials = std::make_shared<player_special_data>();
		ch->set_name("Слушатель");
		ch->set_level(10);
		ch->SetPosition(EPosition::kStand);
		ch->in_room = here;
		auto d = std::make_unique<DescriptorData>();
		d->output = d->small_outbuf;
		d->bufspace = kSmallBufsize - 1;
		d->state = EConState::kPlaying;
		d->character = ch;
		ch->desc = d.get();
		d->next = descriptor_list;
		descriptor_list = d.get();
		chars_.push_back(ch);
		descriptors_.push_back(std::move(d));
		return descriptors_.back().get();
	}

	static std::string Remembered(int list) {
		CharRemember remember;
		remember.set_num_str(Remember::MAX_REMEMBER_NUM);
		return remember.get_text(list);
	}
};

TEST_F(MobChannelTest, MobHollerGoesToMobChannel) {
	auto *mob = MakeMob();
	auto *deaf_to_holler = MakeListener();
	deaf_to_holler->character->SetFlag(EPrf::kNoHoller);
	auto *no_mobs = MakeListener();
	no_mobs->character->SetFlag(EPrf::kNoMobChannel);

	std::string text = "Набег у северных ворот, канал мобов";
	do_gen_comm(mob, text.data(), 0, kScmdHoller);

	EXPECT_NE(std::string(deaf_to_holler->output).find(text), std::string::npos) << deaf_to_holler->output;
	EXPECT_EQ(std::string(no_mobs->output).find(text), std::string::npos) << no_mobs->output;
	EXPECT_NE(Remembered(Remember::MOBS).find("Бирюч заорал : '" + text), std::string::npos)
		<< Remembered(Remember::MOBS);
	EXPECT_EQ(Remembered(Remember::GOSSIP).find(text), std::string::npos);
}

TEST_F(MobChannelTest, MobGossipGoesToMobChannel) {
	auto *mob = MakeMob();
	auto *listener = MakeListener();

	std::string text = "Болтовня моба для канала мобов";
	do_gen_comm(mob, text.data(), 0, kScmdGossip);

	EXPECT_NE(std::string(listener->output).find(text), std::string::npos) << listener->output;
	EXPECT_NE(Remembered(Remember::MOBS).find("Бирюч заметил : '" + text), std::string::npos)
		<< Remembered(Remember::MOBS);
}

// Игрок в канал мобов не пишет: его "орать" остается обычным и слушателю с выключенным
// "режим орать" не приходит.
TEST_F(MobChannelTest, PlayerHollerStaysOutOfMobChannel) {
	auto *speaker = MakeListener();
	speaker->character->set_move(100);
	auto *deaf_to_holler = MakeListener();
	deaf_to_holler->character->SetFlag(EPrf::kNoHoller);

	std::string text = "Игрок орет не в канал мобов";
	do_gen_comm(speaker->character.get(), text.data(), 0, kScmdHoller);

	EXPECT_EQ(std::string(deaf_to_holler->output).find(text), std::string::npos) << deaf_to_holler->output;
	EXPECT_EQ(Remembered(Remember::MOBS).find(text), std::string::npos);
}
} // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
