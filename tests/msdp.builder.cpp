#include <gtest/gtest.h>

#include "engine/db/db.h"
#include "engine/core/comm.h"
#include "engine/core/iosystem.h"
#if defined(HAVE_ZLIB)
#include <zlib.h>
#endif
#include "administration/privilege.h"
#include "engine/network/msdp/msdp_kills.h"
#include "engine/db/world_characters.h"
#include "engine/ui/interpreter.h"
#include "engine/ui/cmd/do_get.h"
#include "engine/ui/cmd/do_drop.h"
#include "gameplay/fight/fight.h"
#include "engine/db/world_objects.h"
#include "engine/db/obj_prototypes.h"
#include "engine/core/obj_handler.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/fight/fight_stuff.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/abilities/feats.h"
#include "engine/entities/zone.h"
#include "engine/entities/char_player.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/affects/affect_messages.h"
#include "gameplay/affects/affects_loader.h"
#include "gameplay/core/experience.h"
#include "engine/ui/interpreter.h"
#include "utils/random.h"
#include "gameplay/magic/magic_internal.h"
#include "gameplay/skills/skills.h"
#include "gameplay/skills/firstaid.h"
#include "gameplay/statistics/combat_log.h"
#include "gameplay/mechanics/damage.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/mob_races.h"
#include "gameplay/skills/skill_messages.h"
#include "engine/network/msdp/msdp.h"
#include "engine/ui/cmd/do_say.h"
#include "engine/ui/cmd/do_affects.h"
#include "gameplay/mechanics/weather.h"
#include "gameplay/magic/magic.h"
#include "gameplay/communication/talk.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/affects/room_affect_messages.h"
#include "utils/parser_wrapper.h"
#include "utils/utf8.h"
#include "utils/utils_string.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/network/telnet.h"
#include "engine/network/msdp/msdp.h"
#include "engine/core/heartbeat.h"
#include <algorithm>
#include "engine/network/msdp/msdp_services.h"
#include "engine/network/msdp/msdp_senders.h"
#include "engine/network/msdp/msdp_trade.h"
#include "engine/network/msdp/msdp_notifications.h"
#include "engine/network/msdp/msdp_constants.h"

#include <memory>
#include <utility>

class TestReporter : public ::msdp::AbstractReporter
{
public:
	TestReporter(::msdp::Variable::shared_ptr value): m_value(std::move(value)) {}

	void get(::msdp::Variable::shared_ptr& response) override { response = m_value;  }

private:
	::msdp::Variable::shared_ptr m_value;
};

TEST(MSDP_Builder, NullValue)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	::msdp::Variable::shared_ptr value;
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	EXPECT_TRUE(ss.str().empty());
}

TEST(MSDP_Builder, Variable)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	::msdp::Variable::shared_ptr value = std::make_shared<::msdp::Variable>("name",
		std::make_shared<::msdp::StringValue>("value"));
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	const char EXPECTED[] =
	{
		char(IAC), char(SB), ::msdp::constants::TELOPT_MSDP,
		::msdp::MSDP_VAR, 'n', 'a', 'm', 'e',
		::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e',
		char(IAC), char(SE)
	};

	const std::string expected(EXPECTED, sizeof(EXPECTED));
	const auto actual = ss.str();
	EXPECT_EQ(expected, actual);
}

TEST(MSDP_Builder, EmptyArray)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	::msdp::Variable::shared_ptr value = std::make_shared<::msdp::Variable>("array",
		std::make_shared<::msdp::ArrayValue>());
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	const char EXPECTED[] =
	{
		char(IAC), char(SB), ::msdp::constants::TELOPT_MSDP,
			::msdp::MSDP_VAR, 'a', 'r', 'r', 'a', 'y',
			::msdp::MSDP_VAL,
				::msdp::MSDP_ARRAY_OPEN,
				::msdp::MSDP_ARRAY_CLOSE,
		char(IAC), char(SE)
	};

	const std::string expected(EXPECTED, sizeof(EXPECTED));
	const auto actual = ss.str();
	EXPECT_EQ(expected, actual);
}

TEST(MSDP_Builder, NotEmptyArray_SingleElement)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	const auto string = std::make_shared<::msdp::StringValue>("value");
	const auto array = std::make_shared<::msdp::ArrayValue>();
	array->add(string);
	::msdp::Variable::shared_ptr value = std::make_shared<::msdp::Variable>("array", array);
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	const char EXPECTED[] =
	{
		char(IAC), char(SB), ::msdp::constants::TELOPT_MSDP,
			::msdp::MSDP_VAR, 'a', 'r', 'r', 'a', 'y',
			::msdp::MSDP_VAL,
				::msdp::MSDP_ARRAY_OPEN,
					::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e',
				::msdp::MSDP_ARRAY_CLOSE,
		char(IAC), char(SE)
	};

	const std::string expected(EXPECTED, sizeof(EXPECTED));
	const auto actual = ss.str();
	EXPECT_EQ(expected, actual);
}

TEST(MSDP_Builder, NotEmptyArray)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	const auto string1 = std::make_shared<::msdp::StringValue>("value1");
	const auto string2 = std::make_shared<::msdp::StringValue>("value2");
	
	const auto array = std::make_shared<::msdp::ArrayValue>();
	array->add(string1);
	array->add(string2);

	::msdp::Variable::shared_ptr value = std::make_shared<::msdp::Variable>("array", array);
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	const char EXPECTED[] =
	{
		char(IAC), char(SB), ::msdp::constants::TELOPT_MSDP,
			::msdp::MSDP_VAR, 'a', 'r', 'r', 'a', 'y',
			::msdp::MSDP_VAL,
				::msdp::MSDP_ARRAY_OPEN,
					::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '1',
					::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '2',
					::msdp::MSDP_ARRAY_CLOSE,
		char(IAC), char(SE)
	};

	const std::string expected(EXPECTED, sizeof(EXPECTED));
	const auto actual = ss.str();
	EXPECT_EQ(expected, actual);
}

TEST(MSDP_Builder, EmptyTable)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	::msdp::Variable::shared_ptr value = std::make_shared<::msdp::Variable>("table",
		std::make_shared<::msdp::TableValue>());
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	const char EXPECTED[] =
	{
		char(IAC), char(SB), ::msdp::constants::TELOPT_MSDP,
			::msdp::MSDP_VAR, 't', 'a', 'b', 'l', 'e',
			::msdp::MSDP_VAL,
				::msdp::MSDP_TABLE_OPEN,
				::msdp::MSDP_TABLE_CLOSE,
		char(IAC), char(SE)
	};

	const std::string expected(EXPECTED, sizeof(EXPECTED));
	const auto actual = ss.str();
	EXPECT_EQ(expected, actual);
}

TEST(MSDP_Builder, NotEmptyTable_SingleElement)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	const auto variable = std::make_shared<::msdp::Variable>("name",
		std::make_shared<::msdp::StringValue>("value"));
	const auto table = std::make_shared<::msdp::TableValue>();
	table->add(variable);

	::msdp::Variable::shared_ptr value = std::make_shared<::msdp::Variable>("table", table);
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	const char EXPECTED[] =
	{
		char(IAC), char(SB), ::msdp::constants::TELOPT_MSDP,
			::msdp::MSDP_VAR, 't', 'a', 'b', 'l', 'e',
			::msdp::MSDP_VAL,
				::msdp::MSDP_TABLE_OPEN,
					::msdp::MSDP_VAR, 'n', 'a', 'm', 'e',
					::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e',
				::msdp::MSDP_TABLE_CLOSE,
		char(IAC), char(SE)
	};

	const std::string expected(EXPECTED, sizeof(EXPECTED));
	const auto actual = ss.str();
	EXPECT_EQ(expected, actual);
}

TEST(MSDP_Builder, NotEmptyTable)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	const auto table = std::make_shared<::msdp::TableValue>();
	const auto variable1 = std::make_shared<::msdp::Variable>("name1",
		std::make_shared<::msdp::StringValue>("value1"));
	table->add(variable1);
	const auto variable2 = std::make_shared<::msdp::Variable>("name2",
		std::make_shared<::msdp::StringValue>("value2"));
	table->add(variable2);

	::msdp::Variable::shared_ptr value = std::make_shared<::msdp::Variable>("table", table);
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	const char EXPECTED[] =
	{
		char(IAC), char(SB), ::msdp::constants::TELOPT_MSDP,
			::msdp::MSDP_VAR, 't', 'a', 'b', 'l', 'e',
			::msdp::MSDP_VAL,
				::msdp::MSDP_TABLE_OPEN,
					::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', '1',
					::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '1',
					::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', '2',
					::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '2',
					::msdp::MSDP_TABLE_CLOSE,
		char(IAC), char(SE)
	};

	const std::string expected(EXPECTED, sizeof(EXPECTED));
	const auto actual = ss.str();
	EXPECT_EQ(expected, actual);
}

TEST(MSDP_Builder, ArrayOfArrays)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	const auto string1 = std::make_shared<::msdp::StringValue>("value1");
	const auto string2 = std::make_shared<::msdp::StringValue>("value2");

	const auto array = std::make_shared<::msdp::ArrayValue>();
	
	const auto nested_array1 = std::make_shared<::msdp::ArrayValue>();
	nested_array1->add(string1);
	nested_array1->add(string2);
	const auto nested_array2 = std::make_shared<::msdp::ArrayValue>();
	nested_array2->add(string2);
	nested_array2->add(string1);

	array->add(nested_array1);
	array->add(nested_array2);

	::msdp::Variable::shared_ptr value = std::make_shared<::msdp::Variable>("array", array);
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	const char EXPECTED[] =
	{
		char(IAC), char(SB), ::msdp::constants::TELOPT_MSDP,
			::msdp::MSDP_VAR, 'a', 'r', 'r', 'a', 'y',
			::msdp::MSDP_VAL,
				::msdp::MSDP_ARRAY_OPEN,
					::msdp::MSDP_VAL,
						::msdp::MSDP_ARRAY_OPEN,
							::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '1',
							::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '2',
						::msdp::MSDP_ARRAY_CLOSE,
					::msdp::MSDP_VAL,
						::msdp::MSDP_ARRAY_OPEN,
							::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '2',
							::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '1',
						::msdp::MSDP_ARRAY_CLOSE,
				::msdp::MSDP_ARRAY_CLOSE,
		char(IAC), char(SE)
	};

	const std::string expected(EXPECTED, sizeof(EXPECTED));
	const auto actual = ss.str();
	EXPECT_EQ(expected, actual);
}

TEST(MSDP_Builder, ArrayOfTables)
{
	std::stringstream ss;
	::msdp::StreamSender sender(ss);

	const auto variable1 = std::make_shared<::msdp::Variable>("name1",
		std::make_shared<::msdp::StringValue>("value1"));
	const auto variable2 = std::make_shared<::msdp::Variable>("name2",
		std::make_shared<::msdp::StringValue>("value2"));

	const auto array = std::make_shared<::msdp::ArrayValue>();

	const auto nested_table1 = std::make_shared<::msdp::TableValue>();
	nested_table1->add(variable1);
	nested_table1->add(variable2);
	const auto nested_table2 = std::make_shared<::msdp::TableValue>();
	nested_table2->add(variable2);
	nested_table2->add(variable1);

	array->add(nested_table1);
	array->add(nested_table2);

	::msdp::Variable::shared_ptr value = std::make_shared<::msdp::Variable>("array", array);
	sender.send(std::make_shared<TestReporter>(std::move(value)));

	const char EXPECTED[] =
	{
		char(IAC), char(SB), ::msdp::constants::TELOPT_MSDP,
			::msdp::MSDP_VAR, 'a', 'r', 'r', 'a', 'y',
			::msdp::MSDP_VAL,
				::msdp::MSDP_ARRAY_OPEN,
					::msdp::MSDP_VAL,
						::msdp::MSDP_TABLE_OPEN,
							::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', '1',
							::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '1',
							::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', '2',
							::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '2',
						::msdp::MSDP_TABLE_CLOSE,
					::msdp::MSDP_VAL,
						::msdp::MSDP_TABLE_OPEN,
							::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', '2',
							::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '2',
							::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', '1',
							::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', '1',
						::msdp::MSDP_TABLE_CLOSE,
				::msdp::MSDP_ARRAY_CLOSE,
		char(IAC), char(SE)
	};

	const std::string expected(EXPECTED, sizeof(EXPECTED));
	const auto actual = ss.str();
	EXPECT_EQ(expected, actual);
}

/*
TODO: Implement following unit tests:
  * building response with table of arrays
  * building response with table of tables
  * building of mixed structure
*/

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :

#include "administration/accounts.h"
#include "engine/scripting/dg_scripts.h"
#include "engine/ui/cmd/do_quest.h"
#include "gameplay/ai/spec_procs.h"
#include "gameplay/quests/daily_quest.h"
#include "utils/buffered_file_writer.h"

#include <filesystem>
#include <fstream>

void find_replacement(void* go, Script* sc, Trigger* trig, int type, char* var, char* field,
	char* subfield, char* str, size_t str_size);

namespace msdp_room_view_tests {

class RoomView : public ::testing::Test {
 protected:
	DescriptorData descriptor;
	CharData::shared_ptr viewer = std::make_shared<CharData>();
	CharData::shared_ptr npc = std::make_shared<CharData>();
	const size_t old_size = world.size();
	const RoomRnum old_top = top_of_world;

	void SetUp() override {
		if (world.empty()) {
			world.push_back(new RoomData());
		}
		auto *room = new RoomData();
		room->sector_type = ESector::kCity;
		room->light = 1;
		room->description_num = GlobalObjects::descriptions().add("&GForest&n\1path\r\n");
		world.push_back(room);
		top_of_world = static_cast<RoomRnum>(world.size() - 1);
		descriptor.keytable = kCodePageUTF8;
		descriptor.character = viewer;
		descriptor.state = EConState::kPlaying;
		viewer->desc = &descriptor;
		viewer->player_specials = std::make_shared<player_special_data>();
		viewer->SetPosition(EPosition::kStand);
		viewer->in_room = top_of_world;
		npc->SetNpcAttribute(true);
		npc->player_specials = player_special_data::s_for_mobiles;
		npc->SetFlag(EMobFlag::kNpc);
		npc->set_name("Wolf");
		npc->SetPosition(EPosition::kFight);
		npc->in_room = top_of_world;
		room->people = {viewer.get(), npc.get()};
	}

	void TearDown() override {
		npc->SetEnemy(nullptr);
		viewer->SetEnemy(nullptr);
		viewer->desc = nullptr;
		viewer->in_room = npc->in_room = kNowhere;
		while (world.size() > old_size) {
			delete world.back();
			world.pop_back();
		}
		top_of_world = old_top;
	}

	std::string Snapshot() {
		std::stringstream out;
		msdp::StreamSender(out).send(msdp::RoomViewReporter::create(&descriptor));
		return out.str();
	}
};

class MSDP_Events : public RoomView {
 protected:
	void SetUp() override {
		RoomView::SetUp();
		descriptor.output = descriptor.small_outbuf;
		descriptor.bufptr = 0;
		descriptor.bufspace = kSmallBufsize - 1;
		*descriptor.output = '\0';
		descriptor.msdp_support(true);
		world[viewer->in_room]->vnum = 4007;
		character_list.push_front(npc);
	}

	void TearDown() override {
		character_list.remove(npc);
		RoomView::TearDown();
	}

	std::string Command(const std::string &action, const std::string &name) {
		std::string wire{char(IAC), char(SB), msdp::constants::TELOPT_MSDP, msdp::MSDP_VAR};
		wire += action;
		wire += msdp::MSDP_VAL;
		wire += name;
		wire += char(IAC);
		wire += char(SE);
		descriptor.pending_output.clear();
		EXPECT_EQ(msdp::handle_conversation(&descriptor, wire.data(), wire.size()), wire.size());
		return descriptor.pending_output;
	}
};

class MSDP_Affects : public MSDP_Events
{
 protected:
	static void SetUpTestSuite()
	{
		affects::AffectMessagesLoader().Reload(parser_wrapper::DataNode("cfg/messages/ru/affect_msg.xml"));
	}

	void SetUp() override
	{
		MSDP_Events::SetUp();
		viewer->SetNpcAttribute(false);
		viewer->set_uid(987654);
		viewer->set_level(10);
	}

	void TearDown() override
	{
		viewer->affected.clear();
		viewer->equipment[EEquipPos::kFingerR] = nullptr;
		viewer->equipment[EEquipPos::kFingerL] = nullptr;
		MSDP_Events::TearDown();
	}

	Affect<EApply>::shared_ptr Add(int duration, long caster)
	{
		auto effect = std::make_shared<Affect<EApply>>();
		effect->affect_type = EAffect::kMagicStrength;
		effect->location = EApply::kStr;
		effect->modifier = 2;
		effect->duration = duration;
		effect->caster_id = caster;
		viewer->affected.push_back(effect);
		return effect;
	}

	ObjData::shared_ptr Ring(EEquipPos slot, long uid, const std::string& name)
	{
		auto ring = std::make_shared<ObjData>(CObjectPrototype(6742));
		ring->set_uid(uid);
		ring->set_short_description(name);
		viewer->equipment[slot] = ring.get();
		Add(-1, uid)->battleflag.set(kAfFromEquipment);
		return ring;
	}

	std::string Update()
	{
		descriptor.pending_output.clear();
		descriptor.msdp_update_affects();
		return descriptor.pending_output;
	}

	std::string Text()
	{
		char all[] = "все";
		do_affects(viewer.get(), all, 0, 0);
		return descriptor.output;
	}
};

TEST_F(MSDP_Affects, EmptySnapshotDiscoverySubscriptionAndExplicitSend)
{
	EXPECT_NE(Command("LIST", "REPORTABLE_VARIABLES").find("\2AFFECTS\2"), std::string::npos);
	EXPECT_TRUE(Update().empty());
	EXPECT_FALSE(descriptor.msdp_affects);
	const auto full = Command("REPORT", "AFFECTS");
	EXPECT_NE(full.find("AFFECTS\2\3\1REV\2" "1\1FULL\2" "1\1EFFECTS\2\5\6\1REMOVED\2\5\6"), std::string::npos);
	EXPECT_EQ(Command("SEND", "AFFECTS"), full);
	EXPECT_TRUE(Command("REPORT", "AFFECTS").empty());
	EXPECT_TRUE(Update().empty());
	EXPECT_TRUE(Command("UNREPORT", "AFFECTS").empty());
	Add(10, 0);
	EXPECT_TRUE(Update().empty());
	EXPECT_NE(Command("SEND", "AFFECTS").find("FULL\2" "1"), std::string::npos);
	EXPECT_NE(Command("REPORT", "AFFECTS").find("EFFECT_ID"), std::string::npos);
}

TEST_F(MSDP_Affects, TwoRingsHaveSeparateIdsAndLosingOneOnlyRemovesItsId)
{
	const auto right = Ring(EEquipPos::kFingerR, 778812, "золотое кольцо");
	const auto left = Ring(EEquipPos::kFingerL, 778813, "медное кольцо");
	const auto packet = Command("REPORT", "AFFECTS");
	const auto text = Text();
	EXPECT_NE(packet.find("EFFECT_ID\2" "1"), std::string::npos);
	EXPECT_NE(packet.find("EFFECT_ID\2" "2"), std::string::npos);
	EXPECT_NE(packet.find("STAT\2STR\1DELTA\2" "2\1PERMANENT\2" "1"), std::string::npos);
	EXPECT_EQ(packet.find("TIME_"), std::string::npos);
	EXPECT_EQ(packet.find("77881"), std::string::npos);
	for (const auto* word : {"волшебная сила", "золотое кольцо", "медное кольцо", "правый", "левый"})
	{
		EXPECT_NE(packet.find(word), std::string::npos);
		EXPECT_NE(text.find(word), std::string::npos);
	}
	EXPECT_NE(text.find("сила +2"), std::string::npos);
	EXPECT_NE(text.find("(постоянно)"), std::string::npos);
	viewer->equipment[EEquipPos::kFingerR] = nullptr;
	viewer->affected.pop_front();
	const auto removed = Update();
	EXPECT_NE(removed.find("FULL\2" "0\1EFFECTS\2\5\6\1REMOVED\2\5\2" "1\6"), std::string::npos);
	const auto rest = Command("SEND", "AFFECTS");
	EXPECT_NE(rest.find("EFFECT_ID\2" "2"), std::string::npos);
	EXPECT_EQ(rest.find("золотое"), std::string::npos);
	EXPECT_NE(rest.find("медное кольцо"), std::string::npos);
}

TEST_F(MSDP_Affects, HiddenEquipmentNeverBecomesASelfCastOrRevealsItsName)
{
	auto ring = Ring(EEquipPos::kFingerL, viewer->get_uid(), "кольцо");
	const auto initial = Command("REPORT", "AFFECTS");
	EXPECT_NE(initial.find("SOURCE\2кольцо"), std::string::npos);
	AFF_FLAGS(viewer.get()).set(EAffect::kBlind);
	const auto packet = Update();
	AFF_FLAGS(viewer.get()).unset(EAffect::kBlind);
	viewer->equipment[EEquipPos::kFingerL] = nullptr;
	EXPECT_TRUE(Update().empty());
	EXPECT_NE(packet.find("EFFECT_ID\2" "1"), std::string::npos);
	EXPECT_EQ(packet.find("SOURCE"), std::string::npos);
	EXPECT_EQ(packet.find("SLOT"), std::string::npos);
	viewer->equipment[EEquipPos::kFingerL] = ring.get();
	viewer->affected.front()->battleflag.set(kAfFromSet);
	const auto set = Update();
	EXPECT_NE(set.find("SOURCE\2комплект"), std::string::npos);
	EXPECT_EQ(set.find("кольцо"), std::string::npos);
	EXPECT_EQ(set.find("SLOT"), std::string::npos);
}

TEST_F(MSDP_Affects, DurationChangesOnlyAtTheSameBoundaryAsText)
{
	auto effect = Add(kSecsPerMudHour, viewer->get_uid());
	Add(-1, 0);
	const auto first = Command("REPORT", "AFFECTS");
	EXPECT_NE(first.find("SOURCE\2вы"), std::string::npos);
	EXPECT_NE(first.find("TIME_LEFT\2" "2\1TIME_UNIT\2MUD_HOUR"), std::string::npos);
	EXPECT_NE(Text().find("(2 часа)"), std::string::npos);
	--effect->duration;
	EXPECT_TRUE(Update().empty());
	--effect->duration;
	const auto packet = Update();
	EXPECT_NE(packet.find("REV\2" "2\1FULL\2" "0"), std::string::npos);
	EXPECT_NE(packet.find("TIME_LEFT\2<1"), std::string::npos);
	EXPECT_EQ(packet.find("EFFECT_ID\2" "2"), std::string::npos);
	EXPECT_NE(Text().find("(менее часа)"), std::string::npos);
	effect->duration = kSecsPerMudHour * 3;
	effect->stacks = 3;
	effect->modifier = -4;
	const auto extension = Update();
	EXPECT_NE(extension.find("EFFECT_ID\2" "1"), std::string::npos);
	EXPECT_NE(extension.find("TIME_LEFT\2" "4"), std::string::npos);
	EXPECT_NE(extension.find("STACKS\2" "3"), std::string::npos);
	EXPECT_NE(extension.find("DELTA\2-4"), std::string::npos);
	EXPECT_NE(Text().find("сила -4"), std::string::npos);
	EXPECT_NE(Text().find("[x3]"), std::string::npos);
}

TEST_F(MSDP_Affects, ReapplicationKeepsNumberButFreshCastGetsNewNumber)
{
	auto effect = Add(10, viewer->get_uid());
	const auto first = Command("REPORT", "AFFECTS");
	ASSERT_NE(first.find("EFFECT_ID\2" "1"), std::string::npos);
	auto recast = *effect;
	recast.duration = kSecsPerMudHour;
	ImposeAffectNoRecalc(viewer.get(), recast, false, true, false, false);
	const auto refresh = Update();
	EXPECT_NE(refresh.find("EFFECT_ID\2" "1"), std::string::npos);
	EXPECT_NE(refresh.find("TIME_LEFT\2" "2"), std::string::npos);
	EXPECT_NE(refresh.find("REMOVED\2\5\6"), std::string::npos);
	recast.duration *= 2;
	ImposeAffect(viewer.get(), recast, false, true, false, false);
	const auto longer = Update();
	EXPECT_NE(longer.find("EFFECT_ID\2" "1"), std::string::npos);
	EXPECT_NE(longer.find("TIME_LEFT\2" "3"), std::string::npos);
	viewer->affected.clear();
	Add(10, viewer->get_uid());
	const auto replaced = Update();
	EXPECT_NE(replaced.find("EFFECT_ID\2" "2"), std::string::npos);
	EXPECT_NE(replaced.find("REMOVED\2\5\2" "1\6"), std::string::npos);
}

TEST_F(MSDP_Affects, UnknownSourceAndInternalValuesStayPrivate)
{
	auto effect = Add(1, 333777);
	effect->location = EApply::kReligion;
	effect->modifier = 663322;
	effect->potency = 85.0f;
	auto unknown = Add(1, viewer->get_uid());
	unknown->affect_type = EAffect::kUndefined;
	const auto packet = Command("SEND", "AFFECTS");
	for (const auto* hidden : {"SOURCE", "333777", "987654", "663322", "STAT", "DELTA", "85.0"})
	{
		EXPECT_EQ(packet.find(hidden), std::string::npos);
	}
	EXPECT_EQ(Text().find("663322"), std::string::npos);
}

TEST_F(MSDP_Affects, PulseTimerAndPermanentFlagUseDifferentUnits)
{
	auto effect = Add(-1, 0);
	effect->battleflag.set(kAfPulsedec);
	const auto packet = Command("REPORT", "AFFECTS");
	EXPECT_NE(packet.find("PERMANENT\2" "1"), std::string::npos);
	EXPECT_EQ(packet.find("TIME_"), std::string::npos);
	effect->battleflag.set(kAfBattledec);
	effect->duration = 51 * kSecsPerMudHour;
	EXPECT_NE(Update().find("TIME_LEFT\2" "2"), std::string::npos);
}

TEST_F(MSDP_Affects, LoginDisconnectAndMissingRoomDoNotSendOldEffects)
{
	Add(10, 0);
	EXPECT_FALSE(Command("REPORT", "AFFECTS").empty());
	descriptor.state = EConState::kMenu;
	EXPECT_TRUE(Command("SEND", "AFFECTS").empty());
	EXPECT_FALSE(descriptor.msdp_affects);
	descriptor.state = EConState::kPlaying;
	viewer->desc = nullptr;
	EXPECT_TRUE(Update().empty());
	viewer->desc = &descriptor;
	viewer->SetNpcAttribute(true);
	EXPECT_TRUE(Update().empty());
	viewer->SetNpcAttribute(false);
	const auto room = viewer->in_room;
	viewer->in_room = kNowhere;
	EXPECT_TRUE(Update().empty());
	viewer->in_room = room;
	EXPECT_NE(Update().find("FULL\2" "1"), std::string::npos);
	descriptor.msdp_support(false);
	EXPECT_FALSE(descriptor.msdp_affects);
	EXPECT_TRUE(Command("SEND", "AFFECTS").empty());
	descriptor.msdp_support(true);
	EXPECT_NE(Update().find("FULL\2" "1"), std::string::npos);
}

TEST_F(MSDP_Affects, HeartbeatRemovesTheLastEffectAndEncodingChangeResendsFullList)
{
	Add(5, 0);
	EXPECT_FALSE(Command("REPORT", "AFFECTS").empty());
	descriptor.keytable = 1;
	EXPECT_NE(Update().find("FULL\2" "1"), std::string::npos);
	viewer->affected.clear();
	descriptor.pending_output.clear();
	const auto& steps = MUD::heartbeat().steps();
	const auto step = std::find_if(steps.begin(), steps.end(), [](const Heartbeat::PulseStep& entry)
	{
		return entry.name() == "MSDP room view";
	});
	ASSERT_NE(step, steps.end());
	auto* saved = descriptor_list;
	descriptor_list = &descriptor;
	step->action()->perform(0, 0);
	descriptor_list = saved;
	EXPECT_NE(descriptor.pending_output.find("REMOVED\2\5\2" "1\6"), std::string::npos);
	EXPECT_TRUE(Update().empty());
}

TEST_F(MSDP_Affects, SummaryKeepsPermanentAndTimedSourcesTogether)
{
	Add(-1, 0)->battleflag.set(kAfPulsedec);
	Add(kSecsPerMudHour, viewer->get_uid());
	char summary[] = "";
	do_affects(viewer.get(), summary, 0, 0);
	const std::string result = descriptor.output;
	EXPECT_NE(result.find("(постоянно)"), std::string::npos);
	EXPECT_NE(result.find("[x2] временный (2 часа)"), std::string::npos);
	EXPECT_EQ(result.find("источник"), std::string::npos);
}

TEST_F(MSDP_Affects, StrengthSpellRefreshesTheSameRowAlongsideEquipment)
{
	affects::AffectsLoader().Load(parser_wrapper::DataNode("cfg/affects/affects.xml"));
	MUD::Spells().Reload(parser_wrapper::DataNode(std::string("cfg/spells.xml")).Children("spell"));
	const auto ring = Ring(EEquipPos::kFingerR, 67890, "перстень");
	const auto cast = [this]()
	{
		ActionContext context(viewer.get(), ESpell::kStrength, 30, RollResult{});
		context.cvict = viewer.get();
		EXPECT_EQ(CastAffect(context), EStageResult::kSuccess);
	};
	cast();
	cast();
	ASSERT_FALSE(descriptor.msdp_affects);
	ASSERT_EQ(viewer->affected.size(), 2u);
	const auto effect = viewer->affected.front();
	ASSERT_FALSE(effect->battleflag.get(kAfFromEquipment));
	effect->duration = 1;
	const auto before = Command("REPORT", "AFFECTS");
	ASSERT_NE(before.find("EFFECT_ID\2" "1"), std::string::npos);
	ASSERT_NE(before.find("TIME_LEFT\2<1"), std::string::npos);
	cast();
	ASSERT_EQ(viewer->affected.size(), 2u);
	const auto changed = Update();
	EXPECT_NE(changed.find("EFFECT_ID\2" "1"), std::string::npos);
	EXPECT_NE(changed.find("SOURCE\2вы"), std::string::npos);
	EXPECT_NE(changed.find("TIME_UNIT\2MUD_HOUR"), std::string::npos);
	EXPECT_EQ(changed.find("TIME_LEFT\2<1"), std::string::npos);
	EXPECT_EQ(changed.find("перстень"), std::string::npos);
	EXPECT_NE(changed.find("REMOVED\2\5\6"), std::string::npos);
}

TEST_F(MSDP_Affects, SwitchingCharactersDoesNotReuseThePreviousList)
{
	Add(1, 0);
	ASSERT_NE(Command("REPORT", "AFFECTS").find("EFFECT_ID"), std::string::npos);
	auto other = std::make_shared<CharData>();
	other->SetNpcAttribute(false);
	other->in_room = viewer->in_room;
	other->desc = &descriptor;
	descriptor.character = other;
	const auto packet = Update();
	EXPECT_NE(packet.find("FULL\2" "1\1EFFECTS\2\5\6\1REMOVED\2\5\6"), std::string::npos);
	other->desc = nullptr;
	other->in_room = kNowhere;
	descriptor.character = viewer;
	EXPECT_NE(Update().find("FULL\2" "1"), std::string::npos);
}

TEST_F(MSDP_Affects, RefreshBeforeFirstDeliveryDoesNotRemoveAnUnseenEffect)
{
	ASSERT_NE(Command("REPORT", "AFFECTS").find("EFFECTS\2\5\6"), std::string::npos);
	auto cast = *Add(1, viewer->get_uid());
	cast.duration = kSecsPerMudHour;
	ImposeAffectNoRecalc(viewer.get(), cast, false, true, false, false);
	const auto first = Update();
	EXPECT_NE(first.find("EFFECT_ID\2" "1"), std::string::npos);
	EXPECT_NE(first.find("TIME_LEFT\2" "2"), std::string::npos);
	EXPECT_NE(first.find("REMOVED\2\5\6"), std::string::npos);
	EXPECT_TRUE(Update().empty());
}

TEST_F(MSDP_Affects, RefreshWhileDisconnectedAppearsInNextFullList)
{
	auto cast = *Add(1, viewer->get_uid());
	ASSERT_FALSE(Command("REPORT", "AFFECTS").empty());
	viewer->desc = nullptr;
	descriptor.character.reset();
	cast.duration = kSecsPerMudHour;
	ImposeAffectNoRecalc(viewer.get(), cast, false, true, false, false);
	descriptor.pending_output.clear();
	descriptor.msdp_update_affects(true);
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_FALSE(descriptor.msdp_affects);
	descriptor.character = viewer;
	viewer->desc = &descriptor;
	const auto reconnected = Update();
	EXPECT_NE(reconnected.find("FULL\2" "1"), std::string::npos);
	EXPECT_NE(reconnected.find("TIME_LEFT\2" "2"), std::string::npos);
}

TEST_F(MSDP_Affects, DisabledProtocolAndPurgedOwnerSuppressExplicitSnapshot)
{
	Add(1, viewer->get_uid());
	descriptor.msdp_support(false);
	descriptor.msdp_update_affects(true);
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_FALSE(descriptor.msdp_affects);
	descriptor.msdp_support(true);
	ASSERT_FALSE(Command("REPORT", "AFFECTS").empty());
	viewer->set_purged(true);
	const auto packet = Command("SEND", "AFFECTS");
	viewer->set_purged(false);
	EXPECT_TRUE(packet.empty());
	EXPECT_FALSE(descriptor.msdp_affects);
	EXPECT_NE(Update().find("FULL\2" "1"), std::string::npos);
}

TEST_F(MSDP_Affects, ZeroModifierIsOmittedAndTimedSummaryHasNoPermanentLabel)
{
	auto effect = Add(kSecsPerMudHour, 0);
	effect->modifier = 0;
	const auto first = Command("REPORT", "AFFECTS");
	EXPECT_EQ(first.find("STAT"), std::string::npos);
	EXPECT_EQ(first.find("DELTA"), std::string::npos);
	char summary[] = "";
	do_affects(viewer.get(), summary, 0, 0);
	const std::string result = descriptor.output;
	EXPECT_NE(result.find("(2 часа)"), std::string::npos);
	EXPECT_EQ(result.find("постоянно"), std::string::npos);
	effect->modifier = 1;
	EXPECT_NE(Update().find("STAT\2STR\1DELTA\2" "1"), std::string::npos);
	effect->modifier = 0;
	const auto cleared = Update();
	EXPECT_NE(cleared.find("EFFECT_ID\2" "1"), std::string::npos);
	EXPECT_EQ(cleared.find("STAT"), std::string::npos);
	EXPECT_EQ(cleared.find("DELTA"), std::string::npos);
}

TEST_F(MSDP_Affects, ImmortalDetailDoesNotDuplicateModifierOrExposePotencyOverMsdp)
{
	viewer->set_name("Стрибог");
	viewer->set_level(kLvlImmortal);
	Add(1, viewer->get_uid())->potency = 72.5f;
	const auto text = Text();
	EXPECT_NE(text.find("к параметру: сила"), std::string::npos);
	EXPECT_NE(text.find("72.5"), std::string::npos);
	EXPECT_EQ(text.find("сила +2"), std::string::npos);
	const auto packet = Command("SEND", "AFFECTS");
	EXPECT_EQ(packet.find("72.5"), std::string::npos);
	EXPECT_NE(packet.find("STAT\2STR\1DELTA\2" "2"), std::string::npos);
}

TEST_F(MSDP_Affects, ChangingJustTheSlotOrItemNameRefreshesTheSameSource)
{
	const auto ring = Ring(EEquipPos::kFingerR, 32456, "перстень");
	ASSERT_NE(Command("REPORT", "AFFECTS").find("правый"), std::string::npos);
	viewer->equipment[EEquipPos::kFingerR] = nullptr;
	viewer->equipment[EEquipPos::kFingerL] = ring.get();
	const auto moved = Update();
	EXPECT_NE(moved.find("EFFECT_ID\2" "1"), std::string::npos);
	EXPECT_NE(moved.find("левый"), std::string::npos);
	EXPECT_EQ(moved.find("правый"), std::string::npos);
	ring->set_short_description("янтарный перстень");
	EXPECT_NE(Update().find("SOURCE\2янтарный перстень"), std::string::npos);
	EXPECT_TRUE(Update().empty());
}

TEST_F(MSDP_Affects, IndependentChangesOfValueStacksStatAndNameAreDelivered)
{
	auto effect = Add(1, 0);
	ASSERT_FALSE(Command("REPORT", "AFFECTS").empty());
	effect->modifier = 4;
	EXPECT_NE(Update().find("DELTA\2" "4"), std::string::npos);
	effect->stacks = 2;
	EXPECT_NE(Update().find("STACKS\2" "2"), std::string::npos);
	effect->location = EApply::kDex;
	EXPECT_NE(Update().find("STAT\2DEX"), std::string::npos);
	effect->affect_type = EAffect::kBlind;
	EXPECT_NE(Update().find("NAME\2слепота"), std::string::npos);
	effect->potency += 1;
	EXPECT_TRUE(Update().empty());
}

TEST_F(MSDP_Events, SendAndReportShareTheSameVisibleRevision) {
	const auto first = Command("REPORT", "ROOM_VIEW");
	EXPECT_NE(first.find("ROOM_ID\2" "4007\1"), std::string::npos);
	EXPECT_NE(first.find("REV\2" "1\4"), std::string::npos);
	EXPECT_EQ(Command("SEND", "ROOM_VIEW"), first);
	descriptor.pending_output.clear();
	descriptor.msdp_update_room_view();
	EXPECT_TRUE(descriptor.pending_output.empty());
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	const auto hidden = Command("SEND", "ROOM_VIEW");
	EXPECT_NE(hidden.find("REV\2" "2\4"), std::string::npos);
	EXPECT_EQ(hidden.find("Wolf"), std::string::npos);
	npc->set_name("Скрытое изменение");
	descriptor.pending_output.clear();
	descriptor.msdp_update_room_view();
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_EQ(Command("SEND", "ROOM_VIEW"), hidden);
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	descriptor.pending_output.clear();
	descriptor.msdp_update_room_view();
	const auto updated = descriptor.pending_output;
	EXPECT_NE(updated.find("REV\2" "3\4"), std::string::npos);
	EXPECT_EQ(Command("SEND", "ROOM_VIEW"), updated);
}

TEST_F(MSDP_Events, MapNumberFollowsCopiedZoneAndDisappearsWhenBlind) {
	auto *room = world[viewer->in_room];
	const auto zone = room->zone_rn;
	room->zone_rn = static_cast<ZoneRnum>(zone_table.size());
	zone_table.emplace_back();
	zone_table.back().copy_from_zone = 72;
	EXPECT_NE(Snapshot().find("ROOM_ID\2" "7207\1"), std::string::npos);
	room->zone_rn = zone;
	zone_table.pop_back();
	AFF_FLAGS(viewer.get()).set(EAffect::kBlind);
	const auto blind = Snapshot();
	EXPECT_NE(blind.find("ROOM_ID\2\1"), std::string::npos);
	room->vnum = 4021;
	EXPECT_EQ(Snapshot(), blind);
	AFF_FLAGS(viewer.get()).unset(EAffect::kBlind);
	EXPECT_NE(Snapshot().find("ROOM_ID\2" "4021\1"), std::string::npos);
}

TEST_F(MSDP_Events, SameDescriptionInDifferentRoomsChangesTheRevision) {
	auto *room = world[viewer->in_room];
	room->people.remove(npc.get());
	const auto first = Snapshot();
	auto *next = new RoomData();
	next->vnum = 4008;
	next->description_num = room->description_num;
	next->light = room->light;
	next->sector_type = room->sector_type;
	world.push_back(next);
	top_of_world = static_cast<RoomRnum>(world.size() - 1);
	viewer->in_room = top_of_world;
	const auto second = Snapshot();
	EXPECT_NE(first.find("ROOM_ID\2" "4007\1"), std::string::npos);
	EXPECT_NE(second.find("ROOM_ID\2" "4008\1"), std::string::npos);
	EXPECT_NE(second.find("REV\2" "2\4"), std::string::npos);
}

TEST_F(MSDP_Events, ActivityChangesWithoutChangingPosition) {
	npc->SetPosition(EPosition::kStand);
	const auto first = Command("REPORT", "ROOM_VIEW");
	ASSERT_NE(first.find("POSITION\2STANDING\1ACTIVITY\2\1"), std::string::npos);
	descriptor.pending_output.clear();
	AFF_FLAGS(npc.get()).set(EAffect::kFly);
	descriptor.msdp_update_room_view();
	EXPECT_NE(descriptor.pending_output.find("POSITION\2STANDING\1ACTIVITY\2FLYING\1"), std::string::npos);
	AFF_FLAGS(npc.get()).unset(EAffect::kFly);
	world[viewer->in_room]->sector_type = ESector::kWaterSwim;
	EXPECT_NE(Snapshot().find("ACTIVITY\2SWIMMING\1"), std::string::npos);
	world[viewer->in_room]->sector_type = ESector::kCity;
	EXPECT_NE(Snapshot().find("ACTIVITY\2\1"), std::string::npos);
	npc->SetPosition(EPosition::kFight);
	npc->SetEnemy(viewer.get());
	EXPECT_NE(Snapshot().find("ACTIVITY\2FIGHTING\1"), std::string::npos);
	npc->SetEnemy(nullptr);
	EXPECT_EQ(Snapshot().find("ACTIVITY\2FIGHTING"), std::string::npos);
}

TEST_F(MSDP_Events, LongDescriptionDoesNotDiscloseHiddenActivity) {
	npc->SetPosition(EPosition::kStand);
	GET_DEFAULT_POS(npc.get()) = EPosition::kStand;
	npc->player_data.long_descr = "Ворожея шепчет над чашей.";
	AFF_FLAGS(npc.get()).set(EAffect::kFly);
	const auto wire = Snapshot();
	EXPECT_NE(wire.find("Ворожея шепчет"), std::string::npos);
	EXPECT_NE(wire.find("ACTIVITY\2\1"), std::string::npos);
}

TEST_F(MSDP_Events, TextAndEventsStayInOrderAndSnoopGetsOneCopy)
{
	Command("REPORT", "GAME_EVENT");
	Command("REPORT", "COMBAT_EVENT");
	DescriptorData observer;
	observer.output = observer.small_outbuf;
	observer.bufspace = kSmallBufsize - 1;
	descriptor.snoop_by = &observer;
	descriptor.has_prompt = 1;
	SendMsgToChar("&GЗаголовок&n\r\n", viewer.get());
	msdp::SendGame(viewer.get(), msdp::Category::kRoom, "Описание\r\n");
	SendMsgToChar("Выходы\r\n", viewer.get());
	msdp::SendGame(viewer.get(), msdp::Category::kCombat, "Первый удар\r\n");
	descriptor.snoop_by = nullptr;

	const auto& wire = descriptor.pending_output;
	const auto title = wire.find("Заголовок");
	const auto description = wire.find("Описание");
	const auto exits = wire.find("Выходы");
	const auto hit = wire.find("Первый удар");
	ASSERT_NE(hit, std::string::npos);
	EXPECT_LT(title, description);
	EXPECT_LT(description, exits);
	EXPECT_LT(exits, hit);
	EXPECT_TRUE(wire.starts_with("\r\n"));
	EXPECT_EQ(wire.find("&G"), std::string::npos);
	EXPECT_NE(wire.find("COMBAT_EVENT", hit), std::string::npos);
	EXPECT_EQ(descriptor.has_prompt, 0);
	EXPECT_STREQ(descriptor.output, "");
	EXPECT_STREQ(observer.output, "% &GЗаголовок&n\r\n%%% Описание\r\n%%% Выходы\r\n%%% Первый удар\r\n%%");
}

TEST_F(MSDP_Events, OnlyEventsDoNotRequestAnotherPrompt)
{
	Command("REPORT", "GAME_EVENT");
	descriptor.has_prompt = 1;
	msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "Реплика");
	EXPECT_EQ(iosystem::ChooseOutputPass(descriptor.has_prompt != 0, *descriptor.output != '\0',
		descriptor.HasOutputTail()), iosystem::EOutputPass::kTailOnly);
	EXPECT_EQ(descriptor.pending_output.find("Реплика"), descriptor.pending_output.rfind("Реплика"));
	EXPECT_NE(descriptor.pending_output.find("Реплика"), std::string::npos);
}

TEST_F(MSDP_Events, OverflowBeforeEventIsReportedInOrder)
{
	Command("REPORT", "GAME_EVENT");
	// Даже если первая же строка не поместилась, предупреждение должно прийти до события.
	descriptor.bufptr = static_cast<size_t>(~0ull);
	msdp::SendGame(viewer.get(), msdp::Category::kRoom, "Описание");
	const auto& wire = descriptor.pending_output;
	ASSERT_NE(wire.find("Описание"), std::string::npos);
	EXPECT_LT(wire.find("***ПЕРЕПОЛНЕНИЕ***"), wire.find("Описание"));
	EXPECT_EQ(descriptor.bufptr, 0u);
	SendMsgToChar("Выходы", viewer.get());
	EXPECT_STREQ(descriptor.output, "Выходы");
}

TEST_F(MSDP_Events, EventOnlyDescriptorDoesNotNeedATextBuffer)
{
	Command("REPORT", "GAME_EVENT");
	descriptor.output = nullptr;
	msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "Шёпот");
	EXPECT_EQ(descriptor.output, nullptr);
	EXPECT_NE(descriptor.pending_output.find("TEXT\2Шепот"), std::string::npos);
	descriptor.output = descriptor.small_outbuf;
}

TEST_F(MSDP_Events, DetachedPlayerHasNoPromptOrEmptySnoopMessage)
{
	DescriptorData observer;
	observer.output = observer.small_outbuf;
	observer.bufspace = kSmallBufsize - 1;
	descriptor.snoop_by = &observer;
	descriptor.character.reset();
	EXPECT_EQ(iosystem::process_output(&descriptor), 1);
	descriptor.snoop_by = nullptr;
	EXPECT_FALSE(descriptor.HasOutputTail());
	EXPECT_STREQ(observer.output, "");
}

TEST_F(MSDP_Events, ExpandingColorsDoNotOverwriteTheNextEvent)
{
	Command("REPORT", "GAME_EVENT");
	viewer->set_name("Читатель");
	std::string colors;
	for (int i = 0; i < 14000; ++i)
	{
		colors += "&G";
	}
	// Сдвигаем границу обрезки на байт, чтобы она попала и внутрь буквы, и между буквами.
	for (const auto* prefix : {"", "x"})
	{
		std::string line = colors + prefix;
		for (int i = 0; i < 1000; ++i)
		{
			line += "Я";
		}
		descriptor.pending_output.clear();
		SendMsgToChar(line, viewer.get());
		msdp::SendGame(viewer.get(), msdp::Category::kRoom, "Двор");
		const auto& wire = descriptor.pending_output;
		const auto event = wire.find("GAME_EVENT");
		const auto warning = wire.find("***ПЕРЕПОЛНЕНИЕ***\r\n");
		ASSERT_NE(event, std::string::npos);
		ASSERT_LT(warning, event);
		EXPECT_EQ(utf8::find_invalid(std::string_view(wire).substr(0, warning)), std::string_view::npos);
		EXPECT_NE(wire.find("TEXT\2Двор", event), std::string::npos);
		EXPECT_EQ(descriptor.output, descriptor.small_outbuf);
		EXPECT_EQ(descriptor.bufptr, 0u);
	}
}

TEST_F(MSDP_Events, BrokenEscapeKeepsTheRestOfTheMessage)
{
	Command("REPORT", "GAME_EVENT");
	msdp::SendGame(viewer.get(), msdp::Category::kRoom, "[1]\033Голос\033[0m\033[31");
	EXPECT_NE(descriptor.pending_output.find("TEXT\2[1]Голос[31\1"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find('\033'), std::string::npos);
}

TEST_F(MSDP_Events, TellDoesNotRevealAnIdWhenRoomNumberIsUnavailable)
{
	Command("REPORT", "ROOM_VIEW");
	Command("REPORT", "GAME_EVENT");
	const auto id = std::string(descriptor.msdp_view_ids.current_id(viewer.get(), viewer->in_room, npc.get()));
	ASSERT_FALSE(id.empty());
	auto tell = [&]()
	{
		descriptor.pending_output.clear();
		msdp::SendGame(viewer.get(), msdp::Category::kTell, "Привет", npc.get());
		EXPECT_NE(descriptor.pending_output.find("TEXT\2Привет"), std::string::npos);
		return descriptor.pending_output;
	};

	auto* room = world[viewer->in_room];
	const auto number = room->vnum;
	room->vnum = kNowhere;
	// Персонаж по-прежнему виден, но у комнаты больше нет номера для карты.
	EXPECT_TRUE(msdp::MatchesViewTarget(viewer.get(), npc.get(), "@" + id));
	const auto hidden = tell();
	EXPECT_EQ(hidden.find("ROOM_ID"), std::string::npos);
	EXPECT_EQ(hidden.find("SOURCE_ID"), std::string::npos);
	room->vnum = number;
	EXPECT_NE(tell().find("ROOM_ID\2" + std::to_string(number) + "\1SOURCE_ID\2" + id + "\4"), std::string::npos);
}

TEST_F(MSDP_Events, HiddenAttackerDoesNotBorrowAnIdenticalMobsId)
{
	Command("REPORT", "ROOM_VIEW");
	Command("REPORT", "COMBAT_EVENT");
	const auto& ids = descriptor.msdp_view_ids;
	const auto room = viewer->in_room;
	const auto first = std::string(ids.current_id(viewer.get(), room, npc.get()));
	ASSERT_FALSE(first.empty());
	auto other = std::make_shared<CharData>();
	other->SetNpcAttribute(true);
	other->player_specials = player_special_data::s_for_mobiles;
	other->SetFlag(EMobFlag::kNpc);
	other->set_name("Wolf");
	other->SetPosition(EPosition::kFight);
	other->in_room = room;
	character_list.push_front(other);
	world[room]->people.push_front(other.get());

	auto hit = [&](CharData* attacker)
	{
		descriptor.pending_output.clear();
		msdp::SendGame(viewer.get(), msdp::Category::kCombat, "Удар", attacker);
		EXPECT_NE(descriptor.pending_output.find("TEXT\2Удар"), std::string::npos);
		return descriptor.pending_output;
	};

	// Второго волка игрок ещё не видел в списке комнаты.
	EXPECT_EQ(hit(other.get()).find("SOURCE_ID"), std::string::npos);
	descriptor.msdp_update_room_view();
	const auto second = std::string(ids.current_id(viewer.get(), room, other.get()));
	EXPECT_FALSE(second.empty());
	EXPECT_NE(first, second);
	EXPECT_NE(hit(npc.get()).find("SOURCE_ID\2" + first + "\4"), std::string::npos);
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	EXPECT_EQ(hit(npc.get()).find("SOURCE_ID"), std::string::npos);
	EXPECT_NE(hit(other.get()).find("SOURCE_ID\2" + second + "\4"), std::string::npos);
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	EXPECT_NE(hit(npc.get()).find("SOURCE_ID\2" + first + "\4"), std::string::npos);

	world[room]->people.remove(other.get());
	character_list.remove(other);
	other->in_room = kNowhere;
}

TEST_F(MSDP_Events, BothCombatReportsRequireTheSameVisibleSource)
{
	Command("REPORT", "GAME_EVENT");
	Command("REPORT", "COMBAT_EVENT");
	auto check = [&](CharData* source, const std::string& expected)
	{
		descriptor.pending_output.clear();
		msdp::SendGame(viewer.get(), msdp::Category::kCombat, "Удар", source);
		const auto& wire = descriptor.pending_output;
		const auto split = wire.find("COMBAT_EVENT");
		ASSERT_LT(wire.find("GAME_EVENT"), split);
		ASSERT_NE(split, std::string::npos);
		for (const auto& packet : {wire.substr(0, split), wire.substr(split)})
		{
			EXPECT_NE(packet.find("TEXT\2Удар"), std::string::npos);
			if (expected.empty())
			{
				EXPECT_EQ(packet.find("SOURCE_ID"), std::string::npos);
			}
			else
			{
				EXPECT_NE(packet.find("SOURCE_ID\2" + expected + "\4"), std::string::npos);
			}
		}
	};

	check(npc.get(), "");
	Command("REPORT", "ROOM_VIEW");
	const auto id = std::string(descriptor.msdp_view_ids.current_id(viewer.get(), viewer->in_room, npc.get()));
	ASSERT_FALSE(id.empty());
	check(npc.get(), id);
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	check(npc.get(), "");
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	descriptor.msdp_view_ids.forget(npc.get());
	check(npc.get(), "");
	check(viewer.get(), "0");
	check(nullptr, "");
}

TEST_F(MSDP_Events, SpeakerNeedsCurrentRoomAccessAfterChangingState)
{
	Command("REPORT", "GAME_EVENT");
	auto speak = [&]()
	{
		descriptor.pending_output.clear();
		msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "\033[36mГолос\033[0m", npc.get());
		EXPECT_NE(descriptor.pending_output.find("TEXT\2Голос"), std::string::npos);
		EXPECT_EQ(descriptor.pending_output.find('\033'), std::string::npos);
		return descriptor.pending_output.find("SOURCE_ID") != std::string::npos;
	};
	EXPECT_FALSE(speak());
	Command("REPORT", "ROOM_VIEW");
	EXPECT_TRUE(speak());
	descriptor.state = EConState::kMenu;
	descriptor.pending_output.clear();
	msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "В меню", npc.get());
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_STREQ(descriptor.output, "В меню");
	descriptor.state = EConState::kPlaying;
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	EXPECT_FALSE(speak());
	EXPECT_TRUE(descriptor.pending_output.starts_with("В меню"));
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	EXPECT_TRUE(speak());
}

#if defined(HAVE_ZLIB)
TEST_F(MSDP_Events, FinishedStreamRejectsFurtherDataWithoutSendingItInPlainText)
{
	descriptor.mccp_version = 2;
	ASSERT_EQ(iosystem::toggle_compression(&descriptor), 1);
	// Завершаем поток средствами zlib, пока движок ещё считает сжатие включённым.
	Bytef end[kSmallBufsize];
	descriptor.deflate->next_out = end;
	descriptor.deflate->avail_out = sizeof(end);
	ASSERT_EQ(deflate(descriptor.deflate, Z_FINISH), Z_STREAM_END);
	const auto marker = descriptor.pending_output;
	const std::string message = "Личное сообщение";
	iosystem::write_to_descriptor_with_options(&descriptor, message.data(), message.size());
	EXPECT_EQ(iosystem::FlushOutputTail(&descriptor), -1);
	EXPECT_EQ(descriptor.pending_output, marker);
	EXPECT_EQ(descriptor.mccp_output, message);
	EXPECT_EQ(iosystem::toggle_compression(&descriptor), 1);
	EXPECT_EQ(descriptor.pending_output, marker);
	EXPECT_EQ(descriptor.mccp_output, message);
	descriptor.mccp_output.clear();
	EXPECT_EQ(iosystem::toggle_compression(&descriptor), 0);
}

TEST_F(MSDP_Events, MultipleCompressionBuffersPreserveBinaryPackets)
{
	descriptor.mccp_version = 2;
	ASSERT_EQ(iosystem::toggle_compression(&descriptor), 1);
	const auto offset = descriptor.pending_output.size();
	std::string payload;
	// Неповторяющиеся сочетания байтов заполняют несколько выходных буферов zlib.
	for (int i = 0; i < 4096; ++i)
	{
		payload += static_cast<char>(i / 256);
		payload += static_cast<char>(i % 256);
	}
	iosystem::write_to_descriptor_with_options(&descriptor, payload.data(), payload.size());
	ASSERT_EQ(iosystem::toggle_compression(&descriptor), 0);
	const auto bytes = descriptor.pending_output.substr(offset);
	ASSERT_GT(bytes.size(), kSmallBufsize * 2u);
	std::string decoded(payload.size(), '\0');
	uLongf size = static_cast<uLongf>(decoded.size());
	ASSERT_EQ(uncompress(reinterpret_cast<Bytef*>(decoded.data()), &size,
		reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uLong>(bytes.size())), Z_OK);
	EXPECT_EQ(decoded, payload);
}

TEST_F(MSDP_Events, DisconnectDuringFlushKeepsOneCompressedCopy)
{
	Command("REPORT", "GAME_EVENT");
	descriptor.descriptor = static_cast<socket_t>(-1);
	descriptor.mccp_version = 1;
	ASSERT_EQ(iosystem::toggle_compression(&descriptor), 1);
	const auto marker = descriptor.pending_output;
	EXPECT_EQ(marker, "\xff\xfa\x55\xfb\xf0");
	viewer->SetFlag(EPrf::kCompact);
	viewer->SetFlag(EPrf::kGoAhead);
	SendMsgToChar("Начало\r\n", viewer.get());
	msdp::SendGame(viewer.get(), msdp::Category::kRoom, "Описание");
	SendMsgToChar("Конец", viewer.get());

	const auto previous = iosystem::PendingOutputTotal();
	descriptor.next = descriptor_list;
	descriptor_list = &descriptor;
	EXPECT_EQ(iosystem::PendingOutputTotal(), previous + marker.size() + descriptor.mccp_output.size());
	descriptor_list = descriptor.next;
	descriptor.next = nullptr;

	// Сокет уже закрыт. В очереди остаются байты сжатого потока, повторно сжимать их нельзя.
	EXPECT_EQ(iosystem::process_output(&descriptor), -1);
	EXPECT_TRUE(descriptor.mccp_output.empty());
	EXPECT_STREQ(descriptor.output, "");
	const auto& wire = descriptor.pending_output;
	EXPECT_TRUE(wire.ends_with(std::string("\0\0\xff\xff", 4)));
	ASSERT_EQ(iosystem::toggle_compression(&descriptor), 0);
	const auto bytes = wire.substr(marker.size());
	std::string unpacked(kMaxSockBuf, '\0');
	uLongf size = static_cast<uLongf>(unpacked.size());
	ASSERT_EQ(uncompress(reinterpret_cast<Bytef*>(unpacked.data()), &size,
		reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uLong>(bytes.size())), Z_OK);
	unpacked.resize(size);
	const auto event = unpacked.find("Описание");
	ASSERT_NE(event, std::string::npos);
	EXPECT_LT(unpacked.find("Начало"), event);
	const auto last = unpacked.find("Конец\r\n");
	ASSERT_NE(last, std::string::npos);
	EXPECT_LT(event, last);
	EXPECT_EQ(event, unpacked.rfind("Описание"));
	EXPECT_TRUE(unpacked.ends_with("\xff\xf9"));
	EXPECT_EQ(unpacked.find("\xff\xf9"), unpacked.size() - 2);
}

TEST_F(MSDP_Events, CompressionEndsAfterQueuedPackets)
{
	Command("REPORT", "GAME_EVENT");
	descriptor.mccp_version = 2;
	ASSERT_EQ(iosystem::toggle_compression(&descriptor), 1);
	const std::string marker = "\xff\xfa\x56\xff\xf0";
	EXPECT_EQ(descriptor.pending_output, marker);
	descriptor.pending_output.clear();
	const std::string line(kSmallBufsize + 1, 'a');
	SendMsgToChar(line, viewer.get());
	msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "Первая");
	msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "Вторая");
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_TRUE(descriptor.HasOutputTail());
	EXPECT_EQ(descriptor.output, descriptor.small_outbuf);
	const auto expected = descriptor.mccp_output;
	ASSERT_EQ(iosystem::toggle_compression(&descriptor), 0);
	ASSERT_TRUE(descriptor.mccp_output.empty());
	EXPECT_TRUE(expected.starts_with(line));
	ASSERT_NE(expected.find("Вторая"), std::string::npos);
	EXPECT_LT(expected.find("Первая"), expected.find("Вторая"));
	std::string unpacked(expected.size(), '\0');
	uLongf size = static_cast<uLongf>(unpacked.size());
	const auto& bytes = descriptor.pending_output;
	ASSERT_EQ(uncompress(reinterpret_cast<Bytef*>(unpacked.data()), &size,
		reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uLong>(bytes.size())), Z_OK);
	EXPECT_EQ(unpacked, expected);
}
#endif

TEST_F(MSDP_Events, RepeatedMessagesKeepOrderAndCannotBeReplayed) {
	const auto list = Command("LIST", "REPORTABLE_VARIABLES");
	for (const auto *name : {"GAME_EVENT", "COMBAT_EVENT", "PAYMENT_EVENT", "REWARD_EVENT"}) {
		EXPECT_NE(list.find(name), std::string::npos);
		EXPECT_TRUE(Command("REPORT", name).empty());
	}
	for (int i = 0; i < 2; ++i) {
		msdp::SendGame(viewer.get(), msdp::Category::kCombat, "Удар.");
	}
	msdp::SendGame(viewer.get(), msdp::Category::kPayment, "Оплата.");
	msdp::SendGame(viewer.get(), msdp::Category::kReward, "Награда.");
	const auto &wire = descriptor.pending_output;
	size_t pos = 0;
	int event = 0;
	int seq = 0;
	for (const auto *channel : {"COMBAT_EVENT", "COMBAT_EVENT", "PAYMENT_EVENT", "REWARD_EVENT"}) {
		++event;
		for (const auto *name : {"GAME_EVENT", channel}) {
			const auto fields = std::string("\1") + name + "\2\3\1EVENT_ID\2" + std::to_string(event)
				+ "\1SEQ\2" + std::to_string(++seq) + "\1";
			const auto found = wire.find(fields, pos);
			ASSERT_NE(found, std::string::npos);
			pos = found + fields.size();
		}
	}
	EXPECT_EQ(wire.find("\1EVENT_ID\2", pos), std::string::npos);
	EXPECT_EQ(descriptor.bufptr, 0);
	for (const auto *name : {"GAME_EVENT", "COMBAT_EVENT", "PAYMENT_EVENT", "REWARD_EVENT"}) {
		EXPECT_TRUE(Command("SEND", name).empty());
		EXPECT_TRUE(Command("UNREPORT", name).empty());
	}
	msdp::SendGame(viewer.get(), msdp::Category::kCombat, "Обычный удар.");
	EXPECT_TRUE(wire.empty());
	EXPECT_NE(std::string(descriptor.output).find("Обычный удар."), std::string::npos);
	EXPECT_TRUE(Command("REPORT", "COMBAT_EVENT").empty());
	msdp::SendGame(viewer.get(), msdp::Category::kCombat, "Удар.");
	EXPECT_NE(wire.find("COMBAT_EVENT\2\3\1EVENT_ID\2" "5\1SEQ\2" "9\1"), std::string::npos);
	EXPECT_EQ(wire.find("GAME_EVENT"), std::string::npos);
}

TEST_F(MSDP_Events, CategoryComesFromTheSenderAndPlainTextIsPreserved) {
	Command("REPORT", "GAME_EVENT");
	msdp::SendGame(viewer.get(), msdp::Category::kRoom, "&GВорожея шепчет.\1\2&n\r\n");
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2ROOM\1TEXT\2Ворожея шепчет.  \1"), std::string::npos);
	descriptor.pending_output.clear();
	msdp::SendGame(viewer.get(), msdp::Category::kPlain, "Обычная строка.\r\n");
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_EQ(std::string(descriptor.output), "Обычная строка.\r\n");
	viewer->player_specials->saved.stringLength = 16;
	SendWrappedToChar("Несколько длинных слов в сообщении.\r\n", viewer.get(), msdp::Category::kSpeech);
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2SPEECH\1"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("\r\n"), std::string::npos);
}

TEST_F(MSDP_Events, SourceMustAlreadyBeVisibleAndAddressable) {
	Command("REPORT", "GAME_EVENT");
	auto say = [&]() {
		descriptor.pending_output.clear();
		msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "Реплика.", npc.get());
		return descriptor.pending_output;
	};
	EXPECT_EQ(say().find("SOURCE_ID"), std::string::npos);
	Command("REPORT", "ROOM_VIEW");
	EXPECT_NE(say().find("SOURCE_ID\2" "1\4"), std::string::npos);
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	EXPECT_EQ(say().find("SOURCE_ID"), std::string::npos);
	AFF_FLAGS(viewer.get()).set(EAffect::kBlind);
	EXPECT_EQ(say().find("ROOM_ID"), std::string::npos);
}

TEST_F(MSDP_Events, ActualSpeechRespectsDeafnessAndDoesNotEchoText) {
	Command("REPORT", "GAME_EVENT");
	std::string phrase = "шепчет";
	do_say(npc.get(), phrase.data(), 0, 0);
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2SPEECH\1"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("шепчет"), std::string::npos);
	EXPECT_EQ(descriptor.bufptr, 0);
	descriptor.pending_output.clear();
	AFF_FLAGS(viewer.get()).set(EAffect::kDeafness);
	do_say(npc.get(), phrase.data(), 0, 0);
	EXPECT_TRUE(descriptor.pending_output.empty());
}

TEST_F(MSDP_Events, FirstSubscriptionAfterSendStillGetsCurrentState) {
	const auto before = Command("SEND", "ROOM_VIEW");
	ASSERT_FALSE(before.empty());
	EXPECT_EQ(Command("REPORT", "ROOM_VIEW"), before);
	EXPECT_TRUE(Command("REPORT", "ROOM_VIEW").empty());
	EXPECT_TRUE(Command("UNREPORT", "ROOM_VIEW").empty());
	EXPECT_FALSE(Command("REPORT", "ROOM_VIEW").empty());
}

TEST_F(MSDP_Events, TellIsPrivateAndColorsAreRemoved) {
	Command("REPORT", "GAME_EVENT");
	DescriptorData other;
	auto sender = std::make_shared<CharData>();
	sender->player_specials = std::make_shared<player_special_data>();
	sender->set_name("Посланец");
	sender->in_room = viewer->in_room;
	sender->desc = &other;
	other.character = sender;
	other.state = EConState::kPlaying;
	other.keytable = kCodePageUTF8;
	other.msdp_support(true);
	other.msdp_add_report_variable("GAME_EVENT");
	other.output = other.small_outbuf;
	other.bufspace = kSmallBufsize - 1;
	other.bufptr = 0;
	*other.output = '\0';
	std::string private_text = "Тихая весть";
	perform_tell(sender.get(), viewer.get(), private_text.data());
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2TELL\1"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("Тихая весть"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("[1;36m"), std::string::npos);
	EXPECT_EQ(descriptor.bufptr, 0);
	EXPECT_NE(other.pending_output.find("Тихая весть"), std::string::npos);
	EXPECT_EQ(other.bufptr, 0);
	descriptor.pending_output.clear();
	tell_to_char(npc.get(), sender.get(), "Цена покупки.", msdp::Category::kPayment);
	EXPECT_NE(other.pending_output.find("CATEGORY\2PAYMENT\1"), std::string::npos);
	EXPECT_TRUE(descriptor.pending_output.empty());
	sender->desc = nullptr;
	sender->in_room = kNowhere;
}

TEST_F(MSDP_Events, RidingAndTetheringFollowTheVisibleMount) {
	DescriptorData other;
	auto rider = std::make_shared<CharData>();
	rider->player_specials = std::make_shared<player_special_data>();
	rider->set_name("Всадник");
	rider->desc = &other;
	rider->in_room = viewer->in_room;
	rider->SetPosition(EPosition::kStand);
	auto &people = world[viewer->in_room]->people;
	people.push_front(rider.get());
	npc->SetPosition(EPosition::kStand);
	npc->set_master(rider.get());
	rider->followers.push_front(npc.get());
	AFF_FLAGS(npc.get()).set(EAffect::kHorse);
	AFF_FLAGS(npc.get()).set(EAffect::kTethered);
	EXPECT_NE(Snapshot().find("ACTIVITY\2TETHERED\1"), std::string::npos);
	AFF_FLAGS(npc.get()).unset(EAffect::kTethered);
	AFF_FLAGS(rider.get()).set(EAffect::kHorse);
	EXPECT_NE(Snapshot().find("ACTIVITY\2RIDING\1"), std::string::npos);
	AFF_FLAGS(npc.get()).set(EAffect::kFly);
	EXPECT_NE(Snapshot().find("ACTIVITY\2FLYING_MOUNT\1"), std::string::npos);
	EXPECT_EQ(Snapshot().find("NAME\2Wolf"), std::string::npos);
	const auto zone = world[viewer->in_room]->zone_rn;
	world[viewer->in_room]->zone_rn = static_cast<ZoneRnum>(zone_table.size());
	zone_table.emplace_back();
	Command("REPORT", "GAME_EVENT");
	sight::list_char_to_char(people, viewer.get());
	EXPECT_NE(descriptor.pending_output.find("летает здесь верхом"), std::string::npos);
	AFF_FLAGS(npc.get()).unset(EAffect::kFly);
	descriptor.pending_output.clear();
	sight::list_char_to_char(people, viewer.get());
	EXPECT_NE(descriptor.pending_output.find("сидит здесь верхом"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("летает"), std::string::npos);
	AFF_FLAGS(rider.get()).unset(EAffect::kHorse);
	descriptor.pending_output.clear();
	sight::list_char_to_char(people, viewer.get());
	EXPECT_EQ(descriptor.pending_output.find("верхом"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("привязан"), std::string::npos);
	EXPECT_EQ(Snapshot().find("ACTIVITY\2TETHERED"), std::string::npos);
	AFF_FLAGS(npc.get()).set(EAffect::kTethered);
	descriptor.pending_output.clear();
	sight::list_char_to_char(people, viewer.get());
	EXPECT_NE(descriptor.pending_output.find("привязан"), std::string::npos);
	world[viewer->in_room]->zone_rn = zone;
	zone_table.pop_back();
	people.remove(rider.get());
	rider->followers.clear();
	npc->set_master(nullptr);
	rider->desc = nullptr;
	rider->in_room = kNowhere;
}

TEST_F(MSDP_Events, ActualRoomLinesAndActivityAgree) {
	Command("REPORT", "GAME_EVENT");
	auto *room = world[viewer->in_room];
	const auto zone = room->zone_rn;
	room->zone_rn = static_cast<ZoneRnum>(zone_table.size());
	zone_table.emplace_back();
	zone_table.back().vnum = 40;
	npc->SetPosition(EPosition::kStand);
	auto describe = [&]() {
		descriptor.pending_output.clear();
		sight::list_char_to_char(room->people, viewer.get());
		return descriptor.pending_output;
	};
	EXPECT_NE(describe().find("стоит"), std::string::npos);
	room->sector_type = ESector::kUnderwater;
	EXPECT_NE(describe().find("плавает"), std::string::npos);
	EXPECT_NE(Snapshot().find("ACTIVITY\2SWIMMING"), std::string::npos);
	room->sector_type = ESector::kOnlyFlying;
	EXPECT_NE(describe().find("летает"), std::string::npos);
	EXPECT_NE(Snapshot().find("ACTIVITY\2FLYING"), std::string::npos);
	GET_DEFAULT_POS(npc.get()) = EPosition::kStand;
	npc->player_data.long_descr = "Ворожея шепчет над чашей.\r\n";
	const auto line = describe();
	EXPECT_NE(line.find("CATEGORY\2ROOM\1"), std::string::npos);
	EXPECT_NE(line.find("шепчет над чашей"), std::string::npos);
	EXPECT_EQ(line.find("летает"), std::string::npos);
	EXPECT_EQ(descriptor.bufptr, 0);
	room->zone_rn = zone;
	zone_table.pop_back();
}

TEST_F(MSDP_Events, CombatActUsesOnlyTheSubstitutedMessage) {
	Command("REPORT", "GAME_EVENT");
	act("$n ударил$g вас.", false, npc.get(), nullptr, viewer.get(), kToVict, "", msdp::Category::kCombat);
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2COMBAT\1"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("ударил"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("$n"), std::string::npos);
	EXPECT_EQ(descriptor.bufptr, 0);
	descriptor.pending_output.clear();
	act("$n промахнул$u.", false, npc.get(), nullptr, nullptr, kToRoom, "", msdp::Category::kCombat);
	EXPECT_NE(descriptor.pending_output.find("промахнул"), std::string::npos);
}

class MSDP_ZoneEvents : public MSDP_Events {
protected:
	void SetUp() override {
		viewer = std::make_shared<Player>();
		MSDP_Events::SetUp();
		auto *room = world[viewer->in_room];
		room->set_name("Площадь");
		room->zone_rn = static_cast<ZoneRnum>(zone_table.size());
		zone_table.emplace_back();
		zone_table.back().name = "Город";
		zone_table.back().vnum = 40;
		auto *next = new RoomData();
		next->vnum = 4008;
		next->zone_rn = room->zone_rn;
		next->light = 1;
		world.push_back(next);
		top_of_world = static_cast<RoomRnum>(world.size() - 1);
		viewer->set_from_room(top_of_world);
	}

	void TearDown() override {
		zone_table.pop_back();
		MSDP_Events::TearDown();
	}
};

class MSDP_Damage : public MSDP_ZoneEvents {
protected:
	CharData::shared_ptr attacker = std::make_shared<Player>();

	static void SetUpTestSuite() {
		affects::AffectsLoader().Load(parser_wrapper::DataNode("cfg/affects/affects.xml"));
		affects::AffectMessagesLoader().Reload(parser_wrapper::DataNode("cfg/messages/ru/affect_msg.xml"));
	}

	void SetUp() override {
		MSDP_ZoneEvents::SetUp();
		zone_table.back().under_construction = true;
		attacker->player_specials = std::make_shared<player_special_data>();
		attacker->in_room = viewer->in_room;
		attacker->set_name("Воин");
		attacker->set_pad(grammar::ECase::kGen, "воина");
		world[viewer->in_room]->people.push_back(attacker.get());
		viewer->set_class(ECharClass::kMagus);
		for (auto *ch : {viewer.get(), attacker.get()}) {
			ch->set_level(10);
			ch->set_max_hit(500);
			ch->set_hit(500);
			ch->SetPosition(EPosition::kFight);
		}
		viewer->SetEnemy(attacker.get());
		attacker->SetEnemy(viewer.get());
		Command("REPORT", "COMBAT_EVENT");
	}

	void TearDown() override {
		attacker->SetEnemy(nullptr);
		viewer->SetEnemy(nullptr);
		world[viewer->in_room]->people.remove(attacker.get());
		attacker->in_room = kNowhere;
		viewer->affected.clear();
		MSDP_ZoneEvents::TearDown();
	}

	void Protect(EAffect type) {
		auto effect = std::make_shared<Affect<EApply>>();
		effect->affect_type = type;
		effect->duration = 10;
		viewer->affected.push_back(effect);
		AFF_FLAGS(viewer.get()).set(type);
	}

	int Hit(CharData *source, int amount, fight::DmgType type) {
		Damage hit(SimpleDmg(fight::EDamageSource::kSuffering), amount, type);
		hit.SilenceGenericMsg();
		descriptor.pending_output.clear();
		return hit.Process(source, viewer.get());
	}
};

TEST_F(MSDP_Damage, AirShieldReportsOnlyTheVictimsLine) {
	Protect(EAffect::kAirShield);
	const int damage = Hit(attacker.get(), 100, fight::kPhysDmg);
	EXPECT_GE(damage, 50);
	EXPECT_LE(damage, 70);
	EXPECT_EQ(viewer->get_hit(), 500 - damage);
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2COMBAT\1TEXT\2Воздушный щит смягчил удар"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 2u);
}

TEST_F(MSDP_Damage, VeilPaysForIncomingDamageAndStopsWhenManaRunsOut) {
	Protect(EAffect::kNavVeil);
	viewer->mem_queue.stored = 40;
	EXPECT_EQ(Hit(attacker.get(), 10, fight::kPhysDmg), 2);
	EXPECT_EQ(viewer->mem_queue.stored, 0);
	EXPECT_NE(descriptor.pending_output.find("Вуаль Нави поглотила часть удара"), std::string::npos);
	EXPECT_EQ(Hit(attacker.get(), 10, fight::kPhysDmg), 10);
	EXPECT_NE(descriptor.pending_output.find("KIND\2HIT\1AMOUNT\2" "10"), std::string::npos);
	EXPECT_EQ(viewer->get_hit(), 488);
}

TEST_F(MSDP_Damage, SelfDamageSpendsRemainingManaAndOnlyNotifiesTheBearer) {
	Protect(EAffect::kNavVeil);
	viewer->mem_queue.stored = 15;
	EXPECT_EQ(Hit(viewer.get(), 10, fight::kPhysDmg), 7);
	EXPECT_EQ(viewer->mem_queue.stored, 0);
	EXPECT_NE(descriptor.pending_output.find("Вуаль Нави поглотила часть удара"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 2u);
}

TEST_F(MSDP_Damage, MagicMirrorDoesNotReflectSelfDamage)
{
	Protect(EAffect::kMagicGlass);
	EXPECT_EQ(Hit(viewer.get(), 100, fight::kMagicDmg), 100);
	EXPECT_EQ(viewer->get_hit(), 400);
	EXPECT_EQ(attacker->get_hit(), 500);
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
	EXPECT_NE(descriptor.pending_output.find("KIND\2HIT\1AMOUNT\2" "10"), std::string::npos);
}

TEST_F(MSDP_Damage, MagicMirrorNarratesOneReflectedHit) {
	Protect(EAffect::kMagicGlass);
	EXPECT_EQ(Hit(attacker.get(), 100, fight::kMagicDmg), 100);
	EXPECT_EQ(attacker->get_hit(), 494);
	EXPECT_EQ(viewer->get_hit(), 400);
	EXPECT_NE(descriptor.pending_output.find("Ваше магическое зеркало отразило"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 3u);
}

TEST_F(MSDP_Damage, AffectDamageUsesVictimLineOnceAndActorLineForSelfDamage) {
	Damage tick(SimpleDmg(fight::EDamageSource::kSuffering), 5, fight::kUndefDmg);
	tick.aff_msg_char_ = "Сила уходит.";
	tick.aff_msg_vict_ = "Мороз обжигает вас.";
	tick.aff_msg_room_ = "В воздухе кружится иней.";
	auto self = tick;
	EXPECT_EQ(tick.Process(attacker.get(), viewer.get()), 5);
	EXPECT_NE(descriptor.pending_output.find("Мороз обжигает вас."), std::string::npos);
	descriptor.pending_output.clear();
	EXPECT_EQ(self.Process(viewer.get(), viewer.get()), 5);
	EXPECT_NE(descriptor.pending_output.find("Сила уходит."), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("Мороз"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 4u);
}

TEST_F(MSDP_Damage, SkipsOverhealAndNeverRecountsGroupReports)
{
	viewer->set_name("Лекарь");
	character_list.push_front(viewer);
	AFF_FLAGS(viewer.get()).set(EAffect::kGroup);
	viewer->set_hit(viewer->get_real_max_hit() - 7);
	Command("REPORT", "GROUP");
	descriptor.pending_output.clear();
	ApplySpellHeal(viewer.get(), viewer.get(), 30, 0);
	const auto& wire = descriptor.pending_output;
	EXPECT_NE(wire.find("KIND\2HEAL\1AMOUNT\2" "7\1ABSORBED\2" "0\1CRIT\2" "0"), std::string::npos);
	EXPECT_NE(wire.find("SOURCE_ID\2" "0\1TARGET_ID\2" "0"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
	descriptor.msdp_update_combat();
	const std::string healed = "FIGHT_ID\2" "1\1DAMAGE_DONE\2" "0\1HEAL_DONE\2" "7";
	EXPECT_NE(wire.find(healed), std::string::npos);
	descriptor.pending_output.clear();
	descriptor.msdp_update_combat();
	EXPECT_TRUE(wire.empty());
	EXPECT_NE(Command("SEND", "GROUP").find(healed), std::string::npos);
	EXPECT_NE(Command("SEND", "GROUP").find(healed), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
	descriptor.pending_output.clear();
	ApplySpellHeal(viewer.get(), viewer.get(), 30, 0);
	EXPECT_NE(wire.find("KIND\2HEAL\1AMOUNT\2" "0"), std::string::npos);
	viewer->SetEnemy(npc.get());
	EXPECT_NE(Command("SEND", "GROUP").find(healed), std::string::npos);
	viewer->SetEnemy(nullptr);
	viewer->SetEnemy(attacker.get());
	EXPECT_NE(Command("SEND", "GROUP").find("FIGHT_ID\2" "2\1DAMAGE_DONE\2" "0\1HEAL_DONE\2" "0"), std::string::npos);
	AFF_FLAGS(viewer.get()).unset(EAffect::kGroup);
	descriptor.msdp_update_combat();
	EXPECT_NE(wire.find("GROUP\2\5\6"), std::string::npos);
	character_list.remove(viewer);
}

TEST_F(MSDP_Damage, DistinguishesMissFullAndPartialAbsorption)
{
	const auto& wire = descriptor.pending_output;
	EXPECT_EQ(Hit(attacker.get(), 0, fight::kPhysDmg), 0);
	EXPECT_NE(wire.find("KIND\2MISS\1AMOUNT\2" "0\1ABSORBED\2" "0"), std::string::npos);
	GET_PR(viewer.get()) = 20;
	EXPECT_EQ(Hit(attacker.get(), 50, fight::kPhysDmg), 40);
	EXPECT_NE(wire.find("KIND\2HIT\1AMOUNT\2" "40\1ABSORBED\2" "10"), std::string::npos);
	Protect(EAffect::kGodsShield);
	EXPECT_EQ(Hit(attacker.get(), 50, fight::kPhysDmg), 0);
	EXPECT_NE(wire.find("KIND\2ABSORB\1AMOUNT\2" "0\1ABSORBED\2" "50"), std::string::npos);
	EXPECT_EQ(viewer->get_hit(), 460);
}

TEST_F(MSDP_Damage, OneActionPerCommandAndOneEventPerHit)
{
	Snapshot();
	const combat_log::Action series(viewer.get());
	combat_log::DamageDone(viewer.get(), npc.get(), 12, 5, true);
	{
		const combat_log::Action nested(viewer.get());
		combat_log::DamageDone(viewer.get(), npc.get(), 3, 0, false);
	}
	combat_log::DamageDone(viewer.get(), npc.get(), 8, 0, false);
	const auto& wire = descriptor.pending_output;
	EXPECT_NE(wire.find("CRIT\2" "1\1SOURCE_ID\2" "0\1TARGET_ID\2" "1"), std::string::npos);
	EXPECT_NE(wire.find("EVENT_ID\2" "1\1SEQ\2" "1\1CATEGORY\2COMBAT\1FIGHT_ID\2" "1\1ACTION_ID\2S1"), std::string::npos);
	EXPECT_NE(wire.find("EVENT_ID\2" "2\1SEQ\2" "2\1CATEGORY\2COMBAT\1FIGHT_ID\2" "1\1ACTION_ID\2S2"), std::string::npos);
	EXPECT_NE(wire.find("EVENT_ID\2" "3\1SEQ\2" "3\1CATEGORY\2COMBAT\1FIGHT_ID\2" "1\1ACTION_ID\2S1"), std::string::npos);
}

TEST_F(MSDP_Damage, HiddenActorsAndVictimsLoseTheirPreviouslyVisibleNumbers)
{
	Snapshot();
	const auto& wire = descriptor.pending_output;
	const combat_log::Action other(npc.get());
	combat_log::DamageDone(npc.get(), viewer.get(), 10, 0, false);
	EXPECT_NE(wire.find("SOURCE_ID\2" "1\1TARGET_ID\2" "0"), std::string::npos);
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	descriptor.pending_output.clear();
	combat_log::DamageDone(npc.get(), viewer.get(), 11, 0, false);
	EXPECT_EQ(wire.find("SOURCE_ID"), std::string::npos);
	EXPECT_NE(wire.find("TARGET_ID\2" "0"), std::string::npos);
	descriptor.pending_output.clear();
	viewer->SetEnemy(nullptr);
	combat_log::DamageDone(viewer.get(), npc.get(), 1, 0, false);
	EXPECT_EQ(wire.find("TARGET_ID"), std::string::npos);
	EXPECT_NE(wire.find("FIGHT_ID\2\1ACTION_ID\2\1KIND\2HIT"), std::string::npos);
}

TEST_F(MSDP_Damage, GroupCountsOnlyVisibleContributionsDuringViewersFight)
{
	DescriptorData ally;
	ally.state = EConState::kPlaying;
	ally.character = attacker;
	attacker->desc = &ally;
	viewer->set_name("Лидер");
	viewer->followers.push_back(attacker.get());
	attacker->set_master(viewer.get());
	AFF_FLAGS(viewer.get()).set(EAffect::kGroup);
	AFF_FLAGS(attacker.get()).set(EAffect::kGroup);
	character_list.push_front(attacker);
	attacker->SetEnemy(nullptr);
	combat_log::DamageDone(attacker.get(), npc.get(), 20, 0, false);
	viewer->set_hit(viewer->get_real_max_hit() - 7);
	ApplySpellHeal(attacker.get(), viewer.get(), 30, 0);
	// Лекарь участвует в чужом бою, но собственного боя у него ещё нет.
	EXPECT_TRUE(ally.combat_journal.members.empty());
	attacker->SetEnemy(npc.get());
	combat_log::DamageDone(attacker.get(), npc.get(), 4, 0, false);
	EXPECT_EQ(combat_log::MemberTotals(attacker.get(), attacker.get()).damage, 4u);
	attacker->SetEnemy(nullptr);
	combat_log::DamageDone(attacker.get(), npc.get(), 6, 0, false);
	EXPECT_EQ(combat_log::MemberTotals(attacker.get(), attacker.get()).damage, 4u);
	AFF_FLAGS(attacker.get()).set(EAffect::kInvisible);
	combat_log::DamageDone(attacker.get(), npc.get(), 50, 0, false);
	combat_log::PrintFight(viewer.get());
	AFF_FLAGS(attacker.get()).unset(EAffect::kInvisible);
	const auto packet = Command("SEND", "GROUP");
	EXPECT_NE(packet.find("DAMAGE_DONE\2" "30\1HEAL_DONE\2" "7"), std::string::npos);
	combat_log::PrintFight(viewer.get());
	EXPECT_NE(std::string(descriptor.output).find("Воин — урон 30, лечение 7"), std::string::npos);
	character_list.remove(attacker);
	attacker->desc = nullptr;
	attacker->set_master(nullptr);
	viewer->followers.clear();
}

TEST_F(MSDP_Damage, FirstAidReportsActualHealingOutsideCombat)
{
	viewer->SetEnemy(nullptr);
	viewer->SetPosition(EPosition::kStand);
	viewer->set_hit(10);
	MUD::Skills().Reload(parser_wrapper::DataNode("cfg/skills.xml").Children("skill"));
	SetSkill(viewer.get(), ESkill::kFirstAid, 100);
	SET_BIT(viewer->player_specials->saved.GodsLike, EGf::kGodsLike);
	char argument[] = "";
	DoFirstaid(viewer.get(), argument, 0, 0);
	const int gained = viewer->get_hit() - 10;
	EXPECT_GT(gained, 0);
	EXPECT_NE(descriptor.pending_output.find("KIND\2HEAL\1AMOUNT\2" + std::to_string(gained)), std::string::npos);
}

TEST_F(MSDP_Damage, SpellStageReportsOnlyRestoredHealth)
{
	MUD::Spells().Reload(parser_wrapper::DataNode("cfg/spells.xml").Children("spell"));
	RollResult roll;
	roll.skill_coeff = 1.0;
	ActionContext context(viewer.get(), ESpell::kHeal, 30, roll);
	context.cvict = viewer.get();
	viewer->set_hit(viewer->get_real_max_hit() - 7);
	EXPECT_EQ(CastToPoints(context), EStageResult::kSuccess);
	EXPECT_EQ(viewer->get_hit(), viewer->get_real_max_hit());
	EXPECT_NE(descriptor.pending_output.find("KIND\2HEAL\1AMOUNT\2" "7"), std::string::npos);
}

TEST_F(MSDP_Damage, RemovedHealerCannotContributeOrAppearInTotals)
{
	AFF_FLAGS(viewer.get()).set(EAffect::kGroup);
	AFF_FLAGS(attacker.get()).set(EAffect::kGroup);
	combat_log::HealDone(attacker.get(), viewer.get(), 7);
	EXPECT_TRUE(descriptor.combat_journal.members.empty());
	{
		auto departed = std::make_shared<Player>();
		descriptor.combat_journal.members[departed].healing = 77;
	}
	combat_log::PrintFight(viewer.get());
	EXPECT_EQ(std::string(descriptor.output).find("77"), std::string::npos);
}

TEST_F(MSDP_Damage, ReplayingPacketKeepsItsNumberAndDoesNotApplyDamage)
{
	const combat_log::Result result{viewer.get(), npc.get(), "HIT", 10, 2, false};
	const auto packet = msdp::CombatPacket(viewer.get(), result);
	msdp::ReportSender sender(&descriptor);
	sender.send(packet);
	const auto first = descriptor.pending_output;
	descriptor.pending_output.clear();
	sender.send(packet);
	EXPECT_EQ(descriptor.pending_output, first);
	EXPECT_NE(first.find("EVENT_ID\2" "1\1"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
	EXPECT_TRUE(descriptor.combat_journal.members.empty());
}

TEST_F(MSDP_Damage, ArmorAbsorbsPhysicalHitWithLegacyNoSpellMarker)
{
	// В старой ветке расчёта брони отсутствие заклинания обозначено отрицательным номером.
	GET_ABSORBE(viewer.get()) = 100;
	viewer->set_remort(kMaxRemort);
	SetRandomSeed(4427);
	for (int i = 0; i < 40; ++i)
	{
		Damage hit(SimpleDmg(fight::EDamageSource::kSuffering), 5, fight::kPhysDmg);
		hit.spell_id = static_cast<ESpell>(-1);
		hit.SilenceGenericMsg();
		descriptor.pending_output.clear();
		if (hit.Process(attacker.get(), viewer.get()) == 0)
		{
			EXPECT_NE(descriptor.pending_output.find("KIND\2ABSORB\1AMOUNT\2" "0\1ABSORBED\2" "5"), std::string::npos);
			return;
		}
	}
	FAIL() << "Доспехи не поглотили ни одного удара";
}

TEST_F(MSDP_Damage, UnavailableConnectionAndUnplacedSourceStaySilent)
{
	descriptor.state = EConState::kClose;
	combat_log::HealDone(viewer.get(), viewer.get(), 7);
	descriptor.state = EConState::kPlaying;
	descriptor.character = attacker;
	combat_log::DamageDone(viewer.get(), npc.get(), 5, 0, false);
	descriptor.character = viewer;
	EXPECT_TRUE(descriptor.pending_output.empty());
	AFF_FLAGS(attacker.get()).set(EAffect::kGroup);
	combat_log::DamageDone(attacker.get(), npc.get(), 0, 0, false);
	attacker->in_room = kNowhere;
	combat_log::HealDone(attacker.get(), attacker.get(), 1);
	EXPECT_TRUE(descriptor.combat_journal.members.empty());
}

TEST_F(MSDP_ZoneEvents, GroupBeforeFirstFightAndAfterLeavingTheRoom)
{
	AFF_FLAGS(viewer.get()).set(EAffect::kGroup);
	combat_log::PrintFight(viewer.get());
	EXPECT_NE(std::string(descriptor.output).find("ещё не вступали"), std::string::npos);
	viewer->SetEnemy(npc.get());
	descriptor.combat_journal.members[npc].damage = 42;
	combat_log::PrintFight(viewer.get());
	EXPECT_EQ(std::string(descriptor.output).find("урон 42"), std::string::npos);
	npc->set_master(viewer.get());
	viewer->followers.push_back(npc.get());
	AFF_FLAGS(npc.get()).set(EAffect::kGroup);
	const auto room = npc->in_room;
	npc->in_room = top_of_world;
	combat_log::PrintFight(viewer.get());
	EXPECT_EQ(std::string(descriptor.output).find("урон 42"), std::string::npos);
	EXPECT_EQ(Command("SEND", "GROUP").find("DAMAGE_DONE\2" "42"), std::string::npos);
	npc->in_room = room;
	npc->set_master(nullptr);
	viewer->followers.clear();
}

TEST_F(MSDP_Damage, MeterIgnoresMobAndDisconnectedPlayer)
{
	const int index = find_command("дметр");
	ASSERT_GE(index, 0);
	char details[] = "события";
	const auto meter = cmd_info[index].command_pointer;
	meter(npc.get(), details, index, 0);
	meter(attacker.get(), details, index, 0);
	EXPECT_FALSE(descriptor.combat_journal.show_events);
	EXPECT_TRUE(descriptor.pending_output.empty());
}

TEST_F(MSDP_Damage, UnknownMeterOptionListsCommandsWithoutEnablingDetails)
{
	char help[] = "дметр помощь";
	command_interpreter(viewer.get(), help);
	const std::string text(descriptor.output);
	EXPECT_NE(text.find("дметр бой"), std::string::npos);
	EXPECT_NE(text.find("дметр события"), std::string::npos);
	EXPECT_NE(text.find("дметр очистить"), std::string::npos);
	EXPECT_FALSE(descriptor.combat_journal.show_events);
	EXPECT_TRUE(descriptor.pending_output.empty());
}

TEST_F(MSDP_Damage, TextDetailsAlsoWorkWithoutMsdp)
{
	descriptor.msdp_support(false);
	char details[] = "дметр события";
	char fight[] = "дметр бой";
	command_interpreter(viewer.get(), details);
	EXPECT_TRUE(descriptor.combat_journal.show_events);
	combat_log::DamageDone(viewer.get(), npc.get(), 11, 3, true);
	combat_log::DamageDone(npc.get(), viewer.get(), 4, 0, false);
	command_interpreter(viewer.get(), fight);
	const std::string output(descriptor.output);
	EXPECT_NE(output.find("критический удар"), std::string::npos);
	EXPECT_NE(output.find("По вам"), std::string::npos);
	EXPECT_NE(output.find("не состоите в группе"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 0u);
	command_interpreter(viewer.get(), details);
	EXPECT_FALSE(descriptor.combat_journal.show_events);
}

TEST_F(MSDP_ZoneEvents, TinTinListsDistinguishAvailableActiveAndSendable)
{
	const auto lists = Command("LIST", "LISTS\2COMMANDS\2CONFIGURABLE_VARIABLES");
	EXPECT_NE(lists.find("\1LISTS\2\5\2COMMANDS\2LISTS\2CONFIGURABLE_VARIABLES"
		"\2REPORTABLE_VARIABLES\2REPORTED_VARIABLES\2SENDABLE_VARIABLES\6"), std::string::npos);
	EXPECT_NE(lists.find("\2RESET\6"), std::string::npos);
	EXPECT_NE(lists.find("\1CONFIGURABLE_VARIABLES\2\5\6"), std::string::npos);
	const auto available = Command("LIST", "REPORTABLE_VARIABLES");
	const auto sendable = Command("LIST", "SENDABLE_VARIABLES");
	EXPECT_NE(sendable.find("\1SENDABLE_VARIABLES\2\5\2ROOM\2"), std::string::npos);
	EXPECT_NE(sendable.find("\2GROUP\2"), std::string::npos);
	EXPECT_NE(sendable.find("\2ROOM_VIEW\2"), std::string::npos);
	EXPECT_EQ(sendable.find("ROOM_EVENT"), std::string::npos);
	EXPECT_EQ(sendable.find("TRADE_VIEW"), std::string::npos);
	const auto empty = Command("LIST", "REPORTED_VARIABLES");
	EXPECT_NE(empty.find("\1REPORTED_VARIABLES\2\5\6"), std::string::npos);
	const auto first = Command("REPORT", "GROUP\2ROOM");
	EXPECT_NE(first.find("\1ROOM\2\3"), std::string::npos);
	EXPECT_NE(first.find("\1GROUP\2\5"), std::string::npos);
	EXPECT_EQ(first.find("ROOM_VIEW"), std::string::npos);
	EXPECT_TRUE(Command("REPORT", "ROOM\2UNKNOWN\2CHARACTER_VIEW").empty());
	EXPECT_FALSE(descriptor.msdp_need_report("UNKNOWN"));
	EXPECT_FALSE(descriptor.msdp_need_report("CHARACTER_VIEW"));
	EXPECT_EQ(available, Command("LIST", "REPORTABLE_VARIABLES"));
	const auto active = Command("LIST", "REPORTED_VARIABLES");
	EXPECT_NE(active.find("\1REPORTED_VARIABLES\2\5\2ROOM\2GROUP\6"), std::string::npos);
	EXPECT_TRUE(Command("UNREPORT", "GROUP\2ROOM").empty());
	EXPECT_EQ(empty, Command("LIST", "REPORTED_VARIABLES"));
	EXPECT_EQ(first, Command("SEND", "GROUP\2ROOM"));
	EXPECT_EQ(empty, Command("LIST", "REPORTED_VARIABLES"));
}

TEST_F(MSDP_ZoneEvents, TinTinCommandsRunInOrderAndResetOnlySubscriptions)
{
	for (const auto* list : {"REPORTABLE_VARIABLES", "REPORTED_VARIABLES"})
	{
		const auto output = Command("REPORT", "ROOM_EVENT\1REPORT\2GROUP\1LIST\2REPORTED_VARIABLES");
		EXPECT_NE(output.find("\1REPORTED_VARIABLES\2\5\2GROUP\2ROOM_EVENT\6"), std::string::npos);
		EXPECT_FALSE(descriptor.msdp_last_group.empty());
		EXPECT_TRUE(Command("RESET", "CONFIGURABLE_VARIABLES").empty());
		EXPECT_TRUE(descriptor.msdp_subscribed("ROOM_EVENT"));
		EXPECT_TRUE(Command("RESET", list).empty());
		EXPECT_FALSE(descriptor.msdp_subscribed("ROOM_EVENT"));
		EXPECT_FALSE(descriptor.msdp_subscribed("GROUP"));
		EXPECT_TRUE(descriptor.msdp_last_group.empty());
	}
	EXPECT_TRUE(Command("LIST", "UNKNOWN").empty());
	EXPECT_TRUE(Command("REPORT", "\3\1REPORT\2ROOM\4").empty());
	EXPECT_FALSE(descriptor.msdp_subscribed("ROOM"));
}

TEST_F(MSDP_ZoneEvents, TinTinOneShotViewDoesNotChangeRoomAndGroupSubscriptions)
{
	Command("REPORT", "ROOM\2GROUP");
	const auto view = Command("SEND", "ROOM_VIEW");
	EXPECT_NE(view.find("\1ROOM_VIEW\2\3"), std::string::npos);
	EXPECT_FALSE(descriptor.msdp_need_report("ROOM_VIEW"));
	const auto active = Command("LIST", "REPORTED_VARIABLES");
	EXPECT_NE(active.find("\1REPORTED_VARIABLES\2\5\2ROOM\2GROUP\6"), std::string::npos);
	descriptor.pending_output.clear();
	descriptor.msdp_update_room_view();
	descriptor.msdp_report("ROOM");
	EXPECT_NE(descriptor.pending_output.find("\1ROOM\2\3"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("ROOM_VIEW"), std::string::npos);
}

TEST_F(MSDP_ZoneEvents, TinTinOnlyRegistersValidSubscriptionsBeforePlay)
{
	descriptor.state = EConState::kGetName;
	EXPECT_TRUE(Command("REPORT", "ROOM").empty());
	EXPECT_TRUE(descriptor.msdp_need_report("ROOM"));
	EXPECT_FALSE(descriptor.msdp_subscribed("ROOM"));
	EXPECT_TRUE(Command("UNKNOWN", "GROUP").empty());
	EXPECT_FALSE(descriptor.msdp_need_report("GROUP"));
	EXPECT_TRUE(Command("SEND", "CHARACTER_VIEW").empty());
	descriptor.state = EConState::kPlaying;
	descriptor.msdp_report("ROOM");
	EXPECT_NE(descriptor.pending_output.find("\1ROOM\2\3"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("ROOM_VIEW"), std::string::npos);
	const auto lists = Command("LIST", "LISTS\2COMMANDS");
	EXPECT_NE(lists.find("\1LISTS\2\5"), std::string::npos);
	EXPECT_NE(lists.find("\1COMMANDS\2\5"), std::string::npos);
}

TEST_F(MSDP_ZoneEvents, TinTinIncompleteFrameDoesNotApplyPartialSubscriptions)
{
	std::string wire{char(IAC), char(SB), msdp::constants::TELOPT_MSDP};
	wire += "\1REPORT\2ROOM\2GROUP";
	for (const auto* tail : {"", "\xff", "\xff\xff", "\xff\xfd", "\1BAD\xff\xf0", "\2\5\2ID",
							 "\1CHARACTER_VIEW\2x\2y\xff\xf0", "\4\xff\xf0"})
	{
		const auto broken = wire + tail;
		EXPECT_EQ(msdp::handle_conversation(&descriptor, broken.data(), broken.size()), 0u);
		EXPECT_FALSE(descriptor.msdp_subscribed("ROOM"));
		EXPECT_FALSE(descriptor.msdp_subscribed("GROUP"));
		EXPECT_TRUE(descriptor.pending_output.empty());
	}
	wire += "\xff\xf0";
	const auto both = wire + wire;
	EXPECT_EQ(msdp::handle_conversation(&descriptor, both.data(), both.size()), wire.size());
	EXPECT_TRUE(descriptor.msdp_subscribed("ROOM"));
	EXPECT_TRUE(descriptor.msdp_subscribed("GROUP"));
}

TEST_F(MSDP_ZoneEvents, LegacyVariablePositionsSurviveNewReports)
{
	const auto list = Command("LIST", "REPORTABLE_VARIABLES");
	const std::string legacy = "\1REPORTABLE_VARIABLES\2\5"
		"\2ROOM\2EXPERIENCE\2GOLD\2LEVEL\2MAX_HIT\2MAX_MOVE\2STATE\2GROUP"
		"\2HEALTH\2HEALTH_MAX\2MOVEMENT\2MOVEMENT_MAX\2MANA\2MANA_MAX"
		"\2CHARACTER_NAME\2SERVER_ID\2SERVER_TIME\2WORLD_TIME\2ALIGNMENT\2EXPERIENCE_TNL"
		"\2OPPONENT_NAME\2OPPONENT_LEVEL\2OPPONENT_HEALTH\2OPPONENT_HEALTH_MAX\2";
	EXPECT_NE(list.find(legacy), std::string::npos);
	EXPECT_NE(list.find("\2ROOM_VIEW\2"), std::string::npos);
	EXPECT_EQ(list.find("\2ROOM_VIEW\2"), list.rfind("\2ROOM_VIEW\2"));
	EXPECT_FALSE(descriptor.msdp_subscribed("ROOM_VIEW"));
}

TEST_F(MSDP_ZoneEvents, LegacyRoomAndGroupDoNotSubscribeToRoomView)
{
	Command("REPORT", "ROOM");
	const auto group = Command("REPORT", "GROUP");
	EXPECT_NE(group.find("\1GROUP\2\5"), std::string::npos);
	EXPECT_EQ(group.find("ROOM_VIEW"), std::string::npos);
	EXPECT_EQ(Command("SEND", "GROUP"), group);
	const auto room = Command("SEND", "ROOM");
	EXPECT_NE(room.find("\1ROOM\2\3\1VNUM\2" "4007"), std::string::npos);
	EXPECT_EQ(room.find("ROOM_VIEW"), std::string::npos);
	descriptor.pending_output.clear();
	descriptor.msdp_report("ROOM");
	descriptor.msdp_update_combat();
	descriptor.msdp_update_room_view();
	EXPECT_EQ(descriptor.pending_output, room);
	EXPECT_FALSE(descriptor.msdp_subscribed("ROOM_VIEW"));
	EXPECT_NE(Command("REPORT", "ROOM_VIEW").find("\1ROOM_VIEW\2\3"), std::string::npos);
	EXPECT_TRUE(Command("UNREPORT", "ROOM_VIEW").empty());
	EXPECT_TRUE(descriptor.msdp_subscribed("ROOM"));
	EXPECT_TRUE(descriptor.msdp_subscribed("GROUP"));
}

TEST_F(MSDP_ZoneEvents, MapOmitsRemovedEntranceAndExitTogether) {
	viewer->set_from_room(viewer->in_room);
	EXPECT_TRUE(Command("SEND", "ROOM").empty());
	zone_table.back().name.clear();
	auto exit = std::make_shared<ExitData>();
	world[viewer->in_room]->dir_option[EDirection::kEast] = exit;
	world.push_back(nullptr);
	++top_of_world;
	for (auto missing : {top_of_world, top_of_world + 1, RoomRnum{kNowhere}}) {
		exit->to_room(missing);
		viewer->set_from_room(missing);
		const auto map = Command("SEND", "ROOM");
		EXPECT_NE(map.find("VNUM\2" "4007\1"), std::string::npos);
		EXPECT_EQ(map.find("FROM_ROOM"), std::string::npos);
		EXPECT_EQ(map.find("FROM_DIRECTION"), std::string::npos);
		EXPECT_NE(map.find("AREA\2\1"), std::string::npos);
		EXPECT_NE(map.find("EXITS\2\3\4"), std::string::npos);
	}
}

TEST_F(MSDP_ZoneEvents, RoomWithNoZoneOrNumberDoesNotSendBrokenMap) {
	auto *room = world[viewer->in_room];
	const auto zone = room->zone_rn;
	room->zone_rn = -1;
	EXPECT_TRUE(Command("SEND", "ROOM").empty());
	Command("REPORT", "GAME_EVENT");
	msdp::SendGame(viewer.get(), msdp::Category::kRoom, "Площадь");
	EXPECT_NE(descriptor.pending_output.find("ROOM_ID\2" "4007"), std::string::npos);
	room->zone_rn = zone;
	room->vnum = kNowhere;
	EXPECT_TRUE(Command("SEND", "ROOM").empty());
	EXPECT_NE(Snapshot().find("ROOM_ID\2\1"), std::string::npos);
}

TEST_F(MSDP_Events, SleepingViewerCannotLocateSpeakerFromEventsOrSnapshot) {
	Command("REPORT", "ROOM_VIEW");
	Command("REPORT", "GAME_EVENT");
	viewer->SetPosition(EPosition::kSleep);
	msdp::SendGame(viewer.get(), msdp::Category::kTell, "Привет", npc.get());
	EXPECT_NE(descriptor.pending_output.find("TEXT\2Привет"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("ROOM_ID"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("SOURCE_ID"), std::string::npos);
	EXPECT_NE(Snapshot().find("VISIBLE\2" "0\1ROOM_ID\2\1"), std::string::npos);
}

TEST_F(MSDP_Events, DisabledOrSwitchedDescriptorKeepsTextWithoutConsumingEvents) {
	Command("REPORT", "GAME_EVENT");
	descriptor.character = npc;
	msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "Первое.");
	descriptor.character = viewer;
	descriptor.msdp_support(false);
	msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "Второе.");
	EXPECT_EQ(std::string(descriptor.output), "Первое.Второе.");
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_EQ(descriptor.msdp_event_id, 0u);
	EXPECT_EQ(descriptor.msdp_event_seq, 0u);
}

TEST_F(MSDP_Events, InvisibleTellHasNeitherNameNorLocation) {
	Command("REPORT", "ROOM_VIEW");
	Command("REPORT", "GAME_EVENT");
	CharData sender;
	sender.player_specials = std::make_shared<player_special_data>();
	sender.set_name("Посланец");
	sender.in_room = viewer->in_room;
	AFF_FLAGS(&sender).set(EAffect::kInvisible);
	std::string words = "Слышишь меня?";
	perform_tell(&sender, viewer.get(), words.data());
	sender.in_room = kNowhere;
	const auto &out = descriptor.pending_output;
	EXPECT_NE(out.find("CATEGORY\2TELL\1TEXT\2Кто-то сказал вам"), std::string::npos);
	EXPECT_NE(out.find(words), std::string::npos);
	EXPECT_EQ(out.find("Посланец"), std::string::npos);
	EXPECT_EQ(out.find("SOURCE_ID"), std::string::npos);
	EXPECT_EQ(out.find("ROOM_ID"), std::string::npos);
}

TEST_F(MSDP_Events, PreviouslyIssuedIdRequiresAVisibleLiveCharacter) {
	Command("REPORT", "ROOM_VIEW");
	Command("REPORT", "GAME_EVENT");
	const auto &ids = descriptor.msdp_view_ids;
	const auto room = viewer->in_room;
	const auto id = std::string(ids.current_id(viewer.get(), room, npc.get()));
	ASSERT_FALSE(id.empty());
	const auto target = "@" + id;
	EXPECT_FALSE(ids.matches(nullptr, room, npc.get(), target));
	EXPECT_FALSE(ids.matches(viewer.get(), room, npc.get(), id));
	EXPECT_FALSE(msdp::MatchesViewTarget(viewer.get(), static_cast<CharData *>(nullptr), target));
	auto check = [&](bool allowed) {
		EXPECT_EQ(msdp::MatchesViewTarget(viewer.get(), npc.get(), target), allowed);
		descriptor.pending_output.clear();
		msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "Шорох", npc.get());
		EXPECT_EQ(descriptor.pending_output.find("SOURCE_ID\2" + id + "\4") != std::string::npos, allowed);
	};
	check(true);
	viewer->SetPosition(EPosition::kSleep);
	check(false);
	viewer->SetPosition(EPosition::kStand);
	AFF_FLAGS(viewer.get()).set(EAffect::kBlind);
	check(false);
	AFF_FLAGS(viewer.get()).unset(EAffect::kBlind);
	const auto race = GET_RACE(npc.get());
	npc->set_race(ENpcRace::kConstruct);
	check(false);
	npc->set_race(race);
	npc->set_purged(true);
	check(false);
	npc->set_purged(false);
	check(true);
}

TEST_F(MSDP_ZoneEvents, SourceMustStillBelongToTheRecipientsCurrentSnapshot) {
	Command("REPORT", "ROOM_VIEW");
	Command("REPORT", "GAME_EVENT");
	auto speaks = [&]() {
		descriptor.pending_output.clear();
		msdp::SendGame(viewer.get(), msdp::Category::kSpeech, "Голос", npc.get());
		return descriptor.pending_output.find("SOURCE_ID") != std::string::npos;
	};
	EXPECT_TRUE(speaks());
	npc->in_room = top_of_world;
	EXPECT_FALSE(speaks());
	auto &people = world[viewer->in_room]->people;
	people.remove(npc.get());
	people.remove(viewer.get());
	viewer->in_room = top_of_world;
	world[top_of_world]->people = {viewer.get(), npc.get()};
	EXPECT_FALSE(speaks());
	descriptor.msdp_update_room_view();
	EXPECT_TRUE(speaks());
	descriptor.msdp_view_ids.begin(msdp::ViewIds::Scope::kRoom);
	EXPECT_FALSE(speaks());
	descriptor.msdp_view_ids.finish(msdp::ViewIds::Scope::kRoom);
	EXPECT_FALSE(speaks());
}

TEST_F(MSDP_Events, WrappedActOnlyIdentifiesAnExplicitSpeaker) {
	Command("REPORT", "ROOM_VIEW");
	Command("REPORT", "GAME_EVENT");
	viewer->player_specials->saved.stringLength = 12;
	auto hear = [&](const char *line) {
		descriptor.pending_output.clear();
		act(line, false, npc.get(), nullptr, viewer.get(), kToVict, "", msdp::Category::kSpeech);
		EXPECT_NE(descriptor.pending_output.find("\r\n"), std::string::npos);
		return descriptor.pending_output;
	};
	EXPECT_EQ(hear("В лесу раздался громкий вой.").find("SOURCE_ID"), std::string::npos);
	EXPECT_NE(hear("$n громко завыл в лесу.").find("SOURCE_ID\2" "1"), std::string::npos);
}

TEST_F(MSDP_Events, EscapesAreRemovedWithoutLosingAdjacentText) {
	Command("REPORT", "GAME_EVENT");
	msdp::SendGame(viewer.get(), msdp::Category::kRoom, "До\033[31m\033[1m и после\033[0m\033");
	EXPECT_NE(descriptor.pending_output.find("TEXT\2До и после\1"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find('\033'), std::string::npos);
}

TEST_F(MSDP_ZoneEvents, WaterActivityMatchesLookAndFlightTakesPrecedence) {
	auto *room = world[viewer->in_room];
	npc->SetPosition(EPosition::kStand);
	Command("REPORT", "GAME_EVENT");
	for (auto sector : {ESector::kWaterSwim, ESector::kWaterNoswim}) {
		room->sector_type = sector;
		descriptor.pending_output.clear();
		sight::list_char_to_char(room->people, viewer.get());
		EXPECT_NE(descriptor.pending_output.find("плавает здесь"), std::string::npos);
		EXPECT_NE(Snapshot().find("ACTIVITY\2SWIMMING"), std::string::npos);
	}
	AFF_FLAGS(npc.get()).set(EAffect::kFly);
	EXPECT_NE(Snapshot().find("ACTIVITY\2FLYING"), std::string::npos);
	npc->SetPosition(EPosition::kSleep);
	EXPECT_EQ(Snapshot().find("ACTIVITY\2FLYING"), std::string::npos);
}

TEST_F(MSDP_ZoneEvents, MapAndSnapshotAgreeOnRoomEntranceAndExitInCopiedZone) {
	zone_table.back().copy_from_zone = 72;
	auto exit = std::make_shared<ExitData>();
	exit->to_room(viewer->get_from_room());
	world[viewer->in_room]->dir_option[EDirection::kEast] = exit;
	const auto map = Command("SEND", "ROOM");
	EXPECT_NE(map.find("VNUM\2" "7207\1"), std::string::npos);
	EXPECT_NE(map.find("FROM_ROOM\2" "7208\1"), std::string::npos);
	EXPECT_NE(map.find("FROM_DIRECTION\2e"), std::string::npos);
	EXPECT_NE(map.find("EXITS\2\3\1e\2" "7208"), std::string::npos);
	EXPECT_NE(Snapshot().find("ROOM_ID\2" "7207\1"), std::string::npos);
	viewer->set_from_room(kNowhere);
	EXPECT_EQ(Command("SEND", "ROOM").find("FROM_ROOM"), std::string::npos);
}

TEST_F(MSDP_ZoneEvents, LookSendsDescriptionOnlyWhenTextWouldBeShown) {
	Command("REPORT", "GAME_EVENT");
	viewer->SetFlag(EPrf::kBrief);
	sight::look_at_room(viewer.get(), 0);
	EXPECT_EQ(descriptor.pending_output.find("Forest"), std::string::npos);
	descriptor.pending_output.clear();
	sight::look_at_room(viewer.get(), 1);
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2ROOM\1TEXT\2Forest"), std::string::npos);
	EXPECT_EQ(std::string(descriptor.output).find("Forest"), std::string::npos);
}

TEST_F(MSDP_ZoneEvents, ArenaSpectatorGetsOnlyRoomMessageWithoutActorId) {
	auto *arena = world[viewer->in_room];
	auto *stands = world[top_of_world];
	arena->set_flag(ERoomFlag::kArena);
	arena->set_flag(ERoomFlag::kArenaSend);
	stands->set_flag(ERoomFlag::kTribune);
	arena->people.remove(viewer.get());
	stands->people.push_back(viewer.get());
	viewer->in_room = top_of_world;
	auto *corridor = new RoomData();
	corridor->vnum = 4009;
	world.push_back(corridor);
	++top_of_world;
	auto *border = new RoomData();
	border->vnum = 4100;
	world.push_back(border);
	++top_of_world;
	Command("REPORT", "COMBAT_EVENT");
	viewer->player_specials->saved.stringLength = 12;
	act("$n ударил по щиту.", false, npc.get(), nullptr, nullptr, kToRoom | kToArenaListen, "", msdp::Category::kCombat);
	EXPECT_NE(descriptor.pending_output.find("ударил"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("щиту"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("\r\n"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("SOURCE_ID"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
}

class MSDP_Kills : public MSDP_ZoneEvents
{
 protected:
	IndexData index{4001};
	IndexData* saved_index = mob_index;
	CharData* saved_proto = mob_proto;
	MobRnum saved_top = top_of_mobt;
	std::vector<std::shared_ptr<Player>> allies;

	void SetUp() override
	{
		MSDP_ZoneEvents::SetUp();
		index.zone = -1;
		mob_index = &index;
		mob_proto = npc.get();
		top_of_mobt = 0;
		npc->set_rnum(0);
		npc->set_level(12);
		npc->set_max_hit(500);
		npc->set_hit(500);
		npc->set_exp(50);
		npc->SetFlag(ENpcFlag::kIgnoreRareKill);
		npc->mob_specials.MaxFactor = 1;
		viewer->set_level(10);
		viewer->set_class(ECharClass::kSorcerer);
		viewer->SetEnemy(npc.get());
	}

	void TearDown() override
	{
		viewer->followers.clear();
		for (auto& ally : allies)
		{
			ally->set_master(nullptr);
			ally->in_room = kNowhere;
			ally->desc = nullptr;
		}
		npc->set_rnum(kNobody);
		mob_index = saved_index;
		mob_proto = saved_proto;
		top_of_mobt = saved_top;
		MSDP_ZoneEvents::TearDown();
	}

	Player* Ally()
	{
		auto& ally = allies.emplace_back(std::make_shared<Player>());
		ally->player_specials = std::make_shared<player_special_data>();
		ally->set_level(10);
		ally->in_room = viewer->in_room;
		ally->set_master(viewer.get());
		viewer->followers.push_back(ally.get());
		AFF_FLAGS(ally.get()).set(EAffect::kGroup);
		AFF_FLAGS(viewer.get()).set(EAffect::kGroup);
		world[viewer->in_room]->people.push_back(ally.get());
		return ally.get();
	}

	ObjData::shared_ptr TestObject()
	{
		constexpr int vnum = 44840;
		auto rnum = obj_proto.get_rnum(vnum);
		if (rnum == kNothing)
		{
			rnum = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(vnum), vnum));
		}
		return world_objects.create_raw_from_prototype_by_rnum(rnum);
	}

	void SetCoin(ObjData* coin, int amount)
	{
		coin->set_type(EObjType::kMoney);
		coin->SetValue(ObjVal::EValueKey::kMoneyAmount, amount);
		coin->SetValue(ObjVal::EValueKey::kCurrency, currencies::kGoldVnum);
	}

	void Meter(const char* option)
	{
		std::string args(option);
		cmd_info[find_command("дметр")].command_pointer(viewer.get(), args.data(), 0, 0);
	}

	std::string Flush()
	{
		descriptor.pending_output.clear();
		descriptor.msdp_report_changed_vars();
		return descriptor.pending_output;
	}
};

TEST_F(MSDP_Kills, ProgressUsesSameFreeKillsAndLimitAsMobMax)
{
	EXPECT_NE(Command("REPORT", "KILL_PROGRESS").find("KILL_PROGRESS\2\5\6"), std::string::npos);
	EXPECT_TRUE(Flush().empty());
	process_mobmax(npc.get(), viewer.get());
	EXPECT_NE(Flush().find("MOB_LEVEL\2" "12\1KILLS\2" "0\1LIMIT\2" + std::to_string(get_max_kills(12))), std::string::npos);
	process_mobmax(npc.get(), viewer.get());
	EXPECT_NE(Flush().find("KILLS\2" "1"), std::string::npos);
	EXPECT_TRUE(Flush().empty());
	EXPECT_NE(Command("SEND", "KILL_PROGRESS").find("KILLS\2" "1"), std::string::npos);
	viewer->mobmax_remove(4001);
	EXPECT_NE(Flush().find("KILL_PROGRESS\2\5\6"), std::string::npos);
	viewer->mobmax_load(viewer.get(), 4001, 4, 12);
	EXPECT_NE(Flush().find("KILLS\2" "3"), std::string::npos);
	Command("UNREPORT", "KILL_PROGRESS");
	viewer->mobmax_remove(4001);
	EXPECT_TRUE(Flush().empty());
	descriptor.msdp_support(true);
	EXPECT_NE(Command("REPORT", "KILL_PROGRESS").find("KILL_PROGRESS\2\5\6"), std::string::npos);
	descriptor.state = EConState::kClose;
	EXPECT_TRUE(Command("SEND", "KILL_PROGRESS").empty());
	descriptor.state = EConState::kPlaying;
	descriptor.character = npc;
	EXPECT_TRUE(Command("SEND", "KILL_PROGRESS").empty());
	descriptor.character = viewer;
}

TEST_F(MSDP_Kills, LastHitDoesNotGuaranteeCredit)
{
	EXPECT_TRUE(Command("REPORT", "KILL_EVENT").empty());
	EXPECT_TRUE(Command("SEND", "KILL_EVENT").empty());
	// В TEST_BUILD права задаёт уровень, в обычной сборке нужен владелец.
	viewer->set_name("Стрибог");
	viewer->set_level(kLvlImmortal);
	ASSERT_TRUE(privilege::IsImmortal(viewer.get()));
	process_mobmax(npc.get(), viewer.get());
	EXPECT_NE(descriptor.pending_output.find("PARTICIPATED\2" "1\1LAST_HIT\2" "1\1CREDITED\2" "0"), std::string::npos);
	viewer->set_name("Миролад");
	viewer->set_level(10);
	ASSERT_FALSE(privilege::IsImmortal(viewer.get()));
	EXPECT_EQ(viewer->mobmax_get(4001), 0);
	descriptor.pending_output.clear();
	process_mobmax(npc.get(), viewer.get());
	EXPECT_NE(descriptor.pending_output.find("CREDITED\2" "1"), std::string::npos);
	EXPECT_EQ(viewer->mobmax_get(4001), 1);
	EXPECT_TRUE(Command("SEND", "KILL_EVENT").empty());
	EXPECT_EQ(descriptor.msdp_event_id, 2u);
}

TEST_F(MSDP_Kills, SameVisibleSpeciesAndReplayKeepStableKeys)
{
	auto packet = msdp::KillPacket(viewer.get(), npc.get(), true, false, true);
	std::stringstream first, replay, next;
	msdp::StreamSender(first).send(packet);
	msdp::StreamSender(replay).send(packet);
	EXPECT_EQ(first.str(), replay.str());
	EXPECT_NE(first.str().find("EVENT_ID\2" "1"), std::string::npos);
	EXPECT_NE(first.str().find("FIGHT_ID\2" + std::to_string(viewer->GetFightId())), std::string::npos);
	EXPECT_NE(first.str().find("SPECIES_ID\2" "1\1NAME\2Wolf"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
	EXPECT_EQ(viewer->mobmax_get(4001), 0);
	CharData other;
	other.SetNpcAttribute(true);
	other.SetFlag(EMobFlag::kNpc);
	other.player_specials = player_special_data::s_for_mobiles;
	other.set_name("Wolf");
	other.in_room = viewer->in_room;
	msdp::StreamSender(next).send(msdp::KillPacket(viewer.get(), &other, false, false, false));
	EXPECT_NE(next.str().find("SPECIES_ID\2" "1"), std::string::npos);
	EXPECT_NE(next.str().find("EVENT_ID\2" "2"), std::string::npos);
	other.in_room = kNowhere;
}

TEST_F(MSDP_Kills, AssistantCreditAndHiddenTargetsRemainPersonal)
{
	auto* ally = Ally();
	Command("REPORT", "KILL_EVENT");
	Meter("итоги");
	ASSERT_TRUE(descriptor.kills.details);
	msdp::NotifyKill(npc.get(), ally, {viewer.get()});
	EXPECT_NE(descriptor.pending_output.find("PARTICIPATED\2" "1\1LAST_HIT\2" "0\1CREDITED\2" "1"), std::string::npos);
	EXPECT_NE(std::string(descriptor.output).find("зачёт: да"), std::string::npos);
	viewer->SetEnemy(nullptr);
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	descriptor.pending_output.clear();
	msdp::NotifyKill(npc.get(), ally, {});
	EXPECT_NE(descriptor.pending_output.find("PARTICIPATED\2" "0"), std::string::npos);
	EXPECT_NE(std::string(descriptor.output).find("кто-то"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("Wolf"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("SPECIES_ID"), std::string::npos);
	npc->SetEnemy(viewer.get());
	descriptor.pending_output.clear();
	msdp::NotifyKill(npc.get(), ally, {});
	EXPECT_NE(descriptor.pending_output.find("PARTICIPATED\2" "1"), std::string::npos);
	npc->SetEnemy(nullptr);
	Meter("итоги");
	EXPECT_FALSE(descriptor.kills.details);
	Meter("очистить");
	viewer->desc = nullptr;
	Meter("итоги");
	viewer->desc = &descriptor;
	EXPECT_FALSE(descriptor.kills.details);
}

TEST_F(MSDP_Kills, RejectedEntriesAndReset)
{
	MobMax history;
	const auto revision = history.Revision();
	EXPECT_FALSE(history.add(npc.get(), 4001, 1, 12));
	EXPECT_FALSE(history.add(viewer.get(), -1, 1, 12));
	EXPECT_FALSE(history.add(viewer.get(), 4001, 0, 12));
	EXPECT_FALSE(history.add(viewer.get(), 4001, 1, -1));
	EXPECT_FALSE(history.add(viewer.get(), 4001, 1, 10000));
	EXPECT_FALSE(npc->mobmax_add(npc.get(), 4001, 1, 12));
	EXPECT_EQ(history.Revision(), revision);
	ASSERT_TRUE(history.add(viewer.get(), 4001, 1, 12));
	const auto added = history.Revision();
	history.clear();
	EXPECT_GT(history.Revision(), added);
	EXPECT_EQ(history.get_kill_count(4001), 0);
}

TEST_F(MSDP_Kills, RewardsArePositivePersonalChangesOnly)
{
	viewer->set_exp(100);
	msdp::ExperienceReceived(viewer.get(), 80);
	EXPECT_TRUE(descriptor.pending_output.empty());
	Command("REPORT", "REWARD_EVENT");
	msdp::ExperienceReceived(viewer.get(), 100);
	msdp::ExperienceReceived(viewer.get(), 110);
	descriptor.state = EConState::kClose;
	msdp::ExperienceReceived(viewer.get(), 90);
	descriptor.state = EConState::kPlaying;
	descriptor.character = npc;
	msdp::ExperienceReceived(viewer.get(), 90);
	descriptor.character = viewer;
	EXPECT_TRUE(descriptor.pending_output.empty());
	Meter("итоги");
	msdp::ExperienceReceived(viewer.get(), 83);
	EXPECT_NE(std::string(descriptor.output).find("Получено опыта за бой: 17"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("XP_GAINED\2" "17\1MONEY\2\5\6"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
}

TEST_F(MSDP_Kills, MarkedCoinsKeepOriginalFightUntilPickup)
{
	if (currencies::FindByTextIdNoCase(currencies::kGold).GetId() < 0)
	{
		currencies::CurrenciesLoader().Load(parser_wrapper::DataNode("cfg/economics/currencies.xml"));
	}
	auto corpse = TestObject();
	auto coin = TestObject();
	corpse->set_type(EObjType::kContainer);
	corpse->set_contains(coin.get());
		const auto shares = msdp::BattleParticipants(npc.get(), viewer.get());
	ASSERT_EQ(shares.size(), 1u);
	EXPECT_TRUE(msdp::BattleParticipants(npc.get(), nullptr).empty());
	EXPECT_TRUE(msdp::BattleParticipants(viewer.get(), viewer.get()).empty());
	npc->in_room = kNowhere;
	EXPECT_TRUE(msdp::BattleParticipants(npc.get(), viewer.get()).empty());
	npc->in_room = viewer->in_room;
	msdp::MarkBattleMoney(nullptr, shares);
	msdp::MarkBattleMoney(corpse.get(), {});
	msdp::MarkBattleMoney(corpse.get(), shares);
	EXPECT_FALSE(coin->battle_shares);
	SetCoin(coin.get(), 17);
	Command("REPORT", "REWARD_EVENT");
	Meter("итоги");
	const auto fight = viewer->GetFightId();
	msdp::MarkBattleMoney(corpse.get(), shares);
	ASSERT_TRUE(coin->battle_shares);
	EXPECT_TRUE(descriptor.pending_output.empty());
	corpse->set_contains(nullptr);
	viewer->SetEnemy(nullptr);
	viewer->SetEnemy(npc.get());
	ASSERT_NE(fight, viewer->GetFightId());
	PlaceObjToInventory(coin.get(), viewer.get());
	get_check_money(viewer.get(), coin.get(), corpse.get());
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 17);
	EXPECT_NE(descriptor.pending_output.find("FIGHT_ID\2" + std::to_string(fight) + "\1"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("CURRENCY\2" + currencies::TextIdByVnum(currencies::kGoldVnum) + "\1AMOUNT\2" "17"), std::string::npos);
	EXPECT_NE(std::string(descriptor.output).find("Ваша доля за бой: 17"), std::string::npos);
	EXPECT_FALSE(coin->battle_shares);
	get_check_money(viewer.get(), corpse.get(), nullptr);
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
	ExtractObjFromWorld(corpse.get());
}

TEST_F(MSDP_Kills, NoRewardForMissingOrDisconnectedRecipient)
{
	Command("REPORT", "REWARD_EVENT");
	msdp::BattleShares shares{{{}, 1}, {viewer, 1}};
	msdp::BeginPickup(shares, currencies::kGoldVnum);
	msdp::EndPickup(shares, currencies::kGoldVnum);
	viewer->desc = nullptr;
	shares.back().before = -10;
	msdp::EndPickup(shares, currencies::kGoldVnum);
	viewer->desc = &descriptor;
	EXPECT_TRUE(descriptor.pending_output.empty());
}

class MSDP_KillAwards : public MSDP_Kills
{
 protected:
	void SetUp() override
	{
		MSDP_Kills::SetUp();
		using parser_wrapper::DataNode;
		MUD::Feats().Reload(DataNode("cfg/feats.xml").Children("feat"));
		MUD::Classes().Reload(DataNode("cfg/classes/pc_classes.xml").Children("class"));
		experience::ExperienceTableLoader().Load(DataNode(std::string(BYLINS_SOURCE_ROOT) + "/lib.template/cfg/experience_table.xml"));
		viewer->set_exp(experience::GetExpUntilNextLvl(viewer.get(), 10));
	}

	void TearDown() override
	{
		parser_wrapper::DataNode data("cfg/classes/pc_classes.xml");
		MUD::Classes().Reload(data.Children("empty"));
		MUD::Feats().Reload(data.Children("empty"));
		MSDP_Kills::TearDown();
	}
};

class MSDP_Journal : public MSDP_KillAwards
{
protected:
	void SetUp() override
	{
		MSDP_KillAwards::SetUp();
		if (currencies::FindByTextIdNoCase(currencies::kGold).GetId() < 0)
		{
			currencies::CurrenciesLoader().Load(parser_wrapper::DataNode("cfg/economics/currencies.xml"));
		}
	}

	bool RunQuest(const std::string& command)
	{
		return journal::Apply(viewer.get(), command);
	}

	std::string Tick()
	{
		descriptor.pending_output.clear();
		descriptor.msdp_update_items();
		return descriptor.pending_output;
	}

	std::string Text()
	{
		descriptor.bufptr = 0;
		descriptor.bufspace = kSmallBufsize - 1;
		*descriptor.output = '\0';
		do_quest(viewer.get(), nullptr, 0, 0);
		return descriptor.output;
	}

	Player& Hero()
	{
		return static_cast<Player&>(*viewer);
	}
};

class MSDP_Services : public MSDP_Journal
{
protected:
	bool Offer(const std::string& command)
	{
		return msdp::AnnounceService(viewer.get(), npc.get(), command);
	}

	std::string List(std::string name = {})
	{
		descriptor.bufptr = 0;
		descriptor.bufspace = kSmallBufsize - 1;
		*descriptor.output = '\0';
		msdp::ShowServices(viewer.get(), name.data(), 0, 0);
		return descriptor.output;
	}
};

TEST_F(MSDP_Services, NoGuessingFromSpeechAndNoReportsAfterUnsubscribe)
{
	npc->player_data.long_descr = "Предлагаю ремонт и поручение!";
	EXPECT_NE(Command("LIST", "REPORTABLE_VARIABLES").find("SERVICE_OFFERS"), std::string::npos);
	const auto empty = Command("REPORT", "SERVICE_OFFERS");
	EXPECT_NE(empty.find("SERVICE_OFFERS\2\5\6"), std::string::npos);
	EXPECT_TRUE(Command("REPORT", "SERVICE_OFFERS").empty());
	EXPECT_EQ(Command("SEND", "SERVICE_OFFERS"), empty);
	EXPECT_EQ(Snapshot().find("QUEST_AVAILABLE"), std::string::npos);
	EXPECT_NE(List().find("не предложили"), std::string::npos);
	ASSERT_TRUE(Offer("DIALOG Расспросить о дороге"));
	EXPECT_NE(Tick().find("LABEL\2Расспросить о дороге"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
	EXPECT_NE(Snapshot().find("ROLE\2GUIDE"), std::string::npos);
	EXPECT_NE(List().find("Расспросить"), std::string::npos);
	EXPECT_TRUE(Command("UNREPORT", "SERVICE_OFFERS").empty());
	ASSERT_TRUE(Offer("CLEAR"));
	EXPECT_TRUE(Tick().empty());
	EXPECT_EQ(Command("REPORT", "SERVICE_OFFERS"), empty);
}

TEST_F(MSDP_Services, MerchantKeepsTradeAfterAcceptingTheLastQuest)
{
	specials::RegisterMob(index.vnum, specials::ESpecial::kShop);
	EXPECT_EQ(Snapshot().find("QUEST_AVAILABLE"), std::string::npos);
	EXPECT_TRUE(Offer("QUEST 12 Переправа"));
	EXPECT_TRUE(Offer("QUEST 13 Доставка"));
	const auto before = Snapshot();
	EXPECT_NE(before.find("ROLE\2MERCHANT"), std::string::npos);
	EXPECT_NE(before.find("ACTIONS\2\5\2TRADE\2REPAIR\2QUEST\6"), std::string::npos);
	EXPECT_NE(before.find("QUEST_AVAILABLE\2" "1"), std::string::npos);
	const auto offers = Command("REPORT", "SERVICE_OFFERS");
	EXPECT_NE(offers.find("Переправа"), std::string::npos);
	EXPECT_NE(offers.find("-QUEST-2"), std::string::npos);
	EXPECT_TRUE(Offer("QUEST 13 Доставка"));
	EXPECT_TRUE(Tick().empty());
	EXPECT_EQ(offers.find("TRADE"), std::string::npos);
	EXPECT_TRUE(RunQuest("stage 12 1 Переправа"));
	const auto one = Tick();
	EXPECT_EQ(one.find("Переправа"), std::string::npos);
	EXPECT_NE(one.find("Доставка"), std::string::npos);
	EXPECT_NE(one.find("-QUEST-2"), std::string::npos);
	EXPECT_NE(Snapshot().find("QUEST_AVAILABLE\2" "1"), std::string::npos);
	EXPECT_TRUE(RunQuest("stage 13 1 Доставка"));
	EXPECT_EQ(Tick().find("Доставка"), std::string::npos);
	EXPECT_NE(Snapshot().find("QUEST_AVAILABLE\2" "0"), std::string::npos);
	EXPECT_NE(List().find("нет новых поручений"), std::string::npos);
	EXPECT_TRUE(RunQuest("finish 13 1 0 0 0"));
	EXPECT_NE(Snapshot().find("ACTIONS\2\5\2TRADE\2REPAIR\6"), std::string::npos);
	EXPECT_NE(Snapshot().find("QUEST_AVAILABLE\2" "0"), std::string::npos);
	specials::UnregisterMob(index.vnum, specials::ESpecial::kShop);
}

TEST_F(MSDP_Services, PersonalOffersFollowOnlyTheRecipient)
{
	ASSERT_TRUE(Offer("QUEST 12 Поход"));
	ASSERT_TRUE(RunQuest("stage 12 1 Поход"));
	const auto closed = Snapshot();
	EXPECT_NE(closed.find("QUEST_AVAILABLE\2" "0"), std::string::npos);
	auto other = std::make_shared<Player>();
	other->player_specials = std::make_shared<player_special_data>();
	other->in_room = viewer->in_room;
	other->desc = &descriptor;
	descriptor.character = other;
	EXPECT_EQ(List().find("Поход"), std::string::npos);
	EXPECT_TRUE(msdp::AnnounceService(other.get(), npc.get(), "QUEST 12 Поход"));
	other->SetPosition(EPosition::kStand);
	EXPECT_NE(Command("SEND", "ROOM_VIEW").find("QUEST_AVAILABLE\2" "1"), std::string::npos);
	other->desc = nullptr;
	other->in_room = kNowhere;
	descriptor.character = viewer;
	EXPECT_EQ(Snapshot().find("QUEST_AVAILABLE"), std::string::npos);
	EXPECT_TRUE(Offer("QUEST 0"));
	EXPECT_NE(Snapshot().find("ROLE\2QUEST_GIVER"), std::string::npos);
	EXPECT_NE(Snapshot().find("QUEST_AVAILABLE\2" "0"), std::string::npos);
}

TEST_F(MSDP_Services, LossOfVisibilityAndDepartureWithdrawTheList)
{
	ASSERT_TRUE(Offer("DIALOG Узнать слухи"));
	const auto initial = Command("REPORT", "SERVICE_OFFERS");
	EXPECT_NE(initial.find("Узнать слухи"), std::string::npos);
	npc->SetCharAliases("волк");
	EXPECT_NE(List("волк").find("слухи"), std::string::npos);
	EXPECT_EQ(List("заяц").find("слухи"), std::string::npos);
	viewer->SetPosition(EPosition::kRest);
	EXPECT_NE(Tick().find("BLOCK_REASON\2POSITION\1AVAILABLE\2" "0"), std::string::npos);
	viewer->SetPosition(EPosition::kSleep);
	EXPECT_NE(Tick().find("SERVICE_OFFERS\2\5\6"), std::string::npos);
	EXPECT_EQ(List().find("слухи"), std::string::npos);
	viewer->SetPosition(EPosition::kStand);
	EXPECT_EQ(Tick(), initial);
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, npc.get());
	EXPECT_NE(Tick().find("SERVICE_OFFERS\2\5\6"), std::string::npos);
	EXPECT_TRUE(Offer("DIALOG Новый разговор"));
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, viewer.get());
	EXPECT_EQ(Snapshot().find("GUIDE"), std::string::npos);
}

TEST_F(MSDP_Services, UnregisteredSpeakerCannotPublishAPersonalOffer)
{
	character_list.remove(npc);
	character_list.purge();
	Offer("DIALOG Прежнее предложение");
	EXPECT_EQ(Snapshot().find("GUIDE"), std::string::npos);
	EXPECT_EQ(List().find("Прежнее предложение"), std::string::npos);
	EXPECT_NE(Command("SEND", "SERVICE_OFFERS").find("SERVICE_OFFERS\2\5\6"), std::string::npos);
	character_list.push_front(npc);
	EXPECT_TRUE(Offer("DIALOG Новое предложение"));
	EXPECT_TRUE(Tick().empty());
	EXPECT_NE(Command("SEND", "SERVICE_OFFERS").find("Новое предложение"), std::string::npos);
	EXPECT_TRUE(Offer("CLEAR"));
	EXPECT_EQ(List().find("Новое предложение"), std::string::npos);
}

TEST_F(MSDP_Services, TextAndSubscriptionHideTheSameProvider)
{
	npc->SetCharAliases("волк");
	ASSERT_TRUE(Offer("DIALOG Выбрать путь"));
	EXPECT_NE(Command("REPORT", "SERVICE_OFFERS").find("Выбрать путь"), std::string::npos);
	EXPECT_NE(List("волк").find("Выбрать путь"), std::string::npos);
	AFF_FLAGS(viewer.get()).set(EAffect::kBlind);
	EXPECT_EQ(List("волк").find("Выбрать путь"), std::string::npos);
	EXPECT_NE(Tick().find("SERVICE_OFFERS\2\5\6"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
	AFF_FLAGS(viewer.get()).unset(EAffect::kBlind);
	EXPECT_NE(Tick().find("Выбрать путь"), std::string::npos);
	EXPECT_TRUE(Command("UNREPORT", "SERVICE_OFFERS").empty());
	EXPECT_TRUE(Offer("CLEAR"));
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Services, DetachedSessionsCannotShareAList)
{
	EXPECT_TRUE(Offer("DIALOG Советы"));
	descriptor.character.reset();
	EXPECT_FALSE(Offer("DIALOG Не для меня"));
	EXPECT_TRUE(Command("SEND", "SERVICE_OFFERS").empty());
	EXPECT_NE(List().find("не предложили"), std::string::npos);
	descriptor.character = viewer;
	viewer->desc = nullptr;
	EXPECT_TRUE(Command("SEND", "SERVICE_OFFERS").empty());
	EXPECT_FALSE(Offer("DIALOG Новости"));
	EXPECT_TRUE(List().empty());
	viewer->desc = &descriptor;
	viewer->in_room = kNowhere;
	EXPECT_TRUE(Command("SEND", "SERVICE_OFFERS").empty());
	viewer->in_room = npc->in_room;
	npc->in_room = kNowhere;
	EXPECT_FALSE(Offer("DIALOG Ушёл"));
	npc->in_room = viewer->in_room;
	npc->set_rnum(kNobody);
	EXPECT_NE(Snapshot().find("GUIDE"), std::string::npos);
	npc->set_rnum(1);
	EXPECT_NE(Snapshot().find("GUIDE"), std::string::npos);
	npc->set_rnum(0);
	const auto list = Command("REPORT", "SERVICE_OFFERS");
	EXPECT_TRUE(Command("UNREPORT", "ROOM_VIEW").empty());
	EXPECT_EQ(Command("SEND", "SERVICE_OFFERS"), list);
}

TEST_F(MSDP_Services, MobTriggerCanPublishOnlyItsOwnOffer)
{
	Trigger trigger(0, "Советы", MOB_TRIGGER, MTRIG_COMMAND);
	viewer->set_uid(921084);
	chardata_by_uid[viewer->get_uid()] = viewer.get();
	add_var_cntx(trigger.var_list, "actor", std::string(1, UID_CHAR) + std::to_string(viewer->get_uid()), 0);
	std::string actor = "actor";
	std::string field = "service";
	std::string command = "DIALOG Узнать дорогу";
	std::array<char, 16> result{};
	find_replacement(npc.get(), nullptr, &trigger, MOB_TRIGGER, actor.data(), field.data(),
		command.data(), result.data(), result.size());
	EXPECT_STREQ(result.data(), "1");
	EXPECT_NE(List().find("Узнать дорогу"), std::string::npos);
	find_replacement(npc.get(), nullptr, &trigger, MOB_TRIGGER, actor.data(), field.data(),
		nullptr, result.data(), result.size());
	EXPECT_STREQ(result.data(), "0");
	find_replacement(world[viewer->in_room], nullptr, &trigger, WLD_TRIGGER, actor.data(), field.data(),
		command.data(), result.data(), result.size());
	EXPECT_STREQ(result.data(), "0");
	chardata_by_uid.erase(viewer->get_uid());
}

TEST_F(MSDP_Services, SpecialHandlersPublishOnlyPublicServices)
{
	using specials::ESpecial;
	for (const auto handler : {ESpecial::kBank, ESpecial::kMail, ESpecial::kRent, ESpecial::kGuild, ESpecial::kPuff})
	{
		specials::RegisterMob(index.vnum, handler);
	}
	const auto report = Command("SEND", "SERVICE_OFFERS");
	EXPECT_NE(report.find("SERVICE\2TRAIN"), std::string::npos);
	EXPECT_NE(report.find("SERVICE\2BANK"), std::string::npos);
	EXPECT_NE(report.find("SERVICE\2MAIL"), std::string::npos);
	EXPECT_NE(report.find("SERVICE\2RENT"), std::string::npos);
	EXPECT_EQ(report.find("PUFF"), std::string::npos);
	for (const auto handler : {ESpecial::kBank, ESpecial::kMail, ESpecial::kRent, ESpecial::kGuild, ESpecial::kPuff})
	{
		specials::UnregisterMob(index.vnum, handler);
	}
}

TEST_F(MSDP_Services, OnlyLocalHandlersCanMakeExplicitAnnouncements)
{
	EXPECT_TRUE(Offer("CLEAR"));
	EXPECT_FALSE(msdp::AnnounceService(nullptr, npc.get(), "CLEAR"));
	EXPECT_FALSE(msdp::AnnounceService(viewer.get(), nullptr, "CLEAR"));
	EXPECT_FALSE(msdp::AnnounceService(viewer.get(), viewer.get(), "CLEAR"));
	EXPECT_FALSE(Offer("QUEST нет"));
	EXPECT_FALSE(Offer("QUEST -4 Неизвестно"));
	EXPECT_FALSE(Offer("QUEST 12"));
	EXPECT_FALSE(Offer("QUEST 12текст"));
	EXPECT_FALSE(Offer("QUEST 0 Подмена"));
	EXPECT_FALSE(Offer("DIALOG"));
	EXPECT_FALSE(Offer("DIALOG " + std::string(241, 'a')));
	EXPECT_FALSE(Offer("DIALOG два\nсообщения"));
	EXPECT_FALSE(Offer("REPAIR 1"));
	std::string self = "self";
	std::string field = "service";
	std::string command = "DIALOG Слухи";
	std::array<char, 16> result{};
	find_replacement(npc.get(), nullptr, nullptr, MOB_TRIGGER, self.data(), field.data(),
		command.data(), result.data(), result.size());
	EXPECT_STREQ(result.data(), "0");
	npc->in_room = top_of_world;
	EXPECT_FALSE(Offer("QUEST 1 Письмо"));
	npc->desc = &descriptor;
	descriptor.character = npc;
	EXPECT_FALSE(msdp::AnnounceService(npc.get(), npc.get(), "DIALOG Подмена"));
	descriptor.character = viewer;
	npc->desc = nullptr;
	npc->in_room = viewer->in_room;
	descriptor.state = EConState::kDisconnect;
	EXPECT_TRUE(Command("SEND", "SERVICE_OFFERS").empty());
	descriptor.state = EConState::kPlaying;
}

TEST_F(MSDP_Journal, DiscoveryEmptyListAndExplicitReads)
{
	EXPECT_NE(Command("LIST", "REPORTABLE_VARIABLES").find("QUEST_STATE"), std::string::npos);
	const auto empty = Command("REPORT", "QUEST_STATE");
	EXPECT_NE(empty.find("QUEST_STATE"), std::string::npos);
	EXPECT_EQ(empty.find("QUEST_ID"), std::string::npos);
	EXPECT_TRUE(Command("REPORT", "QUEST_STATE").empty());
	EXPECT_TRUE(Tick().empty());
	EXPECT_EQ(Command("SEND", "QUEST_STATE"), empty);
	EXPECT_NE(Text().find("нет поручений"), std::string::npos);
	EXPECT_TRUE(Command("UNREPORT", "QUEST_STATE").empty());
	ASSERT_TRUE(RunQuest("stage 12 1 У переправы"));
	EXPECT_TRUE(Tick().empty());
	const auto full = Command("REPORT", "QUEST_STATE");
	EXPECT_NE(full.find("TITLE\2У переправы"), std::string::npos);
	EXPECT_TRUE(Command("UNREPORT", "QUEST_STATE").empty());
	EXPECT_EQ(Command("REPORT", "QUEST_STATE"), full);
}

TEST_F(MSDP_Journal, InvalidOrDetachedPlayersHaveNoJournal)
{
	EXPECT_FALSE(journal::Apply(nullptr, "stage 7 1 Никого"));
	journal::Show(nullptr);
	npc->desc = &descriptor;
	journal::Show(npc.get());
	npc->desc = nullptr;
	EXPECT_EQ(descriptor.bufptr, 0);
	descriptor.character.reset();
	EXPECT_TRUE(Command("SEND", "QUEST_STATE").empty());
	descriptor.character = viewer;
	EXPECT_FALSE(journal::Apply(npc.get(), "stage 1 2 Секрет"));
	ASSERT_TRUE(RunQuest("stage 1 2 Тайна"));
	viewer->desc = nullptr;
	EXPECT_TRUE(Command("SEND", "QUEST_STATE").empty());
	viewer->desc = &descriptor;
	descriptor.state = EConState::kGetName;
	EXPECT_TRUE(Command("SEND", "QUEST_STATE").empty());
	descriptor.state = EConState::kPlaying;
	const auto room = viewer->in_room;
	viewer->in_room = kNowhere;
	EXPECT_FALSE(RunQuest("stage 3 1 Ещё"));
	EXPECT_TRUE(Command("SEND", "QUEST_STATE").empty());
	viewer->in_room = room;
	descriptor.character = npc;
	EXPECT_TRUE(Command("SEND", "QUEST_STATE").empty());
	descriptor.character = viewer;
	EXPECT_NE(Command("SEND", "QUEST_STATE").find("Тайна"), std::string::npos);
}

TEST_F(MSDP_Journal, ScriptPublishesOnlyTheCurrentStage)
{
	std::string self = "self";
	std::string field = "journal";
	std::string command = "stage 12 1 Три шкуры";
	std::array<char, 16> result{};
	find_replacement(viewer.get(), nullptr, nullptr, MOB_TRIGGER, self.data(), field.data(),
		command.data(), result.data(), result.size());
	ASSERT_STREQ(result.data(), "1");
	command = "finish 12 4 0 0 0";
	find_replacement(viewer.get(), nullptr, nullptr, MOB_TRIGGER, self.data(), field.data(),
		command.data(), result.data(), result.size());
	EXPECT_STREQ(result.data(), "0");
	std::string secret = "скрытая развязка";
	Hero().quested_add(viewer.get(), 901, secret.data());
	field = "quested";
	command = "901";
	find_replacement(viewer.get(), nullptr, nullptr, MOB_TRIGGER, self.data(), field.data(),
		command.data(), result.data(), result.size());
	EXPECT_STREQ(result.data(), "1");
	ASSERT_TRUE(RunQuest("goal 12 1 3 0 2 0 1 Разговоры"));
	const auto first = Command("REPORT", "QUEST_STATE");
	EXPECT_NE(first.find("Разговоры"), std::string::npos);
	EXPECT_EQ(first.find("COLLECTED"), std::string::npos);
	EXPECT_EQ(first.find(secret), std::string::npos);
	EXPECT_EQ(Text().find(secret), std::string::npos);
	EXPECT_TRUE(RunQuest("stage 12 1 Три шкуры"));
	EXPECT_TRUE(Tick().empty());
	ASSERT_TRUE(RunQuest("stage 12 2 Три шкуры"));
	const auto next = Tick();
	EXPECT_NE(next.find("STAGE_ID\2" "2"), std::string::npos);
	EXPECT_EQ(next.find("Разговоры"), std::string::npos);
	EXPECT_FALSE(RunQuest("stage 12 1 Старая запись"));
	EXPECT_FALSE(RunQuest("finish 12 1 25 0 0"));
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Journal, InvalidUpdatesNeverGrantCredit)
{
	for (const auto* command : {"", "stage 0 1 А", "stage 1 0 Б", "stage -1 1 В", "stage 1 1 ",
		"stage 1 1 Х\nQLog: done 1 1", "goal 1 1 2 0 1 1 1 А", "finish 1 1 0 0 0"})
	{
		EXPECT_FALSE(RunQuest(command)) << command;
	}
	EXPECT_TRUE(Hero().quest_journal.empty());
	ASSERT_TRUE(RunQuest("stage 1 1 А"));
	for (const auto* command : {"finish 1 1 25 0 5 лишнее", "goal 1 1 3 0 1 0 0", "goal 1 1 0 1 1 0 0 А", "goal 1 1 1 -1 1 0 0 А",
		"goal 1 1 1 0 0 0 0 Б", "goal 1 1 1 0 3 -1 0 В", "goal 1 1 1 0 3 0 -1 Г",
		"goal 1 1 1 0 2 0 3 Д", "finish 1 1 5", "finish 1 1 -5 0 1", "finish 1 1 0 -1 1",
		"finish 1 1 0 0 -1", "finish 1 1 0 99999 1", "done 1 1"})
	{
		EXPECT_FALSE(RunQuest(command)) << command;
	}
	EXPECT_FALSE(RunQuest("stage 2 1 " + std::string(300, 'x')));
	EXPECT_TRUE(Hero().quest_journal.at(1).goals.empty());
	EXPECT_FALSE(Hero().quest_journal.at(1).completed);
}

TEST_F(MSDP_Journal, CollectedTurnedAndCreditedAreIndependent)
{
	auto one = TestObject();
	auto two = TestObject();
	auto hidden = TestObject();
	auto rnum = obj_proto.get_rnum(44842);
	if (rnum == kNothing)
	{
		rnum = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(44842), 44842));
	}
	auto bag = world_objects.create_raw_from_prototype_by_rnum(rnum);
	bag->set_type(EObjType::kContainer);
	bag->SetValue(ObjVal::EValueKey::kContainerFlags, 0);
	hidden->set_extra_flag(EObjFlag::kInvisible);
	PlaceObjToInventory(bag.get(), viewer.get());
	PlaceObjIntoObj(one.get(), bag.get());
	PlaceObjIntoObj(two.get(), bag.get());
	auto inner = world_objects.create_raw_from_prototype_by_rnum(rnum);
	inner->set_type(EObjType::kContainer);
	inner->SetValue(ObjVal::EValueKey::kContainerFlags, 0);
	PlaceObjIntoObj(inner.get(), bag.get());
	PlaceObjIntoObj(hidden.get(), inner.get());
	EXPECT_TRUE(RunQuest("stage 12 2 Три шкуры"));
	EXPECT_TRUE(RunQuest("goal 12 2 1 44840 3 1 1 Шкуры"));
	const auto report = Command("REPORT", "QUEST_STATE");
	EXPECT_NE(report.find("REQUIRED\2" "3\1COLLECTED\2" "2\1TURNED_IN\2" "1\1CREDITED\2" "1"), std::string::npos);
	EXPECT_FALSE(RunQuest("finish 12 2 0 0 20"));
	EXPECT_TRUE(RunQuest("goal 12 2 1 44840 3 1 1 Шкуры"));
	EXPECT_TRUE(Tick().empty());
	RemoveObjFromObj(one.get());
	PlaceObjToInventory(one.get(), viewer.get());
	EXPECT_TRUE(Tick().empty());
	bag->SetValue(ObjVal::EValueKey::kContainerFlags, to_underlying(EContainerFlag::kShutted));
	EXPECT_NE(Tick().find("COLLECTED\2" "1"), std::string::npos);
	bag->SetValue(ObjVal::EValueKey::kContainerFlags, to_underlying(EContainerFlag::kLockedUp));
	EXPECT_TRUE(Tick().empty());
	RemoveObjFromChar(one.get());
	GET_EQ(viewer.get(), EEquipPos::kWield) = one.get();
	EXPECT_TRUE(Tick().empty());
	GET_EQ(viewer.get(), EEquipPos::kWield) = nullptr;
	EXPECT_NE(Tick().find("COLLECTED\2" "0"), std::string::npos);
	ExtractObjFromWorld(one.get());
	ExtractObjFromWorld(hidden.get());
	ExtractObjFromWorld(inner.get());
	ExtractObjFromWorld(two.get());
	ExtractObjFromWorld(bag.get());
	EXPECT_TRUE(Tick().empty());
	EXPECT_NE(Text().find("при себе 0, сдано 1, зачтено 1"), std::string::npos);
	EXPECT_TRUE(RunQuest("goal 12 2 1 44840 3 3 2 Шкуры"));
	EXPECT_FALSE(RunQuest("finish 12 2 0 0 0"));
	EXPECT_TRUE(RunQuest("goal 12 2 1 44840 3 3 3 Шкуры"));
	EXPECT_NE(Tick().find("ACTIVE"), std::string::npos);
	EXPECT_TRUE(RunQuest("finish 12 2 0 0 0"));
	const auto done = Tick();
	EXPECT_NE(done.find("COMPLETED"), std::string::npos);
	EXPECT_EQ(done.find("COLLECTED"), std::string::npos);
	EXPECT_NE(Text().find("выполнено"), std::string::npos);
}

TEST_F(MSDP_Journal, PersonalRewardDoesNotReplayOrTrackLaterPurchases)
{
	const auto before = viewer->get_exp();
	Command("REPORT", "REWARD_EVENT");
	ASSERT_TRUE(RunQuest("stage 12 2 Переправа"));
	ASSERT_TRUE(RunQuest("finish 12 2 100 0 20"));
	EXPECT_EQ(viewer->get_exp() - before, 100);
	const auto event = descriptor.pending_output;
	EXPECT_NE(event.find("REWARD_EVENT"), std::string::npos);
	EXPECT_NE(event.find("QUEST_ID\2" "12\1XP_GAINED\2" "100"), std::string::npos);
	EXPECT_NE(event.find("CURRENCY\2kKuna\1AMOUNT\2" "20"), std::string::npos);
	EXPECT_EQ(event.find("FIGHT_ID"), std::string::npos);
	EXPECT_FALSE(RunQuest("stage 12 2 Переправа"));
	EXPECT_FALSE(RunQuest("finish 12 2 100 0 20"));
	EXPECT_EQ(currencies::RemoveHand(*viewer, 0, 5), 0);
	EXPECT_EQ(currencies::GetHand(*viewer, 0), 15);
	EXPECT_EQ(descriptor.pending_output, event);
	EXPECT_TRUE(Command("SEND", "REWARD_EVENT").empty());
	ASSERT_TRUE(RunQuest("stage 13 1 Находка"));
	ASSERT_TRUE(RunQuest("finish 13 1 5 0 0"));
	EXPECT_NE(descriptor.pending_output.find("EVENT_ID\2" "2"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("CURRENCY"), std::string::npos);
}

TEST_F(MSDP_Journal, OnlyRealPaymentsAreReported)
{
	const auto cap = MUD::Currency(0).GetMaxAmount();
	currencies::SetHand(*viewer, 0, cap - 3);
	Command("REPORT", "REWARD_EVENT");
	ASSERT_TRUE(RunQuest("stage 1 1 Клад"));
	ASSERT_TRUE(RunQuest("finish 1 1 0 0 20"));
	EXPECT_NE(descriptor.pending_output.find("AMOUNT\2" "3"), std::string::npos);
	Command("REPORT", "REWARD_EVENT");
	ASSERT_TRUE(RunQuest("stage 2 1 Ещё клад"));
	EXPECT_FALSE(RunQuest("finish 2 1 0 0 20"));
	EXPECT_FALSE(Hero().quest_journal.at(2).completed);
	EXPECT_EQ(currencies::RemoveHand(*viewer, 0, 20), 0);
	EXPECT_TRUE(RunQuest("finish 2 1 0 0 20"));
	EXPECT_NE(descriptor.pending_output.find("AMOUNT\2" "20"), std::string::npos);
	descriptor.pending_output.clear();
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_TRUE(RunQuest("stage 3 1 Беседа"));
	viewer->desc = nullptr;
	EXPECT_TRUE(RunQuest("finish 3 1 0 0 0"));
	viewer->desc = &descriptor;
	descriptor.character = npc;
	EXPECT_TRUE(RunQuest("stage 4 1 Разговор"));
	EXPECT_TRUE(RunQuest("finish 4 1 0 0 0"));
	descriptor.character = viewer;
	EXPECT_TRUE(descriptor.pending_output.empty());
}

TEST_F(MSDP_Journal, PlayerFileRestoresStagesWithoutGivingTheRewardAgain)
{
	ASSERT_TRUE(RunQuest("stage 12 2 Три шкуры"));
	ASSERT_TRUE(RunQuest("goal 12 2 1 44840 3 1 1 Шкуры"));
	ASSERT_TRUE(RunQuest("stage 17 3 Переправа"));
	ASSERT_TRUE(RunQuest("finish 17 3 0 0 20"));
	BufferedFileWriter saved;
	Hero().quested_save(saved);
	const char* name = "Journaltest";
	const std::string mail = "journal-test@example.invalid";
	ASSERT_FALSE(accounts.contains(mail));
	std::array<char, kMaxStringLength> path{};
	ASSERT_TRUE(get_filename(name, path.data(), path.size(), kPlayersFile));
	const std::filesystem::path file(path.data());
	ASSERT_FALSE(std::filesystem::exists(file));
	std::filesystem::create_directories(file.parent_path());
	{
		std::ofstream out(file, std::ios::binary);
		out << "Name: Journaltest\nEMal: " << mail << "\nRebt: 1\n" << saved.str()
			<< "QLog: daily 12\nQLog: finish 12 2 50 0 5\nQst : 83 тайна~\n";
		ASSERT_TRUE(out.good());
	}
	auto copy = std::make_shared<Player>();
	const auto loaded = copy->load_char_ascii(name, ELoadCharFlags::kNoCrcCheck);
	std::filesystem::remove(file);
	accounts.erase(mail);
	ASSERT_GT(loaded, 0);
	ASSERT_TRUE(copy->quested_get(83));
	EXPECT_EQ(copy->quested_get_text(83), "тайна");
	EXPECT_EQ(copy->quest_journal.size(), 2u);
	EXPECT_EQ(copy->quest_journal.at(12).stage, 2);
	EXPECT_FALSE(copy->quest_journal.at(12).completed);
	const auto& goal = copy->quest_journal.at(12).goals.at(1);
	EXPECT_EQ(goal.turned, 1);
	EXPECT_EQ(goal.credited, 1);
	EXPECT_EQ(goal.name, "Шкуры");
	EXPECT_TRUE(copy->quest_journal.at(17).completed);
	EXPECT_EQ(currencies::GetHand(*copy, 0), 0);
	copy->in_room = viewer->in_room;
	EXPECT_FALSE(journal::Apply(copy.get(), "finish 17 3 0 0 20"));
	copy->in_room = kNowhere;
}

TEST_F(MSDP_Journal, DailyPaymentHasItsOwnNumberAndAccountCooldown)
{
	class DailyPlayer final : public Player
	{
	public:
		std::shared_ptr<Account> get_account() override
		{
			return account_;
		}

	private:
		std::shared_ptr<Account> account_ = std::make_shared<Account>("daily-journal@example.invalid");
	};
	auto hero = std::make_shared<DailyPlayer>();
	hero->player_specials = std::make_shared<player_special_data>();
	hero->set_level(10);
	hero->in_room = viewer->in_room;
	hero->desc = &descriptor;
	descriptor.character = hero;
	zone_table.back().under_construction = false;
	constexpr int id = 935052;
	auto& daily = MUD::daily_quests();
	ASSERT_TRUE(daily.try_emplace(id, "Переправа", 20).second);
	EXPECT_TRUE(journal::Apply(hero.get(), "stage 935052 1 Купец"));
	EXPECT_FALSE(journal::Apply(hero.get(), "daily 0"));
	EXPECT_FALSE(journal::Apply(hero.get(), "daily нет"));
	EXPECT_FALSE(journal::Apply(hero.get(), "daily 935052 лишнее"));
	EXPECT_FALSE(journal::Apply(hero.get(), "daily 935053"));
	EXPECT_FALSE(journal::Apply(viewer.get(), "daily 935052"));
	EXPECT_TRUE(journal::Apply(hero.get(), "daily 935052"));
	EXPECT_NE(Command("SEND", "QUEST_STATE").find("TITLE\2Переправа\1STATUS\2ACTIVE"), std::string::npos);
	Command("REPORT", "REWARD_EVENT");
	hero->dquest(id);
	const auto paid = currencies::GetHand(*hero, currencies::kCopperGrivnaId);
	EXPECT_GT(paid, 0);
	EXPECT_NE(descriptor.pending_output.find("QUEST_ID\2D935052"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("AMOUNT\2" + std::to_string(paid)), std::string::npos);
	const auto snapshot = Command("REPORT", "QUEST_STATE");
	EXPECT_NE(snapshot.find("TITLE\2Переправа\1STATUS\2COMPLETED"), std::string::npos);
	EXPECT_NE(snapshot.find("TITLE\2Купец\1STATUS\2ACTIVE"), std::string::npos);
	descriptor.pending_output.clear();
	hero->dquest(id);
	EXPECT_EQ(currencies::GetHand(*hero, currencies::kCopperGrivnaId), paid);
	EXPECT_EQ(descriptor.pending_output.find("REWARD_EVENT"), std::string::npos);
	EXPECT_FALSE(journal::Apply(hero.get(), "daily 935052"));
	journal::DailyPaid(hero.get(), 0, "Нет", 1);
	journal::DailyPaid(npc.get(), id, "Нет", 1);
	journal::DailyPaid(nullptr, id, "Нет", 1);
	EXPECT_TRUE(Tick().empty());
	daily.erase(id);
	hero->desc = nullptr;
	hero->in_room = kNowhere;
	descriptor.character = viewer;
}

TEST_F(MSDP_Journal, UnsubscribedAndMixedRewardsRespectCaps)
{
	ASSERT_TRUE(RunQuest("stage 12 1 Дозор"));
	EXPECT_TRUE(RunQuest("finish 12 1 1 0 0"));
	EXPECT_EQ(descriptor.msdp_event_id, 0u);
	Command("REPORT", "REWARD_EVENT");
	currencies::SetHand(*viewer, 0, MUD::Currency(0).GetMaxAmount());
	ASSERT_TRUE(RunQuest("stage 13 1 Разведка"));
	EXPECT_TRUE(RunQuest("finish 13 1 3 0 10"));
	EXPECT_NE(descriptor.pending_output.find("XP_GAINED\2" "3"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("CURRENCY"), std::string::npos);
	EXPECT_FALSE(RunQuest("finish 13 1 3 0 10"));
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
}

TEST_F(MSDP_Journal, InvalidStageCannotEraseTheCurrentObjective)
{
	ASSERT_TRUE(RunQuest("stage 12 2 Переправа"));
	ASSERT_TRUE(RunQuest("goal 12 2 1 0 2 1 1 Встречи"));
	const auto current = Command("REPORT", "QUEST_STATE");
	EXPECT_FALSE(RunQuest("stage 12 999999999999999999999 Следующий этап"));
	EXPECT_FALSE(RunQuest("goal 12 1 1 0 2 2 2 Встречи"));
	EXPECT_FALSE(RunQuest("daily 12"));
	EXPECT_FALSE(RunQuest("finish 12 2 0 0 20"));
	EXPECT_TRUE(Tick().empty());
	EXPECT_EQ(Command("SEND", "QUEST_STATE"), current);
}

TEST_F(MSDP_KillAwards, PartnersBothGetCredit)
{
	auto* partner = Ally();
	viewer->SetFeat(EFeat::kPartner);
	ASSERT_TRUE(CanUseFeat(viewer.get(), EFeat::kPartner));
	Command("REPORT", "KILL_EVENT");
	process_mobmax(npc.get(), partner);
	EXPECT_EQ(viewer->mobmax_get(4001), 1);
	EXPECT_EQ(partner->mobmax_get(4001), 1);
	EXPECT_NE(descriptor.pending_output.find("LAST_HIT\2" "0\1CREDITED\2" "1"), std::string::npos);
}

TEST_F(MSDP_KillAwards, LargeGroupReportsTheActualDraw)
{
	for (int i = 0; i < 12; ++i)
	{
		Ally();
	}
	Command("REPORT", "KILL_EVENT");
	process_mobmax(npc.get(), viewer.get());
	int count = viewer->mobmax_get(4001);
	EXPECT_NE(descriptor.pending_output.find("CREDITED\2" + std::to_string(count)), std::string::npos);
	for (const auto& ally : allies)
	{
		count += ally->mobmax_get(4001);
	}
	EXPECT_EQ(count, 2);
}

TEST_F(MSDP_KillAwards, DamageCompanionAndVictoryPayOnlyActualExperience)
{
	Command("REPORT", "REWARD_EVENT");
	auto before = viewer->get_exp();
	experience::gain_battle_exp(viewer.get(), npc.get(), 50);
	EXPECT_GT(viewer->get_exp(), before);
	EXPECT_NE(descriptor.pending_output.find("XP_GAINED\2" + std::to_string(viewer->get_exp() - before) + "\1"), std::string::npos);
	CharData pet;
	pet.SetNpcAttribute(true);
	pet.SetFlag(EMobFlag::kNpc);
	pet.player_specials = player_special_data::s_for_mobiles;
	pet.in_room = viewer->in_room;
	pet.set_master(viewer.get());
	AFF_FLAGS(&pet).set(EAffect::kCharmed);
	descriptor.pending_output.clear();
	before = viewer->get_exp();
	experience::gain_battle_exp(&pet, npc.get(), 50);
	EXPECT_GT(viewer->get_exp(), before);
	EXPECT_NE(descriptor.pending_output.find("XP_GAINED\2" + std::to_string(viewer->get_exp() - before) + "\1"), std::string::npos);
	Command("REPORT", "KILL_EVENT");
	process_mobmax(npc.get(), &pet);
	EXPECT_NE(descriptor.pending_output.find("PARTICIPATED\2" "1\1LAST_HIT\2" "0"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("CREDITED\2" "0"), std::string::npos);
	pet.set_master(nullptr);
	pet.in_room = kNowhere;
	descriptor.pending_output.clear();
	npc->Temporary.set(ECharExtraFlag::kGrpKillCount);
	before = viewer->get_exp();
	experience::perform_group_gain(viewer.get(), npc.get(), 1, 100);
	EXPECT_GT(viewer->get_exp(), before);
	EXPECT_NE(descriptor.pending_output.find("XP_GAINED\2" + std::to_string(viewer->get_exp() - before) + "\1"), std::string::npos);
}

TEST_F(MSDP_Kills, SplitReportsEachShareAndLeavesRemainderWithCollector)
{
	if (currencies::FindByTextIdNoCase(currencies::kGold).GetId() < 0)
	{
		currencies::CurrenciesLoader().Load(parser_wrapper::DataNode("cfg/economics/currencies.xml"));
	}
	auto* ally = Ally();
	DescriptorData other;
	other.character = allies.front();
	other.state = EConState::kPlaying;
	other.output = other.small_outbuf;
	other.bufspace = kSmallBufsize - 1;
	*other.output = '\0';
	other.keytable = kCodePageUTF8;
	ally->desc = &other;
	other.msdp_support(true);
	other.msdp_add_report_variable("REWARD_EVENT");
	Command("REPORT", "REWARD_EVENT");
	viewer->SetFlag(EPrf::kAutosplit);
	auto coin = TestObject();
	SetCoin(coin.get(), 17);
	coin->battle_shares = std::make_shared<msdp::BattleShares>(msdp::BattleParticipants(npc.get(), viewer.get()));
	PlaceObjToInventory(coin.get(), viewer.get());
	get_check_money(viewer.get(), coin.get(), nullptr);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 9);
	EXPECT_EQ(currencies::GetHand(*ally, currencies::kGold), 8);
	EXPECT_NE(descriptor.pending_output.find("AMOUNT\2" "9"), std::string::npos);
	EXPECT_NE(other.pending_output.find("AMOUNT\2" "8"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 1u);
	EXPECT_EQ(other.msdp_event_id, 1u);
	ally->desc = nullptr;
}

TEST_F(MSDP_Kills, ConstructAndBystanderDoNotLeakIdentity)
{
	Command("REPORT", "KILL_EVENT");
	viewer->SetEnemy(nullptr);
	CharData bystander;
	bystander.player_specials = std::make_shared<player_special_data>();
	bystander.in_room = viewer->in_room;
	msdp::NotifyKill(npc.get(), &bystander, {});
	EXPECT_TRUE(descriptor.pending_output.empty());
	bystander.in_room = kNowhere;
	npc->set_race(static_cast<ubyte>(ENpcRace::kConstruct));
	msdp::NotifyKill(npc.get(), viewer.get(), {});
	EXPECT_NE(descriptor.pending_output.find("KILL_EVENT"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("SPECIES_ID"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("Wolf"), std::string::npos);
}

TEST_F(MSDP_Kills, ReloadRefreshesLimitsWithoutGrantingAnotherKill)
{
	viewer->mobmax_load(viewer.get(), 4001, 31, 12);
	EXPECT_NE(Command("REPORT", "KILL_PROGRESS").find("KILLS\2" "30"), std::string::npos);
	const auto old_version = descriptor.kills.revision;
	npc->mob_specials.MaxFactor = 2;
	MobMax::init();
	EXPECT_NE(Flush().find("KILLS\2" "29\1LIMIT\2" + std::to_string(get_max_kills(12))), std::string::npos);
	EXPECT_GT(descriptor.kills.revision, old_version);
	EXPECT_EQ(viewer->mobmax_get(4001), 31);
	EXPECT_TRUE(Flush().empty());
}

TEST_F(MSDP_KillAwards, DeathDropsCoinsWithFightUntilMixedWithOtherMoney)
{
	if (currencies::FindByTextIdNoCase(currencies::kGold).GetId() < 0)
	{
		currencies::CurrenciesLoader().Load(parser_wrapper::DataNode("cfg/economics/currencies.xml"));
	}
	auto seed = TestObject();
	ExtractObjFromWorld(seed.get());
	auto* room = world[viewer->in_room];
	room->script = std::make_shared<Script>();
	npc->script = std::make_shared<Script>();
	npc->SetFlag(EMobFlag::kCorpse);
	Command("REPORT", "REWARD_EVENT");
	currencies::SetHand(*npc, currencies::kGold, 37);
	const auto fight = viewer->GetFightId();
	raw_kill(npc.get(), viewer.get());
	ASSERT_TRUE(npc->purged());
	ASSERT_EQ(room->contents.size(), 1u);
	auto* pile = room->contents.front();
	ASSERT_TRUE(pile->battle_shares);
	ASSERT_EQ(pile->battle_shares->size(), 1u);
	EXPECT_EQ(pile->battle_shares->front().fight, fight);
	EXPECT_TRUE(descriptor.pending_output.empty());
	currencies::SetHand(*viewer, currencies::kGold, 5);
	PerformDropGold(viewer.get(), 5);
	ASSERT_EQ(room->contents.size(), 1u);
	pile = room->contents.front();
	EXPECT_FALSE(pile->battle_shares);
	EXPECT_EQ(pile->GetValue(ObjVal::EValueKey::kMoneyAmount), 42);
	ExtractObjFromWorld(pile);
	currencies::SetHand(*viewer, currencies::kGold, 2);
	PerformDropGold(viewer.get(), 2);
	ASSERT_EQ(room->contents.size(), 1u);
	EXPECT_FALSE(room->contents.front()->battle_shares);
	ExtractObjFromWorld(room->contents.front());
}

TEST_F(MSDP_Kills, NoProgressBeforeSelectingCharacter)
{
	descriptor.character.reset();
	msdp::UpdateKillProgress(&descriptor, true);
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_EQ(descriptor.kills.revision, 0u);
	descriptor.character = viewer;
	EXPECT_NE(Command("SEND", "KILL_PROGRESS").find("KILL_PROGRESS\2\5\6"), std::string::npos);
}

TEST_F(MSDP_Kills, PlayerAndTemporaryNpcDoNotCountAsPrototypeKills)
{
	Command("REPORT", "KILL_EVENT");
	process_mobmax(Ally(), viewer.get());
	npc->set_rnum(kNobody);
	process_mobmax(npc.get(), viewer.get());
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_EQ(viewer->mobmax_get(4001), 0);
}

TEST_F(MSDP_Kills, FinalBlowTextMatchesPersonalReport)
{
	Command("REPORT", "KILL_EVENT");
	Meter("итоги");
	process_mobmax(npc.get(), viewer.get());
	EXPECT_NE(std::string(descriptor.output).find("Участие: да, последний удар: да, зачёт: да"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("PARTICIPATED\2" "1\1LAST_HIT\2" "1\1CREDITED\2" "1"), std::string::npos);
}

TEST_F(MSDP_ZoneEvents, KillRewardDistinguishesOnePointFromSeveral) {
	zone_table.back().under_construction = true;
	IndexData index(4001);
	index.zone = -1;
	auto *saved = mob_index;
	CharData victim;
	victim.SetNpcAttribute(true);
	victim.SetFlag(EMobFlag::kNpc);
	victim.player_specials = player_special_data::s_for_mobiles;
	victim.in_room = viewer->in_room;
	mob_index = &index;
	victim.set_rnum(0);
	victim.SetFlag(ENpcFlag::kIgnoreRareKill);
	viewer->set_level(kLvlImmortal + 1);
	Command("REPORT", "REWARD_EVENT");
	victim.set_exp(1);
	experience::perform_group_gain(viewer.get(), &victim, 1, 100);
	EXPECT_NE(descriptor.pending_output.find("маленькую единичку"), std::string::npos);
	descriptor.pending_output.clear();
	victim.set_exp(50);
	experience::perform_group_gain(viewer.get(), &victim, 1, 100);
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2REWARD\1TEXT\2Ваш опыт повысился на "), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 2u);
	EXPECT_EQ(viewer->get_exp(), 0);
	victim.set_rnum(kNobody);
	victim.in_room = kNowhere;
	mob_index = saved;
}

TEST_F(MSDP_Events, ReconnectingRestoresSnapshotWithoutRetainingOldAddresses) {
	Command("REPORT", "ROOM_VIEW");
	ASSERT_FALSE(descriptor.msdp_view_ids.current_id(viewer.get(), viewer->in_room, npc.get()).empty());
	descriptor.pending_output.clear();
	descriptor.character.reset();
	descriptor.msdp_update_room_view();
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_TRUE(descriptor.msdp_view_ids.current_id(viewer.get(), viewer->in_room, npc.get()).empty());
	descriptor.character = viewer;
	descriptor.msdp_update_room_view();
	EXPECT_NE(descriptor.pending_output.find("ROOM_VIEW"), std::string::npos);

	// В пустой комнате новый номер моба не скроет пропуск снимка при возврате из меню.
	world[viewer->in_room]->people.remove(npc.get());
	descriptor.msdp_update_room_view();
	const auto revision = descriptor.msdp_room.revision;
	descriptor.pending_output.clear();
	descriptor.state = EConState::kMenu;
	descriptor.msdp_update_room_view();
	EXPECT_TRUE(descriptor.pending_output.empty());
	descriptor.state = EConState::kPlaying;
	descriptor.msdp_update_room_view();
	EXPECT_NE(descriptor.pending_output.find("ROOM_VIEW"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_room.revision, revision);
}

TEST_F(MSDP_Events, WrappedSpeechKeepsCategoryAndSelfEcho) {
	Command("REPORT", "GAME_EVENT");
	viewer->player_specials->saved.stringLength = 16;
	std::string words = "Один два три четыре пять шесть";
	do_say(npc.get(), words.data(), 0, 0);
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2SPEECH\1"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("\r\n"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find(words), std::string::npos);
	descriptor.pending_output.clear();
	do_say(viewer.get(), words.data(), 0, 0);
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2SPEECH\1TEXT\2Вы сказали"), std::string::npos);
	EXPECT_EQ(descriptor.bufptr, 0);
}

TEST_F(MSDP_Events, SensorMessagesRespectDetectionAndHolyLight) {
	Command("REPORT", "GAME_EVENT");
	auto arrive = [&]() {
		descriptor.pending_output.clear();
		act("Кто-то появился.", false, npc.get(), nullptr, nullptr, kToRoomSensors, "", msdp::Category::kRoom);
		return descriptor.pending_output;
	};
	EXPECT_TRUE(arrive().empty());
	AFF_FLAGS(viewer.get()).set(EAffect::kDetectLife);
	EXPECT_NE(arrive().find("Кто-то"), std::string::npos);
	viewer->SetFlag(EPrf::kHolylight);
	EXPECT_NE(arrive().find("CATEGORY\2ROOM\1TEXT\2Wolf"), std::string::npos);
}

TEST_F(MSDP_Events, RemoteTellsAndMissingMessagesDoNotLeakLocationOrConsumeNumbers) {
	Command("REPORT", "ROOM_VIEW");
	Command("REPORT", "GAME_EVENT");
	msdp::SendGame(nullptr, msdp::Category::kTell, "Нет адресата");
	msdp::SendGame(npc.get(), msdp::Category::kTell, "Нет связи");
	msdp::SendGame(viewer.get(), msdp::Category::kTell, nullptr);
	msdp::SendGame(viewer.get(), msdp::Category::kTell, "");
	EXPECT_EQ(descriptor.msdp_event_id, 0u);
	npc->in_room = kNowhere;
	msdp::SendGame(viewer.get(), msdp::Category::kTell, "\033[31mВесть\033[0m", npc.get());
	EXPECT_NE(descriptor.pending_output.find("TEXT\2Весть\4"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("ROOM_ID"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("SOURCE_ID"), std::string::npos);
	descriptor.pending_output.clear();
	msdp::SendGame(viewer.get(), msdp::Category::kTell, "Ответ", viewer.get());
	EXPECT_NE(descriptor.pending_output.find("SOURCE_ID\2" "0\4"), std::string::npos);
}

TEST_F(MSDP_Events, ShieldLinesReachOnlyTheirIntendedRecipient) {
	Command("REPORT", "COMBAT_EVENT");
	auto hit = [&](CharData *attacker, CharData *victim) {
		descriptor.pending_output.clear();
		EXPECT_TRUE(SendDamageMessages(attacker, victim, "Нападение.", "Защита.", "Искры.", kToNoBriefShields));
		return descriptor.pending_output;
	};
	EXPECT_NE(hit(viewer.get(), npc.get()).find("Нападение."), std::string::npos);
	EXPECT_NE(hit(npc.get(), viewer.get()).find("Защита."), std::string::npos);
	EXPECT_NE(hit(npc.get(), npc.get()).find("Искры."), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 3u);
	viewer->SetFlag(EPrf::kBriefShields);
	EXPECT_TRUE(hit(npc.get(), viewer.get()).empty());
	EXPECT_TRUE(hit(viewer.get(), npc.get()).empty());
	EXPECT_TRUE(hit(npc.get(), npc.get()).empty());
	EXPECT_FALSE(SendDamageMessages(npc.get(), viewer.get(), "", "", "", 0));
	EXPECT_TRUE(SendDamageMessages(npc.get(), viewer.get(), "", "Защита.", "", kToNoBriefShields));
	EXPECT_TRUE(SendDamageMessages(npc.get(), npc.get(), "", "", "Искры.", kToNoBriefShields));
	EXPECT_TRUE(descriptor.pending_output.empty());
	EXPECT_TRUE(SendDamageMessages(viewer.get(), viewer.get(), "Поглощение.", "", "", 0));
	EXPECT_NE(descriptor.pending_output.find("Поглощение."), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 4u);
}

TEST_F(MSDP_Events, SkillHitsWithAndWithoutAWeaponProduceCombatEvents) {
	skills::SkillMessagesLoader().Reload(parser_wrapper::DataNode(std::string(BYLINS_SOURCE_ROOT) + "/lib.template/cfg/messages/ru/skill_msg.xml"));
	Command("REPORT", "COMBAT_EVENT");
	ObjData blade{CObjectPrototype(4001)};
	blade.set_PName(grammar::ECase::kAcc, "кинжал");
	npc->set_pad(grammar::ECase::kGen, "волка");
	npc->set_pad(grammar::ECase::kAcc, "волка");
	blade.set_worn_by(viewer.get());
	GET_EQ(viewer.get(), EEquipPos::kWield) = &blade;
	EXPECT_TRUE(SendSkillMessages(5, viewer.get(), npc.get(), ESkill::kBackstab));
	GET_EQ(viewer.get(), EEquipPos::kWield) = nullptr;
	blade.set_worn_by(nullptr);
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2COMBAT"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("волка"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("$o"), std::string::npos);
	descriptor.pending_output.clear();
	EXPECT_TRUE(SendSkillMessages(5, viewer.get(), npc.get(), ESkill::kKick));
	EXPECT_NE(descriptor.pending_output.find("CATEGORY\2COMBAT"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("пнули волка"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("{intensity}"), std::string::npos);
	EXPECT_EQ(descriptor.msdp_event_id, 2u);
}

TEST(TradeView, NumberSelectsOnlyTheDisplayedPrimaryCopy) {
	msdp::TradeSnapshot list;
	list.quotes = {{10, 1234, 7, 100, false}, {11, 1235, 7, 250, true}};
	ASSERT_TRUE(list.find("7"));
	EXPECT_EQ(list.find("7")->key, 11u);
	ASSERT_TRUE(list.find("@1234"));
	EXPECT_EQ(list.find("@1234")->price, 100);
	list.quotes.pop_back();
	EXPECT_FALSE(list.find("7"));
	EXPECT_TRUE(list.find("@1234"));
}

TEST(TradeView, InvalidTokenNeverFallsBackToNumber) {
	msdp::TradeSnapshot list;
	list.quotes = {{10, 1234, 7, 100, true}};
	for (const auto *arg : {"", "@", "@0", "@7", "1234", "@01234", "@1234x", "@-1",
						   "7.1", "7@", "7 1", "@18446744073709551616"}) {
		EXPECT_FALSE(list.find(arg)) << arg;
	}
}

TEST_F(RoomView, TradeRequiresSameBuyerKeeperCurrencyAndSubscription) {
	descriptor.msdp_support(true);
	descriptor.msdp_add_report_variable("TRADE_VIEW");
	auto &shop = descriptor.msdp_trade.shop;
	shop = {viewer, npc, "kGlory", {{20, 100, 1, 55, true}}};
	descriptor.msdp_trade.bazaar = {viewer, {}, "kKuna", {{30, 101, 1, 75, true}}};
	EXPECT_TRUE(msdp::FindQuote(viewer.get(), msdp::Market::kShop, npc.get(), "kGlory", "@100"));
	EXPECT_FALSE(msdp::FindQuote(viewer.get(), msdp::Market::kShop, npc.get(), "kKuna", "1"));
	EXPECT_FALSE(msdp::FindQuote(viewer.get(), msdp::Market::kShop, viewer.get(), "kGlory", "@100"));
	EXPECT_FALSE(msdp::FindQuote(viewer.get(), msdp::Market::kBazaar, nullptr, "kKuna", "@100"));
	descriptor.msdp_trade.auction = {viewer, {}, "kKuna", {{40, 102, 0, 96, true}}};
	EXPECT_TRUE(msdp::FindQuote(viewer.get(), msdp::Market::kAuction, nullptr, "kKuna", "0"));
	EXPECT_FALSE(msdp::FindQuote(viewer.get(), msdp::Market::kAuction, nullptr, "kKuna", "@101"));
	shop.buyer = npc;
	EXPECT_FALSE(msdp::FindQuote(viewer.get(), msdp::Market::kShop, npc.get(), "kGlory", "1"));
	shop.buyer = viewer;
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, viewer.get());
	EXPECT_FALSE(msdp::FindQuote(viewer.get(), msdp::Market::kShop, npc.get(), "kGlory", "1"));
	EXPECT_TRUE(msdp::FindQuote(viewer.get(), msdp::Market::kBazaar, nullptr, "kKuna", "@101"));
	descriptor.msdp_remove_report_variable("TRADE_VIEW");
	descriptor.msdp_add_report_variable("TRADE_VIEW");
	EXPECT_FALSE(msdp::FindQuote(viewer.get(), msdp::Market::kBazaar, nullptr, "kKuna", "1"));
}

TEST_F(RoomView, LoginAndNowhereAreSafe) {
	descriptor.state = EConState::kGetName;
	EXPECT_TRUE(Snapshot().empty());
	descriptor.state = EConState::kPlaying;
	viewer->in_room = kNowhere;
	EXPECT_NE(Snapshot().find("VISIBLE\2" "0"), std::string::npos);
}

TEST_F(RoomView, DescriptionContainsNoColorOrProtocolMarkers) {
	viewer->SetFlag(EPrf::kBrief);
	const auto view = Snapshot();
	EXPECT_NE(view.find("DESCRIPTION\2Forest path"), std::string::npos);
	EXPECT_EQ(view.find("&G"), std::string::npos);
}

TEST_F(RoomView, OnlyVisibleOpponentsAreLinked) {
	npc->SetEnemy(viewer.get());
	viewer->SetEnemy(npc.get());
	const auto visible = Snapshot();
	EXPECT_NE(visible.find("Wolf"), std::string::npos);
	EXPECT_NE(visible.find("SELF_TARGET_ID\2" "1"), std::string::npos);
	EXPECT_NE(visible.find("\1TARGET_ID\2" "0"), std::string::npos);
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	const auto hidden = Snapshot();
	EXPECT_EQ(hidden.find("Wolf"), std::string::npos);
	EXPECT_EQ(hidden.find("SELF_TARGET_ID\2" "1"), std::string::npos);
	EXPECT_NE(hidden.find("CHARACTERS\2\5\6"), std::string::npos);
}

TEST_F(RoomView, SameNameAndReorderingDoNotReassignVisibleIds) {
	viewer->SetEnemy(npc.get());
	EXPECT_NE(Snapshot().find("SELF_TARGET_ID\2" "1\1"), std::string::npos);
	auto other = std::make_shared<CharData>();
	other->SetNpcAttribute(true);
	other->player_specials = player_special_data::s_for_mobiles;
	other->SetFlag(EMobFlag::kNpc);
	other->set_name("Wolf");
	other->SetPosition(EPosition::kStand);
	other->in_room = viewer->in_room;
	auto &people = world[viewer->in_room]->people;
	people.push_front(other.get());
	const auto both = Snapshot();
	EXPECT_NE(both.find("SELF_TARGET_ID\2" "1\1"), std::string::npos);
	EXPECT_NE(both.find("\1ID\2" "2\1NAME\2Wolf"), std::string::npos);
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	EXPECT_NE(Snapshot().find("SELF_TARGET_ID\2\1"), std::string::npos);
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	EXPECT_NE(Snapshot().find("SELF_TARGET_ID\2" "3\1"), std::string::npos);
	people.remove(other.get());
	other->in_room = kNowhere;
}

TEST_F(RoomView, CombatEventsUseTheSameIdsAsTheRoom) {
	descriptor.msdp_support(true);
	descriptor.msdp_add_report_variable("ROOM_EVENT");
	EXPECT_NE(Snapshot().find("\1ID\2" "1\1NAME\2Wolf"), std::string::npos);
	npc->SetEnemy(viewer.get());
	EXPECT_NE(descriptor.pending_output.find("COMBAT_START"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("ACTOR_ID\2" "1\1"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("TARGET_ID\2" "0\1"), std::string::npos);
	descriptor.pending_output.clear();
	npc->SetEnemy(nullptr);
	EXPECT_NE(descriptor.pending_output.find("COMBAT_END"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("ACTOR_ID\2" "1\1"), std::string::npos);
}

TEST_F(RoomView, BlindnessReplacesEverythingWithEmptyFields) {
	AFF_FLAGS(viewer.get()).set(EAffect::kBlind);
	const auto blind = Snapshot();
	EXPECT_EQ(blind.find("Forest"), std::string::npos);
	EXPECT_EQ(blind.find("Wolf"), std::string::npos);
	EXPECT_NE(blind.find("VISIBLE\2" "0"), std::string::npos);
	EXPECT_NE(blind.find("OBJECTS\2\5\6"), std::string::npos);
	EXPECT_NE(blind.find("CHARACTERS\2\5\6"), std::string::npos);
}

TEST_F(RoomView, HealthUsesTheSameStepsAsTheOpponentReport) {
	viewer->SetEnemy(npc.get());
	npc->set_max_hit(100);
	for (const auto hp : {100, 99, 90, 87, 51, 20, 9, 0, -1}) {
		npc->set_hit(hp);
		const auto value = std::to_string(posi_value(hp, npc->get_real_max_hit()) * 10);
		std::stringstream opponent;
		msdp::StreamSender(opponent).send(msdp::OpponentHealthReporter::create(&descriptor));
		EXPECT_NE(opponent.str().find("OPPONENT_HEALTH\2" + value + "\xff"), std::string::npos);
		EXPECT_NE(Snapshot().find("HEALTH\2" + value + "\1"), std::string::npos);
	}
}

TEST_F(RoomView, FollowingIsNotMembershipAndOnlyGroupPetsHaveAnOwnerLink) {
	DescriptorData other;
	auto leader = std::make_shared<CharData>();
	leader->player_specials = std::make_shared<player_special_data>();
	leader->in_room = viewer->in_room;
	leader->desc = &other;
	leader->set_name("Leader");
	world[viewer->in_room]->people.push_back(leader.get());
	viewer->set_master(leader.get());
	npc->set_master(leader.get());
	npc->SetFlag(EMobFlag::kCompanion);
	AFF_FLAGS(leader.get()).set(EAffect::kGroup);
	EXPECT_EQ(Snapshot().find("GROUP\2LEADER"), std::string::npos);
	EXPECT_EQ(Snapshot().find("OWNER_ID\2" "2"), std::string::npos);
	AFF_FLAGS(viewer.get()).set(EAffect::kGroup);
	EXPECT_NE(Snapshot().find("GROUP\2LEADER"), std::string::npos);
	EXPECT_NE(Snapshot().find("OWNER_ID\2" "2"), std::string::npos);
	AFF_FLAGS(leader.get()).set(EAffect::kInvisible);
	EXPECT_EQ(Snapshot().find("OWNER_ID\2" "2"), std::string::npos);
	npc->set_master(viewer.get());
	EXPECT_NE(Snapshot().find("OWNER_ID\2" "0"), std::string::npos);
	npc->set_master(nullptr);
	viewer->set_master(nullptr);
	world[viewer->in_room]->people.remove(leader.get());
	leader->in_room = kNowhere;
	leader->desc = nullptr;
}

TEST_F(RoomView, CombatStateDiscoveryAndHeartbeatWithoutRoomSubscription)
{
	descriptor.msdp_support(true);
	const std::string request = "\xff\xfa\x45\1LIST\2REPORTABLE_VARIABLES\xff\xf0";
	EXPECT_EQ(msdp::handle_conversation(&descriptor, request.data(), request.size()), request.size());
	EXPECT_NE(descriptor.pending_output.find("\2COMBAT_STATE\2"), std::string::npos);
	descriptor.msdp_add_report_variable("COMBAT_STATE");
	viewer->SetEnemy(npc.get());
	descriptor.pending_output.clear();
	AFF_FLAGS(viewer.get()).set(EAffect::kBlind);
	const auto& steps = MUD::heartbeat().steps();
	const auto step = std::find_if(steps.begin(), steps.end(), [](const Heartbeat::PulseStep& entry)
	{
		return entry.name() == "MSDP room view";
	});
	ASSERT_NE(step, steps.end());
	auto* saved = descriptor_list;
	descriptor_list = &descriptor;
	step->action()->perform(0, 0);
	descriptor_list = saved;
	EXPECT_NE(descriptor.pending_output.find("ACTIVE\2" "1\1TARGET_ID\2\4"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("ROOM_VIEW"), std::string::npos);
	AFF_FLAGS(viewer.get()).unset(EAffect::kBlind);
	GET_RACE(npc.get()) = ENpcRace::kConstruct;
	descriptor.pending_output.clear();
	msdp::report(&descriptor, "COMBAT_STATE");
	EXPECT_NE(descriptor.pending_output.find("ACTIVE\2" "1\1TARGET_ID\2\4"), std::string::npos);
}

TEST_F(RoomView, CombatSubscriptionKeepsEndAndImmediateRestart)
{
	descriptor.msdp_support(true);
	descriptor.msdp_add_report_variable("COMBAT_STATE");
	EXPECT_NE(descriptor.pending_output.find("FIGHT_ID\2\1ACTIVE\2" "0\1TARGET_ID\2\4"), std::string::npos);
	descriptor.pending_output.clear();
	viewer->SetEnemy(npc.get());
	const std::string active = "FIGHT_ID\2" "1\1ACTIVE\2" "1\1TARGET_ID\2" "1\4";
	EXPECT_NE(descriptor.pending_output.find(active), std::string::npos);
	EXPECT_NE(Snapshot().find("SELF_TARGET_ID\2" "1\1"), std::string::npos);
	descriptor.pending_output.clear();
	descriptor.msdp_update_combat();
	EXPECT_TRUE(descriptor.pending_output.empty());

	viewer->SetEnemy(nullptr);
	viewer->SetEnemy(npc.get());
	const auto ended = descriptor.pending_output.find("FIGHT_ID\2" "1\1ACTIVE\2" "0\1TARGET_ID\2\4");
	const auto restarted = descriptor.pending_output.find("FIGHT_ID\2" "2\1ACTIVE\2" "1\1TARGET_ID\2" "1\4");
	ASSERT_NE(restarted, std::string::npos);
	EXPECT_LT(ended, restarted);
	descriptor.msdp_remove_report_variable("COMBAT_STATE");
	descriptor.pending_output.clear();
	viewer->SetEnemy(nullptr);
	descriptor.msdp_update_combat();
	EXPECT_TRUE(descriptor.pending_output.empty());
	descriptor.msdp_add_report_variable("COMBAT_STATE");
	EXPECT_NE(descriptor.pending_output.find("FIGHT_ID\2" "2\1ACTIVE\2" "0\1TARGET_ID\2\4"), std::string::npos);
}

TEST_F(RoomView, CombatVisibilityChangesWithoutChangingFight)
{
	descriptor.msdp_support(true);
	viewer->SetEnemy(npc.get());
	descriptor.msdp_add_report_variable("COMBAT_STATE");
	EXPECT_NE(descriptor.pending_output.find("TARGET_ID\2" "1\4"), std::string::npos);
	descriptor.pending_output.clear();
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	descriptor.msdp_update_combat();
	const std::string hidden = "FIGHT_ID\2" "1\1ACTIVE\2" "1\1TARGET_ID\2\4";
	EXPECT_NE(descriptor.pending_output.find(hidden), std::string::npos);
	EXPECT_NE(Snapshot().find("SELF_TARGET_ID\2\1"), std::string::npos);
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	descriptor.pending_output.clear();
	descriptor.msdp_update_combat();
	EXPECT_NE(descriptor.pending_output.find("FIGHT_ID\2" "1\1ACTIVE\2" "1\1TARGET_ID\2" "2\4"), std::string::npos);
	EXPECT_NE(Snapshot().find("SELF_TARGET_ID\2" "2\1"), std::string::npos);
	descriptor.pending_output.clear();
	world[viewer->in_room]->people.remove(npc.get());
	descriptor.msdp_update_combat();
	EXPECT_NE(descriptor.pending_output.find(hidden), std::string::npos);
	descriptor.pending_output.clear();
	descriptor.state = EConState::kGetName;
	msdp::report(&descriptor, "COMBAT_STATE");
	EXPECT_TRUE(descriptor.pending_output.empty());
}

class MSDP_GroupStatus : public MSDP_Events
{
protected:
	void SetUp() override
	{
		MSDP_Events::SetUp();
		viewer->set_name("Leader");
		viewer->set_max_hit(100);
		viewer->set_hit(100);
		viewer->set_max_move(100);
		viewer->set_move(100);
		AFF_FLAGS(viewer.get()).set(EAffect::kGroup);
	}

	void TearDown() override
	{
		viewer->equipment[EEquipPos::kLight] = nullptr;
		npc->set_master(nullptr);
		viewer->set_master(nullptr);
		viewer->followers.clear();
		viewer->affected.clear();
		npc->affected.clear();
		MSDP_Events::TearDown();
	}

	std::string Update()
	{
		descriptor.pending_output.clear();
		descriptor.msdp_update_combat();
		return descriptor.pending_output;
	}

	std::string Text(CharData* member)
	{
		descriptor.bufptr = 0;
		descriptor.bufspace = kSmallBufsize - 1;
		*descriptor.output = '\0';
		group::print_one_line(viewer.get(), member, member == viewer.get(), 0);
		return utils::RemoveColors(std::string(descriptor.output));
	}
};

TEST_F(MSDP_GroupStatus, LegacyGroupMemberFieldsKeepTheirPositions)
{
	const auto packet = Command("REPORT", "GROUP");
	const std::string legacy = "\1GROUP\2\5\2\3\1NAME\2Leader\1HEALTH\2" "100\1MOVE\2" "100"
		"\1IS_HERE\2" "1\1MEM_TIME\2" "0\1AFFECTS\2\1ROLE\2leader\1POSITION\2";
	EXPECT_NE(packet.find(legacy), std::string::npos);
	EXPECT_EQ(Command("SEND", "GROUP"), packet);
}

TEST_F(MSDP_GroupStatus, EmptyArraysFormationAndSubscription)
{
	const auto first = Command("REPORT", "GROUP");
	EXPECT_NE(first.find("AFFECTS\2\1ROLE\2leader"), std::string::npos);
	EXPECT_NE(first.find("\1BUFFS\2\5\6\1DEBUFFS\2\5\6"), std::string::npos);
	EXPECT_NE(first.find("MOUNTED\2" "0\1SKIRMISHER\2" "0"), std::string::npos);
	EXPECT_EQ(first.find("CHARM_EXPIRING"), std::string::npos);
	EXPECT_TRUE(Update().empty());
	viewer->SetFlag(EPrf::kSkirmisher);
	const auto formed = Text(viewer.get());
	ASSERT_NE(formed.find("Да"), std::string::npos);
	EXPECT_NE(formed.find("Да"), formed.rfind("Да"));
	EXPECT_NE(Update().find("SKIRMISHER\2" "1"), std::string::npos);
	EXPECT_TRUE(Update().empty());
	EXPECT_NE(Command("SEND", "GROUP").find("SKIRMISHER\2" "1"), std::string::npos);
	EXPECT_TRUE(Command("UNREPORT", "GROUP").empty());
	viewer->UnsetFlag(EPrf::kSkirmisher);
	EXPECT_TRUE(Update().empty());
	EXPECT_NE(Command("REPORT", "GROUP").find("SKIRMISHER\2" "0"), std::string::npos);
}

TEST_F(MSDP_GroupStatus, DebuffsMatchTextAndClearWithoutExposingHiddenEffects)
{
	for (auto id : {EAffect::kHold, EAffect::kSleep, EAffect::kSilence, EAffect::kDeafness,
		EAffect::kBlind, EAffect::kCurse, EAffect::kStopFight})
	{
		AFF_FLAGS(viewer.get()).set(id);
	}
	const auto fever = std::make_shared<Affect<EApply>>();
	fever->affect_type = EAffect::kFever;
	fever->duration = 45678;
	fever->caster_id = 97531;
	viewer->affected.push_back(fever);
	const auto packet = Command("REPORT", "GROUP");
	EXPECT_NE(packet.find("DEBUFFS\2\5\2HOLD\2SLEEP\2SILENCE\2DEAFNESS\2BLIND\2CURSE\2FEVER\2PARALYSIS\6"),
		std::string::npos);
	EXPECT_EQ(packet.find("45678"), std::string::npos);
	EXPECT_EQ(packet.find("97531"), std::string::npos);
	EXPECT_NE(Text(viewer.get()).find("ХСМГБПЛЖ"), std::string::npos);
	AFF_FLAGS(viewer.get()).set(EAffect::kMagicStopFight);
	AFF_FLAGS(viewer.get()).unset(EAffect::kStopFight);
	EXPECT_TRUE(Update().empty());
	fever->battleflag.set(kAfFailed);
	EXPECT_NE(Update().find("\2CURSE\2PARALYSIS\6"), std::string::npos);
	for (auto id : {EAffect::kHold, EAffect::kSleep, EAffect::kSilence, EAffect::kDeafness,
		EAffect::kBlind, EAffect::kCurse, EAffect::kMagicStopFight})
	{
		AFF_FLAGS(viewer.get()).unset(id);
	}
	EXPECT_NE(Update().find("DEBUFFS\2\5\6"), std::string::npos);
	AFF_FLAGS(viewer.get()).set(EAffect::kSneak);
	EXPECT_TRUE(Update().empty());
}

TEST_F(MSDP_GroupStatus, BuffsKeepLetterOrderAndSanctuaryTakesPrecedence)
{
	for (auto id : {EAffect::kSanctuary, EAffect::kPrismaticAura, EAffect::kWaterBreath,
		EAffect::kInvisible, EAffect::kSingleLight, EAffect::kFly, EAffect::kHorse})
	{
		AFF_FLAGS(viewer.get()).set(id);
	}
	AFF_FLAGS(npc.get()).set(EAffect::kHorse);
	viewer->followers.push_back(npc.get());
	npc->set_master(viewer.get());
	const auto packet = Command("REPORT", "GROUP");
	EXPECT_NE(packet.find("AFFECTS\2ОДНСЛВ\1ROLE\2leader"), std::string::npos);
	EXPECT_NE(packet.find("\1BUFFS\2\5\2SANCTUARY\2WATER_BREATH\2INVISIBLE\2LIGHT\2FLY\6"),
		std::string::npos);
	EXPECT_NE(packet.find("MOUNTED\2" "1"), std::string::npos);
	EXPECT_EQ(packet.find("PRISMATIC_AURA"), std::string::npos);
	const auto riding = Text(viewer.get());
	EXPECT_NE(riding.find("ОДНСЛВ"), std::string::npos);
	EXPECT_NE(riding.find("Верхом"), std::string::npos);
	viewer->SetEnemy(npc.get());
	const auto fighting = Text(viewer.get());
	viewer->SetEnemy(nullptr);
	EXPECT_NE(fighting.find("Сражается"), std::string::npos);
	EXPECT_EQ(fighting.find("Верхом"), std::string::npos);
	AFF_FLAGS(viewer.get()).unset(EAffect::kSanctuary);
	const auto prismatic = Update();
	EXPECT_NE(prismatic.find("AFFECTS\2ПДНСЛВ\1ROLE\2leader"), std::string::npos);
	EXPECT_NE(prismatic.find("\1BUFFS\2\5\2PRISMATIC_AURA"), std::string::npos);
	viewer->followers.clear();
	npc->set_master(nullptr);
	EXPECT_NE(Update().find("MOUNTED\2" "0"), std::string::npos);
}

TEST_F(MSDP_GroupStatus, LightUsesSameSourcesAsTextAndDoesNotDiscloseFuel)
{
	auto lamp = std::make_shared<ObjData>(CObjectPrototype(6742));
	lamp->set_type(EObjType::kLightSource);
	lamp->SetValue(ObjVal::EValueKey::kBurnHours, 0);
	viewer->equipment[EEquipPos::kLight] = lamp.get();
	EXPECT_EQ(Command("REPORT", "GROUP").find("LIGHT"), std::string::npos);
	lamp->SetValue(ObjVal::EValueKey::kBurnHours, 7);
	const auto lit = Update();
	EXPECT_NE(lit.find("AFFECTS\2С\1ROLE\2leader"), std::string::npos);
	EXPECT_NE(lit.find("\1BUFFS\2\5\2LIGHT\6"), std::string::npos);
	lamp->SetValue(ObjVal::EValueKey::kBurnHours, -1);
	EXPECT_TRUE(Update().empty());
	AFF_FLAGS(viewer.get()).set(EAffect::kHolyLight);
	viewer->equipment[EEquipPos::kLight] = nullptr;
	EXPECT_TRUE(Update().empty());
	AFF_FLAGS(viewer.get()).unset(EAffect::kHolyLight);
	EXPECT_NE(Update().find("BUFFS\2\5\6"), std::string::npos);
}

TEST_F(MSDP_GroupStatus, CompanionCharmWarnsOnlyAtTheTextThreshold)
{
	viewer->followers.push_back(npc.get());
	npc->set_master(viewer.get());
	npc->SetFlag(EMobFlag::kCompanion);
	const auto bond = std::make_shared<Affect<EApply>>();
	bond->battleflag.set(kAfCharmBond);
	bond->duration = 2;
	npc->affected.push_back(bond);
	const auto initial = Command("REPORT", "GROUP");
	EXPECT_NE(initial.find("CHARM_EXPIRING\2" "0"), std::string::npos);
	EXPECT_EQ(Text(npc.get()).find("      Т "), std::string::npos);
	bond->duration = 1;
	const auto packet = Update();
	EXPECT_NE(packet.find("CHARM_EXPIRING\2" "1"), std::string::npos);
	EXPECT_NE(packet.find("AFFECTS\2Т\1ROLE\2npc"), std::string::npos);
	EXPECT_NE(Text(npc.get()).find("      Т "), std::string::npos);
	bond->duration = 0;
	EXPECT_TRUE(Update().empty());
	npc->affected.clear();
	EXPECT_NE(Update().find("CHARM_EXPIRING\2" "0"), std::string::npos);
	viewer->followers.clear();
	const auto dismissed = Update();
	EXPECT_NE(dismissed.find("Leader"), std::string::npos);
	EXPECT_EQ(dismissed.find("Wolf"), std::string::npos);
}

TEST_F(MSDP_GroupStatus, OtherMembersCompanionsRespectGroupDisplaySettings)
{
	auto ally = std::make_shared<CharData>();
	ally->player_specials = std::make_shared<player_special_data>();
	ally->in_room = viewer->in_room;
	ally->set_name("Ally");
	ally->set_master(viewer.get());
	AFF_FLAGS(ally.get()).set(EAffect::kGroup);
	viewer->followers.push_back(ally.get());
	npc->set_master(ally.get());
	ally->followers.push_back(npc.get());
	npc->SetFlag(EMobFlag::kCompanion);
	AFF_FLAGS(npc.get()).set(EAffect::kBlind);
	const auto first = Command("REPORT", "GROUP");
	EXPECT_NE(first.find("Ally"), std::string::npos);
	EXPECT_EQ(first.find("Wolf"), std::string::npos);
	EXPECT_EQ(first.find("BLIND"), std::string::npos);
	viewer->SetFlag(EPrf::kShowGroup);
	EXPECT_NE(Update().find("DEBUFFS\2\5\2BLIND\6"), std::string::npos);
	npc->SetFlag(EMobFlag::kClone);
	viewer->SetFlag(EPrf::kNoClones);
	const auto hidden = Update();
	EXPECT_NE(hidden.find("Ally"), std::string::npos);
	EXPECT_EQ(hidden.find("Wolf"), std::string::npos);
	npc->UnsetFlag(EMobFlag::kClone);
	viewer->UnsetFlag(EPrf::kNoClones);
	npc->UnsetFlag(EMobFlag::kCompanion);
	EXPECT_TRUE(Update().empty());
	ally->followers.clear();
	ally->set_master(nullptr);
	ally->in_room = kNowhere;
}

TEST_F(MSDP_GroupStatus, FollowerSeesOwnPetAndOnlyOptedInLeaderPets)
{
	auto leader = std::make_shared<CharData>();
	leader->player_specials = std::make_shared<player_special_data>();
	leader->in_room = viewer->in_room;
	leader->set_name("Master");
	AFF_FLAGS(leader.get()).set(EAffect::kGroup);
	viewer->set_master(leader.get());
	leader->followers.push_back(viewer.get());
	viewer->followers.push_back(npc.get());
	npc->set_master(viewer.get());
	npc->SetFlag(EMobFlag::kCompanion);
	EXPECT_NE(Command("REPORT", "GROUP").find("Wolf"), std::string::npos);
	viewer->followers.clear();
	npc->set_master(leader.get());
	leader->followers.push_back(npc.get());
	const auto hidden = Update();
	EXPECT_NE(hidden.find("Master"), std::string::npos);
	EXPECT_EQ(hidden.find("Wolf"), std::string::npos);
	viewer->SetFlag(EPrf::kShowGroup);
	EXPECT_NE(Update().find("Wolf"), std::string::npos);
	npc->UnsetFlag(EMobFlag::kCompanion);
	const auto dismissed = Update();
	EXPECT_NE(dismissed.find("Master"), std::string::npos);
	EXPECT_EQ(dismissed.find("Wolf"), std::string::npos);
	leader->followers.remove(npc.get());
	viewer->followers.push_back(npc.get());
	npc->set_master(viewer.get());
	EXPECT_TRUE(Update().empty());
	AFF_FLAGS(leader.get()).unset(EAffect::kGroup);
	const auto left = Update();
	EXPECT_NE(left.find("Leader"), std::string::npos);
	EXPECT_EQ(left.find("Master"), std::string::npos);
	leader->followers.clear();
	leader->in_room = kNowhere;
}

TEST_F(MSDP_GroupStatus, LeavingGroupHidesMemberAndCompanionEvenWhileFollowing)
{
	auto ally = std::make_shared<CharData>();
	ally->player_specials = std::make_shared<player_special_data>();
	ally->in_room = viewer->in_room;
	ally->set_name("Ally");
	ally->set_master(viewer.get());
	viewer->followers.push_back(ally.get());
	npc->set_master(ally.get());
	npc->SetFlag(EMobFlag::kCompanion);
	ally->followers.push_back(npc.get());
	AFF_FLAGS(npc.get()).set(EAffect::kCurse);
	viewer->SetFlag(EPrf::kShowGroup);
	const auto before = Command("REPORT", "GROUP");
	EXPECT_EQ(before.find("Ally"), std::string::npos);
	EXPECT_EQ(before.find("Wolf"), std::string::npos);
	AFF_FLAGS(ally.get()).set(EAffect::kGroup);
	const auto joined = Update();
	EXPECT_NE(joined.find("Ally"), std::string::npos);
	EXPECT_NE(joined.find("Wolf"), std::string::npos);
	EXPECT_NE(joined.find("DEBUFFS\2\5\2CURSE\6"), std::string::npos);
	viewer->UnsetFlag(EPrf::kShowGroup);
	const auto hidden = Update();
	EXPECT_NE(hidden.find("Ally"), std::string::npos);
	EXPECT_EQ(hidden.find("CURSE"), std::string::npos);
	viewer->SetFlag(EPrf::kShowGroup);
	EXPECT_EQ(Update(), joined);
	AFF_FLAGS(ally.get()).unset(EAffect::kGroup);
	EXPECT_EQ(Update(), before);
	EXPECT_TRUE(Update().empty());
	ally->followers.clear();
	ally->set_master(nullptr);
	ally->in_room = kNowhere;
}

TEST_F(MSDP_GroupStatus, LeaderStatusRequiresMembershipEvenWhenFollowingPersists)
{
	auto leader = std::make_shared<CharData>();
	leader->player_specials = std::make_shared<player_special_data>();
	leader->in_room = viewer->in_room;
	leader->set_name("Captain");
	leader->followers.push_back(viewer.get());
	viewer->set_master(leader.get());
	AFF_FLAGS(leader.get()).set(EAffect::kGroup);
	AFF_FLAGS(leader.get()).set(EAffect::kSilence);
	const auto joined = Command("REPORT", "GROUP");
	EXPECT_NE(joined.find("Captain"), std::string::npos);
	EXPECT_NE(joined.find("DEBUFFS\2\5\2SILENCE\6"), std::string::npos);
	AFF_FLAGS(leader.get()).unset(EAffect::kGroup);
	const auto left = Update();
	EXPECT_NE(left.find("NAME\2Leader"), std::string::npos);
	EXPECT_EQ(left.find("Captain"), std::string::npos);
	EXPECT_EQ(left.find("SILENCE"), std::string::npos);
	AFF_FLAGS(leader.get()).unset(EAffect::kSilence);
	EXPECT_TRUE(Update().empty());
	AFF_FLAGS(leader.get()).set(EAffect::kGroup);
	const auto back = Update();
	EXPECT_NE(back.find("Captain"), std::string::npos);
	EXPECT_EQ(back.find("SILENCE"), std::string::npos);
	leader->followers.clear();
	viewer->set_master(nullptr);
	leader->in_room = kNowhere;
}

TEST_F(RoomView, GroupLinksOnlyVisibleFightersAndClearsAfterDisband)
{
	const auto member = [&](const std::string& name)
	{
		const auto& packet = descriptor.pending_output;
		const auto start = packet.find("\3\1NAME\2" + name + "\1");
		if (start == std::string::npos)
		{
			ADD_FAILURE() << name;
			return std::string{};
		}
		return packet.substr(start, packet.find('\4', start) - start);
	};
	descriptor.msdp_support(true);
	descriptor.msdp_add_report_variable("GROUP");
	EXPECT_NE(descriptor.pending_output.find("GROUP\2\5\6"), std::string::npos);
	descriptor.pending_output.clear();
	auto ally = std::make_shared<CharData>();
	DescriptorData other;
	ally->player_specials = std::make_shared<player_special_data>();
	ally->desc = &other;
	ally->in_room = viewer->in_room;
	ally->SetPosition(EPosition::kFight);
	ally->set_name("Ally");
	viewer->set_name("Leader");
	auto twin = std::make_shared<CharData>();
	twin->SetNpcAttribute(true);
	twin->player_specials = player_special_data::s_for_mobiles;
	twin->SetFlag(EMobFlag::kNpc);
	twin->set_name("Wolf");
	twin->SetPosition(EPosition::kStand);
	twin->in_room = viewer->in_room;
	auto& people = world[viewer->in_room]->people;
	people.push_back(twin.get());
	people.push_back(ally.get());
	viewer->followers.push_back(ally.get());
	ally->set_master(viewer.get());
	AFF_FLAGS(viewer.get()).set(EAffect::kGroup);
	AFF_FLAGS(ally.get()).set(EAffect::kGroup);
	ally->SetEnemy(twin.get());
	const auto room = Snapshot();
	EXPECT_NE(room.find("ID\2" "2\1NAME\2Wolf"), std::string::npos);
	EXPECT_NE(room.find("ID\2" "3\1NAME\2Ally"), std::string::npos);
	descriptor.msdp_update_combat();
	EXPECT_NE(member("Leader").find("MEMBER_ID\2" "0\1TARGET_ID\2\1"), std::string::npos);
	EXPECT_NE(member("Ally").find("MEMBER_ID\2" "3\1TARGET_ID\2" "2\1"), std::string::npos);
	descriptor.pending_output.clear();
	ally->SetEnemy(npc.get());
	descriptor.msdp_update_combat();
	EXPECT_NE(member("Ally").find("MEMBER_ID\2" "3\1TARGET_ID\2" "1\1"), std::string::npos);
	const std::string no_target = "MEMBER_ID\2" "3\1TARGET_ID\2\1";
	const std::string no_member = "MEMBER_ID\2\1TARGET_ID\2\1";
	descriptor.pending_output.clear();
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	descriptor.msdp_update_combat();
	EXPECT_NE(member("Ally").find(no_target), std::string::npos);
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	descriptor.pending_output.clear();
	AFF_FLAGS(ally.get()).set(EAffect::kInvisible);
	descriptor.msdp_update_combat();
	EXPECT_NE(member("Ally").find(no_member), std::string::npos);
	AFF_FLAGS(ally.get()).unset(EAffect::kInvisible);
	descriptor.pending_output.clear();
	ally->SetPosition(EPosition::kSit);
	descriptor.msdp_update_combat();
	EXPECT_NE(member("Ally").find(no_target), std::string::npos);
	ally->SetPosition(EPosition::kFight);
	ally->SetEnemy(nullptr);
	descriptor.pending_output.clear();
	msdp::report(&descriptor, "GROUP");
	EXPECT_NE(member("Ally").find(no_target), std::string::npos);
	descriptor.pending_output.clear();
	people.remove(ally.get());
	descriptor.msdp_update_combat();
	EXPECT_NE(member("Ally").find(no_member), std::string::npos);
	descriptor.pending_output.clear();
	AFF_FLAGS(viewer.get()).unset(EAffect::kGroup);
	descriptor.msdp_update_combat();
	EXPECT_NE(descriptor.pending_output.find("GROUP\2\5\6"), std::string::npos);
	descriptor.msdp_remove_report_variable("GROUP");
	ally->desc = nullptr;
	ally->set_master(nullptr);
	viewer->followers.clear();
	people.remove(twin.get());
}

TEST_F(RoomView, LockStateIsVisibleWithoutPickLockAndDoesNotRevealHiddenDoors) {
	auto door = std::make_shared<ExitData>();
	world[viewer->in_room]->dir_option[EDirection::kEast] = door;
	door->to_room(viewer->in_room);
	door->exit_info.set(EExitFlag::kClosed);
	door->exit_info.set(EExitFlag::kLocked);
	EXPECT_NE(Snapshot().find("EXITS\2\3\1e\2LOCKED\4"), std::string::npos);
	door->exit_info.set(EExitFlag::kHidden);
	EXPECT_EQ(Snapshot().find("LOCKED"), std::string::npos);
}

TEST_F(RoomView, CharacterLevelsFollowVisiblePlayersAndNpcs) {
	auto player = std::make_shared<CharData>();
	player->player_specials = std::make_shared<player_special_data>();
	DescriptorData connection;
	connection.character = player;
	connection.state = EConState::kPlaying;
	player->desc = &connection;
	player->set_name("Traveler");
	player->SetPosition(EPosition::kStand);
	player->in_room = viewer->in_room;
	player->set_level(17);
	npc->set_level(7);
	npc->set_level_add(2);
	auto &people = world[viewer->in_room]->people;
	people.push_back(player.get());
	const auto view = Snapshot();
	EXPECT_NE(view.find("TYPE\2PLAYER\1LEVEL\2" "17\1"), std::string::npos);
	EXPECT_NE(view.find("TYPE\2NPC\1LEVEL\2" "9\1"), std::string::npos);
	player->set_level(18);
	EXPECT_NE(Snapshot().find("TYPE\2PLAYER\1LEVEL\2" "18\1"), std::string::npos);
	AFF_FLAGS(player.get()).set(EAffect::kInvisible);
	const auto hidden = Snapshot();
	EXPECT_EQ(hidden.find("LEVEL\2" "18\1"), std::string::npos);
	EXPECT_NE(hidden.find("TYPE\2NPC\1LEVEL\2" "9\1"), std::string::npos);
	people.remove(player.get());
	player->desc = nullptr;
	player->in_room = kNowhere;
}

TEST_F(RoomView, SameNameDoorsHaveDistinctCommandTargets) {
	auto &exits = world[viewer->in_room]->dir_option;
	for (const auto direction : {EDirection::kEast, EDirection::kWest}) {
		auto door = std::make_shared<ExitData>();
		door->to_room(viewer->in_room);
		door->exit_info.set(EExitFlag::kHasDoor);
		door->exit_info.set(EExitFlag::kClosed);
		door->set_keywords("старая дверь|старую дверь");
		exits[direction] = door;
	}
	auto &west = exits[EDirection::kWest];
	west->exit_info.set(EExitFlag::kLocked);
	const auto view = Snapshot();
	EXPECT_NE(view.find("EXITS\2\3\1e\2CLOSED\1w\2LOCKED\4"), std::string::npos);
	EXPECT_NE(view.find("DOORS\2\3\1e\2дверь\1w\2дверь\4"), std::string::npos);
	west->exit_info.unset(EExitFlag::kLocked);
	EXPECT_NE(Snapshot().find("DOORS\2\3\1e\2дверь\1w\2дверь\4"), std::string::npos);
	west->exit_info.unset(EExitFlag::kClosed);
	EXPECT_NE(Snapshot().find("DOORS\2\3\1e\2дверь\4"), std::string::npos);
}

TEST_F(RoomView, DoorTargetsRespectCaseVisibilityAndUnnamedDoors) {
	auto door = std::make_shared<ExitData>();
	world[viewer->in_room]->dir_option[EDirection::kNorth] = door;
	door->to_room(viewer->in_room);
	door->exit_info.set(EExitFlag::kClosed);
	EXPECT_NE(Snapshot().find("DOORS\2\3\4"), std::string::npos);
	door->exit_info.set(EExitFlag::kHasDoor);
	EXPECT_NE(Snapshot().find("DOORS\2\3\1n\2дверь\4"), std::string::npos);
	door->set_keywords("калитка|калитку");
	EXPECT_NE(Snapshot().find("DOORS\2\3\1n\2калитка\4"), std::string::npos);
	door->exit_info.set(EExitFlag::kHidden);
	EXPECT_EQ(Snapshot().find("калит"), std::string::npos);
	door->exit_info.unset(EExitFlag::kHidden);
	AFF_FLAGS(viewer.get()).set(EAffect::kBlind);
	EXPECT_NE(Snapshot().find("DOORS\2\3\4"), std::string::npos);
	EXPECT_EQ(Snapshot().find("калит"), std::string::npos);
}

TEST_F(RoomView, DoorNameUsesACommandWordOrLeavesTheNameEmpty) {
	auto door = std::make_shared<ExitData>();
	world[viewer->in_room]->dir_option[EDirection::kWest] = door;
	door->to_room(viewer->in_room);
	door->exit_info.set(EExitFlag::kHasDoor);
	door->exit_info.set(EExitFlag::kClosed);
	door->exit_info.set(EExitFlag::kLocked);
	door->set_keywords("старая дверь|старую дверь");
	EXPECT_NE(Snapshot().find("DOORS\2\3\1w\2дверь\4"), std::string::npos);
	door->set_keywords("123|калитку");
	EXPECT_NE(Snapshot().find("DOORS\2\3\1w\2калитку\4"), std::string::npos);
	door->set_keywords("123|!!!");
	const auto view = Snapshot();
	EXPECT_NE(view.find("EXITS\2\3\1w\2LOCKED\4"), std::string::npos);
	EXPECT_NE(view.find("DOORS\2\3\1w\2\4"), std::string::npos);
	EXPECT_EQ(view.find("!!!"), std::string::npos);
}

TEST_F(RoomView, PositionFollowsTheVisibleCharacter) {
	struct Example {
		EPosition position;
		const char *name;
	};
	const Example examples[] = {
		{EPosition::kDead, "DEAD"},
		{EPosition::kPerish, "MORTALLY_WOUNDED"},
		{EPosition::kIncap, "INCAPACITATED"},
		{EPosition::kStun, "STUNNED"},
		{EPosition::kSleep, "SLEEPING"},
		{EPosition::kRest, "RESTING"},
		{EPosition::kSit, "SITTING"},
		{EPosition::kFight, "FIGHTING"},
		{EPosition::kStand, "STANDING"}
	};
	for (const auto &example : examples) {
		npc->SetPosition(example.position);
		EXPECT_NE(Snapshot().find(std::string("\1POSITION\2") + example.name + "\1"), std::string::npos)
			<< example.name;
	}
}

TEST_F(RoomView, UpdatesReplaceLostCombatTargetsAndVisibleEffects) {
	descriptor.msdp_support(true);
	viewer->SetEnemy(npc.get());
	npc->SetEnemy(viewer.get());
	AFF_FLAGS(viewer.get()).set(EAffect::kDetectMagic);
	AFF_FLAGS(npc.get()).set(EAffect::kSanctuary);
	descriptor.msdp_add_report_variable("ROOM_VIEW");
	ASSERT_NE(descriptor.pending_output.find("SANCTUARY"), std::string::npos);
	ASSERT_NE(descriptor.pending_output.find("\1TARGET_ID\2" "0\1"), std::string::npos);
	descriptor.pending_output.clear();
	descriptor.msdp_update_room_view();
	EXPECT_TRUE(descriptor.pending_output.empty());

	AFF_FLAGS(npc.get()).unset(EAffect::kSanctuary);
	AFF_FLAGS(npc.get()).set(EAffect::kPrismaticAura);
	descriptor.msdp_update_room_view();
	EXPECT_EQ(descriptor.pending_output.find("SANCTUARY"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("PRISMATIC_AURA"), std::string::npos);
	descriptor.pending_output.clear();
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	descriptor.msdp_update_room_view();
	EXPECT_NE(descriptor.pending_output.find("SELF_TARGET_ID\2\1"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("CHARACTERS\2\5\6"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("PRISMATIC_AURA"), std::string::npos);
	EXPECT_EQ(descriptor.pending_output.find("Wolf"), std::string::npos);
}

TEST_F(RoomView, ConstructAppearsAsAnObjectAndCannotLeakCombatEvents) {
	GET_RACE(npc.get()) = ENpcRace::kConstruct;
	npc->set_name("каменный столб");
	npc->SetCharAliases("столб");
	descriptor.msdp_support(true);
	descriptor.msdp_add_report_variable("ROOM_EVENT");
	const auto view = Snapshot();
	EXPECT_NE(view.find("CHARACTERS\2\5\6"), std::string::npos);
	EXPECT_NE(view.find("TYPE\2ITEM\1NAME\2каменный столб"), std::string::npos);
	EXPECT_EQ(view.find("TYPE\2NPC"), std::string::npos);
	msdp::NotifyRoom(msdp::RoomEvent::kEnter, npc.get());
	msdp::NotifyRoom(msdp::RoomEvent::kCombatStart, viewer.get(), npc.get());
	EXPECT_TRUE(descriptor.pending_output.empty());
}

TEST_F(RoomView, EventsRequireVisibleParticipantsInTheSameRoom) {
	descriptor.msdp_support(true);
	descriptor.msdp_add_report_variable("ROOM_EVENT");
	world[viewer->in_room]->people.remove(npc.get());
	msdp::NotifyRoom(msdp::RoomEvent::kCombatEnd, viewer.get(), npc.get());
	EXPECT_TRUE(descriptor.pending_output.empty());
	world[viewer->in_room]->people.push_back(npc.get());
	viewer->SetPosition(EPosition::kSleep);
	msdp::NotifyRoom(msdp::RoomEvent::kEnter, npc.get());
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, npc.get());
	EXPECT_TRUE(descriptor.pending_output.empty());
	viewer->SetPosition(EPosition::kStand);
	msdp::NotifyRoom(msdp::RoomEvent::kEnter, npc.get());
	EXPECT_NE(descriptor.pending_output.find("TYPE\2ENTER"), std::string::npos);
}

TEST_F(RoomView, DoorEffectsRespectHiddenExitsAndDetectionStrength) {
	parser_wrapper::DataNode messages(std::string("cfg/messages/ru/room_affect_msg.xml"));
	room_affects::RoomAffectMessagesLoader().Reload(messages);
	auto door = std::make_shared<ExitData>();
	world[viewer->in_room]->dir_option[EDirection::kEast] = door;
	door->to_room(viewer->in_room);
	EXPECT_NE(Snapshot().find("EXITS\2\3\1e\2OPEN\4"), std::string::npos);
	door->exit_info.set(EExitFlag::kClosed);
	EXPECT_NE(Snapshot().find("EXITS\2\3\1e\2CLOSED\4"), std::string::npos);
	auto ward = std::make_shared<Affect<room_affects::ERoomApply>>();
	ward->affect_type = room_affects::ERoomAffect::kForbidden;
	ward->potency = 3;
	ward->caster_id = viewer->get_uid() + 1;
	door->affected.push_back(ward);
	EXPECT_NE(Snapshot().find("DOOR_AFFECTS\2\3\4"), std::string::npos);
	auto detection = std::make_shared<Affect<EApply>>();
	detection->affect_type = EAffect::kDetectMagic;
	detection->potency = 2;
	viewer->affected.push_back(detection);
	EXPECT_NE(Snapshot().find("DOOR_AFFECTS\2\3\4"), std::string::npos);
	detection->potency = 3;
	EXPECT_NE(Snapshot().find("магическая печать"), std::string::npos) << Snapshot();
	door->exit_info.set(EExitFlag::kHidden);
	EXPECT_EQ(Snapshot().find("магическая печать"), std::string::npos);
	EXPECT_EQ(Snapshot().find("CLOSED"), std::string::npos);
	viewer->affected.clear();
}

}  // namespace msdp_room_view_tests
