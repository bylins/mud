#include <gtest/gtest.h>

#include "engine/db/db.h"
#include "engine/db/world_characters.h"
#include "gameplay/fight/common.h"
#include "gameplay/fight/pk.h"
#include "gameplay/affects/room_affect_messages.h"
#include "utils/parser_wrapper.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/network/telnet.h"
#include "engine/network/msdp/msdp_senders.h"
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
		descriptor.output = descriptor.small_outbuf;
		descriptor.bufspace = kSmallBufsize - 1;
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

TEST(CombatIds, OnlyParticipantsCanReuseTheirTokensAndTimeStartsAfterCombat) {
	using namespace std::chrono_literals;
	const auto now = msdp::CombatIds::Time{};
	auto first = std::make_shared<CharData>();
	auto second = std::make_shared<CharData>();
	msdp::CombatIds mine, theirs;
	mine.start(first, second, now);
	theirs.start(second, first, now);
	const auto id = mine.id(first.get(), second.get(), now);
	ASSERT_FALSE(id.empty());
	EXPECT_NE(id, theirs.id(second.get(), first.get(), now));
	EXPECT_FALSE(mine.find(second.get(), id, now));
	EXPECT_FALSE(theirs.find(second.get(), id, now));
	EXPECT_EQ(second, mine.find(first.get(), id, now + 5min));
	mine.finish(second.get(), now + 5min);
	EXPECT_EQ(second, mine.find(first.get(), id, now + 5min + 59s));
	EXPECT_FALSE(mine.find(first.get(), id, now + 6min));
	mine.start(first, second, now + 6min);
	const auto next = mine.id(first.get(), second.get(), now + 6min);
	EXPECT_NE(id, next);
	mine.finish(second.get(), now + 6min);
	mine.start(first, second, now + 6min + 30s);
	EXPECT_EQ(second, mine.find(first.get(), next, now + 10min));
	second.reset();
	EXPECT_FALSE(mine.find(first.get(), next, now + 10min));
}

TEST(CombatIds, ShortNumbersStayLocalUntilAllPursuitsEnd) {
	using namespace std::chrono_literals;
	const auto now = msdp::CombatIds::Time{};
	auto viewer = std::make_shared<CharData>();
	auto first = std::make_shared<CharData>();
	auto second = std::make_shared<CharData>();
	auto third = std::make_shared<CharData>();
	msdp::CombatIds ids;
	ids.start(viewer, first, now);
	ids.start(viewer, second, now);
	ids.finish(first.get(), now);
	ids.start(viewer, third, now + 61s);
	EXPECT_FALSE(ids.find(viewer.get(), "1", now + 61s));
	EXPECT_EQ(ids.find(viewer.get(), "2", now + 61s), second);
	EXPECT_EQ(ids.find(viewer.get(), "3", now + 61s), third);
	ids.finish(second.get(), now + 61s);
	ids.finish(third.get(), now + 61s);
	ids.start(viewer, first, now + 122s);
	EXPECT_EQ(ids.number(viewer.get(), first.get(), now + 122s), "1");
	EXPECT_FALSE(ids.find(viewer.get(), "2", now + 122s));
}

TEST_F(RoomView, LastOpponentWithoutReportsNeverFallsBackToNamesOrAutomaticTargets) {
	using namespace std::chrono_literals;
	auto twin = std::make_shared<CharData>();
	twin->SetNpcAttribute(true);
	twin->player_specials = player_special_data::s_for_mobiles;
	twin->SetFlag(EMobFlag::kNpc);
	twin->set_name("Wolf");
	twin->SetPosition(EPosition::kFight);
	twin->in_room = viewer->in_room;
	auto &people = world[viewer->in_room]->people;
	people.push_front(twin.get());
	character_list.push_front(npc);
	character_list.push_front(twin);
	character_list.push_front(viewer);

	auto &ids = descriptor.msdp_combat_ids;
	EXPECT_EQ(FindVictim(viewer.get(), "@"), nullptr);
	viewer->SetEnemy(npc.get());
	npc->SetEnemy(viewer.get());
	const auto id = ids.id(viewer.get(), npc.get());
	EXPECT_FALSE(id.empty());
	EXPECT_EQ(ids.find(viewer.get(), id), ids.last(viewer.get()));
	EXPECT_EQ(FindVictim(viewer.get(), "@" + id), nullptr);
	twin->SetEnemy(viewer.get());
	EXPECT_EQ(FindVictim(viewer.get(), "@1"), npc.get());
	EXPECT_EQ(FindVictim(viewer.get(), "@2"), twin.get());
	EXPECT_EQ(FindVictim(viewer.get(), "@3"), nullptr);
	EXPECT_EQ(FindVictim(viewer.get(), "@01"), nullptr);
	EXPECT_EQ(FindVictim(viewer.get(), "@@"), nullptr);
	EXPECT_EQ(FindVictim(viewer.get(), "@"), npc.get());
	viewer->SetEnemy(twin.get(), false);
	EXPECT_EQ(FindVictim(viewer.get(), ""), twin.get());
	EXPECT_EQ(FindVictim(viewer.get(), "@2"), twin.get());
	EXPECT_EQ(FindVictim(viewer.get(), "@"), npc.get());
	EXPECT_EQ(ids.last(viewer.get(), msdp::CombatIds::Clock::now() + 2min), npc);
	npc->SetEnemy(nullptr);
	const auto now = msdp::CombatIds::Clock::now();
	EXPECT_EQ(ids.last(viewer.get(), now + 59s), npc);
	EXPECT_FALSE(ids.last(viewer.get(), now + 60s));
	EXPECT_FALSE(ids.find(viewer.get(), "1", now + 60s));
	EXPECT_EQ(ids.find(viewer.get(), "2", now + 60s), twin);
	EXPECT_FALSE(ids.last(twin.get()));
	npc->in_room = kNowhere;
	EXPECT_EQ(FindVictim(viewer.get(), "@"), nullptr);
	npc->in_room = viewer->in_room;
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	EXPECT_EQ(FindCombatTarget(viewer.get(), "@"), nullptr);
	EXPECT_EQ(FindCombatTarget(viewer.get(), "@1"), nullptr);
	EXPECT_TRUE(msdp::CombatNumber(viewer.get(), npc.get()).empty());
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	EXPECT_EQ(FindCombatTarget(viewer.get(), "@"), npc.get());
	character_list.remove(npc);
	EXPECT_EQ(FindVictim(viewer.get(), "@"), nullptr);
	viewer->SetEnemy(nullptr);
	viewer->SetEnemy(twin.get());
	EXPECT_EQ(FindVictim(viewer.get(), "@"), twin.get());
	viewer->SetEnemy(nullptr);
	twin->SetEnemy(nullptr);
	people.remove(twin.get());
	character_list.remove(twin);
	character_list.remove(viewer);
}

TEST_F(RoomView, CombatTokenRequiresTheExactVisibleOpponentInThisRoom) {
	character_list.push_front(npc);
	descriptor.msdp_support(true);
	descriptor.msdp_add_report_variable("ROOM_EVENT");
	viewer->SetEnemy(npc.get());
	const auto id = descriptor.msdp_combat_ids.id(viewer.get(), npc.get());
	EXPECT_FALSE(id.empty());
	EXPECT_NE(descriptor.pending_output.find("COMBAT_ID\2" + id + "\1"), std::string::npos);
	EXPECT_NE(Snapshot().find("COMBAT_ID\2" + id + "\1"), std::string::npos);
	const auto arg = "@" + id;
	EXPECT_EQ(FindVictim(viewer.get(), arg), npc.get());
	EXPECT_EQ(FindVictim(viewer.get(), ""), npc.get());
	EXPECT_EQ(FindVictim(viewer.get(), "@"), npc.get());
	for (const auto &bad : {"@0", "@-1", "@0000", "@9999999999999999999999"}) {
		EXPECT_EQ(FindVictim(viewer.get(), bad), nullptr);
	}
	EXPECT_EQ(FindVictim(viewer.get(), arg + "x"), nullptr);
	viewer->SetEnemy(nullptr);
	descriptor.msdp_view_ids.reset();
	EXPECT_EQ(FindCombatTarget(viewer.get(), arg), npc.get());
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	EXPECT_EQ(FindVictim(viewer.get(), arg), nullptr);
	EXPECT_EQ(Snapshot().find("COMBAT_ID"), std::string::npos);
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	npc->in_room = kNowhere;
	EXPECT_EQ(FindVictim(viewer.get(), arg), nullptr);
	npc->in_room = viewer->in_room;
	EXPECT_EQ(FindVictim(viewer.get(), arg), npc.get());
	character_list.remove(npc);
	EXPECT_EQ(FindVictim(viewer.get(), arg), nullptr);
}

TEST_F(RoomView, PvPConfirmationRequiresTheSameOpponentAndOwner) {
	auto player = std::make_shared<CharData>();
	DescriptorData other;
	other.character = player;
	other.state = EConState::kPlaying;
	other.keytable = kCodePageUTF8;
	other.output = other.small_outbuf;
	other.bufspace = kSmallBufsize - 1;
	player->player_specials = std::make_shared<player_special_data>();
	player->desc = &other;
	player->in_room = viewer->in_room;
	player->set_name("Opponent");
	player->SetPosition(EPosition::kStand);
	world[viewer->in_room]->people.push_back(player.get());
	character_list.push_front(player);
	character_list.push_front(viewer);
	descriptor.msdp_support(true);
	other.msdp_support(true);
	descriptor.msdp_add_report_variable("ROOM_EVENT");
	other.msdp_add_report_variable("ROOM_EVENT");
	viewer->SetEnemy(player.get());
	viewer->SetEnemy(nullptr);
	const auto mine = "@" + descriptor.msdp_combat_ids.id(viewer.get(), player.get());
	const auto theirs = "@" + other.msdp_combat_ids.id(player.get(), viewer.get());
	EXPECT_NE(mine, "@");
	EXPECT_NE(theirs, "@");
	EXPECT_NE(mine, theirs);
	EXPECT_TRUE(check_pkill(viewer.get(), player.get(), "@"));
	EXPECT_TRUE(check_pkill(viewer.get(), player.get(), "@1"));
	EXPECT_FALSE(check_pkill(viewer.get(), player.get(), "@2"));
	EXPECT_TRUE(check_pkill(viewer.get(), player.get(), mine));
	EXPECT_TRUE(check_pkill(viewer.get(), player.get(), mine.c_str()));
	EXPECT_FALSE(check_pkill(viewer.get(), player.get(), theirs));
	EXPECT_EQ(FindVictim(viewer.get(), theirs), nullptr);
	EXPECT_EQ(FindVictim(player.get(), mine), nullptr);
	EXPECT_EQ(FindVictim(viewer.get(), mine), player.get());
	descriptor.msdp_remove_report_variable("ROOM_EVENT");
	EXPECT_EQ(FindVictim(viewer.get(), mine), nullptr);
	world[viewer->in_room]->people.remove(player.get());
	character_list.remove(viewer);
	character_list.remove(player);
	player->desc = nullptr;
	player->in_room = kNowhere;
}

TEST_F(RoomView, ReverseAttackKeepsTokenAndDisconnectClearsIt) {
	using namespace std::chrono_literals;
	character_list.push_front(viewer);
	character_list.push_front(npc);
	descriptor.msdp_support(true);
	descriptor.msdp_add_report_variable("ROOM_VIEW");
	npc->SetEnemy(viewer.get());
	const auto id = descriptor.msdp_combat_ids.id(viewer.get(), npc.get());
	EXPECT_FALSE(id.empty());
	viewer->SetEnemy(npc.get());
	npc->SetEnemy(nullptr);
	const auto later = msdp::CombatIds::Clock::now() + 2min;
	EXPECT_TRUE(descriptor.msdp_combat_ids.find(viewer.get(), id, later));
	viewer->SetEnemy(nullptr);
	EXPECT_FALSE(descriptor.msdp_combat_ids.find(viewer.get(), id, later));
	EXPECT_EQ(FindVictim(viewer.get(), "@" + id), npc.get());
	descriptor.msdp_support(false);
	EXPECT_EQ(FindVictim(viewer.get(), "@" + id), nullptr);
	EXPECT_EQ(FindVictim(viewer.get(), "@1"), npc.get());
	EXPECT_EQ(FindVictim(viewer.get(), "@"), npc.get());
	character_list.remove(npc);
	character_list.remove(viewer);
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
