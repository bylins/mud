#include <gtest/gtest.h>

#include "engine/db/db.h"
#include "gameplay/affects/room_affect_messages.h"
#include "utils/parser_wrapper.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/network/telnet.h"
#include "engine/network/msdp/msdp.h"
#include "engine/core/heartbeat.h"
#include <algorithm>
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

TEST_F(RoomView, GroupLinksOnlyVisibleFightersAndClearsAfterDisband)
{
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
	EXPECT_NE(descriptor.pending_output.find("MEMBER_ID\2" "0\1TARGET_ID\2\1NAME\2Leader"), std::string::npos);
	EXPECT_NE(descriptor.pending_output.find("MEMBER_ID\2" "3\1TARGET_ID\2" "2\1NAME\2Ally"), std::string::npos);
	descriptor.pending_output.clear();
	ally->SetEnemy(npc.get());
	descriptor.msdp_update_combat();
	EXPECT_NE(descriptor.pending_output.find("MEMBER_ID\2" "3\1TARGET_ID\2" "1\1NAME\2Ally"), std::string::npos);
	const std::string no_target = "MEMBER_ID\2" "3\1TARGET_ID\2\1NAME\2Ally";
	const std::string no_member = "MEMBER_ID\2\1TARGET_ID\2\1NAME\2Ally";
	descriptor.pending_output.clear();
	AFF_FLAGS(npc.get()).set(EAffect::kInvisible);
	descriptor.msdp_update_combat();
	EXPECT_NE(descriptor.pending_output.find(no_target), std::string::npos);
	AFF_FLAGS(npc.get()).unset(EAffect::kInvisible);
	descriptor.pending_output.clear();
	AFF_FLAGS(ally.get()).set(EAffect::kInvisible);
	descriptor.msdp_update_combat();
	EXPECT_NE(descriptor.pending_output.find(no_member), std::string::npos);
	AFF_FLAGS(ally.get()).unset(EAffect::kInvisible);
	descriptor.pending_output.clear();
	ally->SetPosition(EPosition::kSit);
	descriptor.msdp_update_combat();
	EXPECT_NE(descriptor.pending_output.find(no_target), std::string::npos);
	ally->SetPosition(EPosition::kFight);
	ally->SetEnemy(nullptr);
	descriptor.pending_output.clear();
	msdp::report(&descriptor, "GROUP");
	EXPECT_NE(descriptor.pending_output.find(no_target), std::string::npos);
	descriptor.pending_output.clear();
	people.remove(ally.get());
	descriptor.msdp_update_combat();
	EXPECT_NE(descriptor.pending_output.find(no_member), std::string::npos);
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
