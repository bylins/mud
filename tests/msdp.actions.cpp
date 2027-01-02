#include <gtest/gtest.h>

#include "engine/core/obj_handler.h"
#include "engine/db/db.h"
#include "engine/db/global_objects.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/world_characters.h"
#include "engine/db/world_objects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/entities/zone.h"
#include "engine/network/descriptor_data.h"
#include "engine/network/msdp/msdp.h"
#include "engine/network/msdp/msdp_services.h"
#include "engine/network/msdp/msdp_actions.h"
#include "engine/network/msdp/msdp_constants.h"
#include "engine/network/msdp/msdp_notifications.h"
#include "engine/network/msdp/msdp_parser.h"
#include "engine/network/telnet.h"
#include "engine/ui/cmd/do_cast.h"
#include "gameplay/ai/spec_procs.h"
#include "gameplay/ai/special_messages.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/economics/shops_implementation.h"
#include "gameplay/fight/fight.h"
#include "gameplay/fight/fight_constants.h"
#include "gameplay/magic/spells_info.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/skills/skills.h"
#include "utils/parser_wrapper.h"

#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <utility>

void process_player_attack(CharData* ch, int min_init);

namespace msdp_action_tests {
class MSDP_Actions : public ::testing::Test
{
 protected:
	DescriptorData desc;
	CharData::shared_ptr viewer = std::make_shared<CharData>();
	CharData::shared_ptr first = std::make_shared<CharData>();
	CharData::shared_ptr second = std::make_shared<CharData>();
	const std::size_t old_size = world.size();
	const RoomRnum old_top = top_of_world;
	RoomRnum room = kNowhere;
	std::chrono::steady_clock::time_point now{};

	static constexpr auto cure = ESpell::kCureLight;
	static void SetUpTestSuite()
	{
		using parser_wrapper::DataNode;
		const std::string root = std::string(BYLINS_SOURCE_ROOT) + "/lib.template/cfg/messages/ru/";
		MUD::SpellMessages().Reload(DataNode(root + "spell_msg.xml").Children());
		MUD::SkillMessages().Reload(DataNode(root + "skill_msg.xml").Children());
		MUD::FeatMessages().Reload(DataNode(root + "feat_msg.xml").Children());
		MUD::Spells().Reload(DataNode(std::string("cfg/spells.xml")).Children("spell"));
		MUD::Skills().Reload(DataNode(std::string("cfg/skills.xml")).Children("skill"));
		MUD::Feats().Reload(DataNode(std::string("cfg/feats.xml")).Children("feat"));
		MUD::Classes().Reload(DataNode(std::string("cfg/classes/pc_classes.xml")).Children("class"));
		ASSERT_TRUE(MUD::Classes().IsValid(ECharClass::kSorcerer));
		ASSERT_TRUE(MUD::Spells().IsValid(cure));
	}

	static void TearDownTestSuite()
	{
		parser_wrapper::DataNode data(std::string("cfg/classes/pc_classes.xml"));
		MUD::Classes().Reload(data.Children("empty"));
		MUD::Spells().Reload(data.Children("empty"));
		MUD::Skills().Reload(data.Children("empty"));
		MUD::Feats().Reload(data.Children("empty"));
		MUD::SpellMessages().Reload(data.Children("empty"));
		MUD::SkillMessages().Reload(data.Children("empty"));
		MUD::FeatMessages().Reload(data.Children("empty"));
	}

	void SetUp() override
	{
		if (world.empty())
		{
			world.push_back(new RoomData());
		}
		auto* place = new RoomData();
		place->sector_type = ESector::kCity;
		place->light = 1;
		place->zone_rn = static_cast<ZoneRnum>(zone_table.size());
		zone_table.emplace_back();
		world.push_back(place);
		room = top_of_world = static_cast<RoomRnum>(world.size() - 1);
		desc.state = EConState::kPlaying;
		desc.keytable = kCodePageUTF8;
		desc.character = viewer;
		viewer->desc = &desc;
		viewer->SetNpcAttribute(false);
		viewer->player_specials = std::make_shared<player_special_data>();
		viewer->SetPosition(EPosition::kStand);
		viewer->in_room = room;
		viewer->set_name("Миролад");
		viewer->SetCharAliases("Миролад");
		for (const auto& mob : {first, second})
		{
			mob->SetNpcAttribute(true);
			mob->player_specials = player_special_data::s_for_mobiles;
			mob->SetFlag(EMobFlag::kNpc);
			mob->set_name("волк");
			mob->SetCharAliases("волк");
			mob->SetPosition(EPosition::kStand);
			mob->in_room = room;
			character_list.push_front(mob);
		}
		place->people = {viewer.get(), first.get(), second.get()};
		desc.output = desc.small_outbuf;
		desc.bufspace = kSmallBufsize - 1;
		desc.bufptr = 0;
		*desc.output = '\0';
		desc.msdp_support(true);
		desc.msdp_view_ids.observe(viewer.get(), room);
		viewer->set_class(ECharClass::kSorcerer);
		viewer->set_level(30);
		viewer->set_wis(22);
		viewer->set_int(22);
		GET_SPELL_TYPE(viewer.get(), cure) = ESpellType::kKnow;
		GET_SPELL_MEM(viewer.get(), cure) = 1;
	}

	void TearDown() override
	{
		iosystem::flush_queues(&desc);
		viewer->SetEnemy(nullptr);
		viewer->desc = nullptr;
		viewer->in_room = kNowhere;
		world[room]->people.clear();
		for (const auto& mob : {first, second})
		{
			mob->in_room = kNowhere;
			character_list.remove(mob);
		}
		character_list.purge();
		while (world.size() > old_size)
		{
			delete world.back();
			world.pop_back();
		}
		zone_table.pop_back();
		top_of_world = old_top;
	}

	std::string Send(const std::string& fields)
	{
		std::string packet{char(IAC), char(SB), msdp::constants::TELOPT_MSDP, msdp::MSDP_VAR};
		packet += "ACTION_REQUEST\2\3" + fields + "\4" + char(IAC) + char(SE);
		EXPECT_EQ(msdp::handle_conversation(&desc, packet.data(), packet.size()), packet.size());
		return std::exchange(desc.pending_output, {});
	}

	std::string Cast(int id, int fight = 0, const std::string& target = "SELF")
	{
		return Send("\1ACTION_ID\2" + std::to_string(id) + "\1FIGHT_ID\2" + std::to_string(fight)
			+ "\1TARGET_ID\2" + target + "\1COMMAND\2CAST\1SPELL_ID\2" + std::to_string(to_underlying(cure)));
	}

	std::string Hit(int id, const std::string& target, const std::string& command = "HIT")
	{
		return Send("\1ACTION_ID\2" + std::to_string(id) + "\1FIGHT_ID\2" "0\1COMMAND\2" + command + "\1TARGET_ID\2" + target);
	}

	std::string Timed(int id, bool valid)
	{
		auto request = std::make_shared<msdp::TableValue>();
		for (const auto& [key, value] : std::map<std::string, std::string>{
			{"COMMAND", "CAST"}, {"SPELL_ID", std::to_string(to_underlying(cure))},
			{"TARGET_ID", valid ? "SELF" : "9999"}, {"FIGHT_ID", "0"}, {"ACTION_ID", std::to_string(id)}})
		{
			request->add(std::make_shared<msdp::Variable>(key, std::make_shared<msdp::StringValue>(value)));
		}
		now += std::chrono::seconds(1);
		msdp::RequestAction(&desc, msdp::Variable("ACTION_REQUEST", request), now);
		return std::exchange(desc.pending_output, {});
	}

	std::string Stab()
	{
		viewer->set_max_hit(500);
		viewer->set_hit(500);
		first->set_max_hit(10000);
		first->set_hit(10000);
		first->set_level(20);
		SetSkill(viewer.get(), ESkill::kBackstab, 50);
		auto knife = std::make_shared<ObjData>(CObjectPrototype(4492));
		knife->set_type(EObjType::kWeapon);
		knife->SetValue(ObjVal::EValueKey::kAttackType, to_underlying(fight::EDamageSource::kPierce));
		viewer->equipment[EEquipPos::kWield] = knife.get();
		const auto id = desc.msdp_view_ids.character(first.get());
		EXPECT_TRUE(Hit(1, id, "BACKSTAB").empty());
		const auto result = Run();
		viewer->equipment[EEquipPos::kWield] = nullptr;
		EXPECT_NE(Hit(1, id, "BACKSTAB").find("EVENT_ID\2" "1"), std::string::npos);
		EXPECT_EQ(desc.input.head, nullptr);
		EXPECT_NE(result.find("SPENT\2" "0"), std::string::npos);
		stop_fighting(viewer.get(), false);
		stop_fighting(first.get(), false);
		return result;
	}

	std::string Run()
	{
		if (!desc.input.head)
		{
			ADD_FAILURE() << "Empty input queue";
			return {};
		}
		const auto id = desc.input.head->action_id;
		char line[kMaxInputLength];
		int aliased = 0;
		EXPECT_TRUE(iosystem::get_from_q(&desc.input, line, &aliased));
		EXPECT_EQ(aliased, 0);
		EXPECT_STREQ(line, "");
		msdp::ExecuteAction(&desc, id);
		return std::exchange(desc.pending_output, {});
	}
};

TEST_F(MSDP_Actions, InvalidPacketsCannotInjectTextOrAmbiguousParameters)
{
	const std::string hit = "\1ACTION_ID\2" "1\1FIGHT_ID\2" "0\1COMMAND\2HIT\1TARGET_ID\2" "1";
	EXPECT_NE(Send(hit + "\1ACTION_ID\2" "2").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_NE(Send(hit + "\1EXTRA\2test").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_NE(Hit(2, "1", "HIT\nquit").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_NE(Hit(3, "1\nquit").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
}

TEST_F(MSDP_Actions, RejectsInvalidIdsAndNestedValues)
{
	EXPECT_NE(Cast(0).find("INVALID_REQUEST"), std::string::npos);
	EXPECT_NE(Hit(1, "01").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_NE(Send("\1ACTION_ID\2\3\1ID\2" "2\4").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_NE(Hit(2, "18446744073709551616").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
}

TEST_F(MSDP_Actions, RetriesDoNotRepeatAnAttackOrSubstituteANamesake)
{
	const auto id = desc.msdp_view_ids.character(first.get());
	ASSERT_FALSE(id.empty());
	EXPECT_TRUE(Hit(8, id).empty());
	EXPECT_NE(Hit(8, id).find("PENDING"), std::string::npos);
	ASSERT_NE(desc.input.head, nullptr);
	EXPECT_EQ(desc.input.head->next, nullptr);
	desc.msdp_view_ids.forget(first.get());
	const auto other = desc.msdp_view_ids.character(second.get());
	EXPECT_NE(id, other);
	const auto result = Run();
	EXPECT_NE(result.find("COMBAT_EVENT"), std::string::npos);
	EXPECT_NE(result.find("TARGET_GONE"), std::string::npos);
	EXPECT_NE(result.find("SPENT\2" "0"), std::string::npos);
	EXPECT_NE(Hit(8, other).find("ID_CONFLICT"), std::string::npos);
	const auto replay = Hit(8, id);
	EXPECT_NE(replay.find("TARGET_GONE"), std::string::npos);
	EXPECT_NE(replay.find("EVENT_ID\2" "1\1SEQ\2" "2"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
	EXPECT_EQ(viewer->GetEnemy(), nullptr);
}

TEST_F(MSDP_Actions, RejectsAnotherFightBeforeAndAfterWaiting)
{
	EXPECT_NE(Cast(1, 2).find("FIGHT_CHANGED"), std::string::npos);
	EXPECT_TRUE(Cast(2).empty());
	viewer->SetEnemy(first.get());
	EXPECT_NE(Run().find("FIGHT_CHANGED"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
	EXPECT_NE(Cast(2).find("FIGHT_CHANGED"), std::string::npos);
	EXPECT_NE(Cast(1).find("ID_CONFLICT"), std::string::npos);
}

TEST_F(MSDP_Actions, ClearedInputCannotRunAfterRenegotiation)
{
	EXPECT_TRUE(Cast(10).empty());
	desc.msdp_support(false);
	desc.msdp_support(true);
	EXPECT_TRUE(Run().empty());
	EXPECT_NE(Cast(10).find("CANCELLED"), std::string::npos);
	EXPECT_NE(Cast(9).find("STALE_ID"), std::string::npos);
	EXPECT_TRUE(Cast(11).empty());
	msdp::ClearActions(&desc);
	EXPECT_NE(desc.pending_output.find("CANCELLED"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, OneRateWarningAndNoAdditionalWork)
{
	for (int i = 1; i <= 4; ++i)
	{
		EXPECT_NE(Hit(i, "99").find("TARGET_GONE"), std::string::npos);
	}
	EXPECT_NE(Hit(5, "99").find("RATE_LIMITED"), std::string::npos);
	EXPECT_TRUE(Hit(6, "99").empty());
	EXPECT_EQ(desc.input.head, nullptr);
}

TEST_F(MSDP_Actions, EditorAndPostureAreRechecked)
{
	desc.showstr_count = 1;
	EXPECT_NE(Cast(1).find("BUSY"), std::string::npos);
	desc.showstr_count = 0;
	ASSERT_TRUE(Cast(2).empty());
	viewer->SetPosition(EPosition::kSleep);
	EXPECT_NE(Run().find("POSITION"), std::string::npos);
	viewer->SetPosition(EPosition::kStand);
	ASSERT_TRUE(Cast(3).empty());
	GET_SPELL_TYPE(viewer.get(), cure) = 0;
	EXPECT_NE(Run().find("REQUIREMENTS"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, NoSpellLeftIsReportedOnceAndReplayed)
{
	GET_SPELL_MEM(viewer.get(), cure) = 0;
	ASSERT_TRUE(Cast(4).empty());
	const auto result = Run();
	EXPECT_NE(result.find("NO_CASTS"), std::string::npos);
	EXPECT_NE(result.find("RESULT\2REJECTED"), std::string::npos);
	EXPECT_NE(result.find("SPENT\2" "0"), std::string::npos);
	GET_SPELL_MEM(viewer.get(), cure) = 1;
	EXPECT_NE(Cast(4).find("NO_CASTS"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, VerbalSpellReportsSilenceWithoutSpending)
{
	ASSERT_TRUE(MUD::Spell(cure).IsVerbal());
	viewer->char_specials.saved.affected_by.set(EAffect::kSilence);
	ASSERT_TRUE(Cast(1).empty());
	EXPECT_NE(Run().find("SILENCE"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}
TEST_F(MSDP_Actions, SuccessfulCastSpendsOnceAndReplayKeepsItsEvent)
{
	GET_CAST_SUCCESS(viewer.get()) = 500;
	viewer->set_hit(1);
	ASSERT_TRUE(Cast(15).empty());
	const auto cast = Run();
	EXPECT_NE(cast.find("RESULT\2SUCCESS"), std::string::npos) << cast;
	EXPECT_NE(cast.find("SPENT\2" "1"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 0);
	const auto replay = Cast(15);
	EXPECT_NE(replay.find("RESULT\2SUCCESS"), std::string::npos);
	EXPECT_NE(replay.find("EVENT_ID\2" "1\1SEQ\2" "2"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
}

TEST_F(MSDP_Actions, HealingUsesRequestIdAndReplayDoesNotHealAgain)
{
	desc.msdp_add_report_variable("COMBAT_EVENT");
	viewer->set_max_hit(500);
	viewer->set_wis(30);
	SetSkill(viewer.get(), ESkill::kLifeMagic, 100);
	GET_CAST_SUCCESS(viewer.get()) = 500;
	viewer->set_hit(1);
	ASSERT_TRUE(Cast(81).empty());
	const auto cast = Run();
	const int after = viewer->get_hit();
	ASSERT_GT(after, 1);
	EXPECT_NE(cast.find("ACTION_ID\2" "81\1KIND\2HEAL\1AMOUNT\2" + std::to_string(after - 1)), std::string::npos);
	EXPECT_NE(cast.find("ACTION_ID\2" "81\1RESULT\2SUCCESS"), std::string::npos);
	const auto replay = Cast(81);
	EXPECT_NE(replay.find("EVENT_ID\2" "2\1SEQ\2" "3"), std::string::npos);
	EXPECT_EQ(replay.find("KIND"), std::string::npos);
	EXPECT_EQ(viewer->get_hit(), after);
	EXPECT_EQ(msdp::CurrentActionId(viewer.get()), 0u);
}

TEST_F(MSDP_Actions, DelayedHealUsesOriginalRequestAtRoundTime)
{
	desc.msdp_add_report_variable("COMBAT_EVENT");
	viewer->set_max_hit(500);
	viewer->set_wis(30);
	SetSkill(viewer.get(), ESkill::kLifeMagic, 100);
	GET_CAST_SUCCESS(viewer.get()) = 500;
	viewer->SetEnemy(first.get());
	viewer->set_hit(1);
	viewer->battle_affects.set(kEafMultyparry);
	ASSERT_TRUE(Cast(82, 1).empty());
	EXPECT_EQ(Run().find("KIND"), std::string::npos);
	process_player_attack(viewer.get(), 0);
	EXPECT_NE(desc.pending_output.find("FIGHT_ID\2" "1\1ACTION_ID\2" "82\1KIND\2HEAL"), std::string::npos);
	EXPECT_EQ(msdp::CurrentActionId(viewer.get()), 0u);
}

TEST_F(MSDP_Actions, FailedConcentrationConsumesOneUse)
{
	GET_CAST_SUCCESS(viewer.get()) = -500;
	ASSERT_TRUE(Cast(5).empty());
	const auto result = Run();
	EXPECT_NE(result.find("RESULT\2MISS"), std::string::npos);
	EXPECT_NE(result.find("SPENT\2" "1"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 0);
	EXPECT_NE(Cast(5).find("SPENT\2" "1"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
}

TEST_F(MSDP_Actions, GlobalCooldownRejectsWithoutGivingAnExactTimer)
{
	viewer->Skills().SetCooldown(ESkill::kGlobalCooldown, 4);
	ASSERT_TRUE(Cast(5).empty());
	const auto result = Run();
	EXPECT_NE(result.find("COOLDOWN"), std::string::npos);
	EXPECT_EQ(result.find("WAIT_MS"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
	viewer->Skills().ZeroCooldowns();
}

TEST_F(MSDP_Actions, PreparedCastOnlyFinishesOnceAtRoundTime)
{
	GET_CAST_SUCCESS(viewer.get()) = 500;
	viewer->SetEnemy(first.get());
	viewer->battle_affects.set(kEafMultyparry);
	ASSERT_TRUE(Cast(7, 1).empty());
	EXPECT_EQ(Run().find("ACTION_ID"), std::string::npos);
	ASSERT_EQ(viewer->GetCastSpell(), cure);
	EXPECT_NE(Cast(7, 1).find("PENDING"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
	process_player_attack(viewer.get(), 0);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 0);
	EXPECT_NE(desc.pending_output.find("ACTION_ID\2" "7\1RESULT\2SUCCESS"), std::string::npos);
	EXPECT_NE(desc.pending_output.find("SPENT\2" "1"), std::string::npos);
	EXPECT_EQ(desc.pending_output.find("ACTION_ID"), desc.pending_output.rfind("ACTION_ID"));
}

TEST_F(MSDP_Actions, NewSilenceCancelsPreparedSpellWithoutSpending)
{
	GET_CAST_SUCCESS(viewer.get()) = 500;
	viewer->SetEnemy(first.get());
	viewer->battle_affects.set(kEafMultyparry);
	ASSERT_TRUE(Cast(7, 1).empty());
	Run();
	ASSERT_EQ(viewer->GetCastSpell(), cure);
	viewer->char_specials.saved.affected_by.set(EAffect::kSilence);
	process_player_attack(viewer.get(), 0);
	EXPECT_NE(desc.pending_output.find("REASON\2SILENCE"), std::string::npos);
	EXPECT_EQ(viewer->GetCastSpell(), ESpell::kUndefined);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, CancelPreparedSpellAndRejectSwitchToAnotherFight)
{
	GET_CAST_SUCCESS(viewer.get()) = 500;
	viewer->SetEnemy(first.get());
	ASSERT_TRUE(Cast(1, 1).empty());
	Run();
	ASSERT_EQ(viewer->GetCastSpell(), cure);
	viewer->SetCast(ESpell::kUndefined, ESpell::kUndefined, nullptr, nullptr, nullptr);
	EXPECT_NE(desc.pending_output.find("CANCELLED"), std::string::npos);
	desc.pending_output.clear();
	ASSERT_TRUE(Cast(2, 1).empty());
	Run();
	ASSERT_EQ(viewer->GetCastSpell(), cure);
	viewer->SetEnemy(nullptr);
	viewer->SetEnemy(second.get());
	EXPECT_FALSE(msdp::BeginPreparedAction(viewer.get()));
	EXPECT_NE(desc.pending_output.find("FIGHT_CHANGED"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, BackstabUsesNormalEquipmentAndSkillChecks)
{
	SetSkill(viewer.get(), ESkill::kBackstab, 50);
	const auto id = desc.msdp_view_ids.character(first.get());
	ASSERT_TRUE(Hit(1, id, "BACKSTAB").empty());
	EXPECT_NE(Run().find("NEED_WEAPON"), std::string::npos);
	viewer->Skills().SetCooldown(ESkill::kBackstab, 5);
	ASSERT_TRUE(Hit(2, id, "BACKSTAB").empty());
	EXPECT_NE(Run().find("COOLDOWN"), std::string::npos);
	viewer->Skills().ZeroCooldowns();
}

TEST_F(MSDP_Actions, TargetCannotBeReusedAfterChangingCharacters)
{
	ASSERT_TRUE(Cast(1).empty());
	desc.character = second;
	EXPECT_TRUE(Run().empty());
	EXPECT_TRUE(Cast(2).empty());
	EXPECT_EQ(desc.input.head, nullptr);
	desc.character = viewer;
	EXPECT_NE(Cast(1).find("CANCELLED"), std::string::npos);
}

TEST_F(MSDP_Actions, MarkerWaitsBehindTextAndCannotExecuteTwice)
{
	iosystem::write_to_q("look", &desc.input, 0);
	ASSERT_TRUE(Cast(1).empty());
	ASSERT_NE(desc.input.head, nullptr);
	EXPECT_EQ(desc.input.head->action_id, 0u);
	char input[kMaxInputLength];
	int alias = 0;
	ASSERT_TRUE(iosystem::get_from_q(&desc.input, input, &alias));
	EXPECT_STREQ(input, "look");
	viewer->SetPosition(EPosition::kRest);
	EXPECT_NE(Run().find("POSITION"), std::string::npos);
	msdp::ExecuteAction(&desc, 1);
	EXPECT_TRUE(desc.pending_output.empty());
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, FullHistoryRetainsPendingCommandAndRejectsExpiredIds)
{
	ASSERT_TRUE(Timed(1, true).empty());
	for (int i = 2; i <= 66; ++i)
	{
		ASSERT_NE(Timed(i, false).find("TARGET_GONE"), std::string::npos);
	}
	EXPECT_NE(Timed(2, false).find("STALE_ID"), std::string::npos);
	EXPECT_NE(Timed(1, true).find("PENDING"), std::string::npos);
	viewer->SetPosition(EPosition::kSleep);
	EXPECT_NE(Run().find("POSITION"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
}

TEST_F(MSDP_Actions, QueueCapacityIsRestoredAfterCompletion)
{
	for (int i = 1; i <= 8; ++i)
	{
		ASSERT_TRUE(Timed(i, true).empty());
	}
	EXPECT_NE(Timed(9, true).find("BUSY"), std::string::npos);
	viewer->SetPosition(EPosition::kSleep);
	EXPECT_NE(Run().find("POSITION"), std::string::npos);
	viewer->SetPosition(EPosition::kStand);
	EXPECT_TRUE(Timed(10, true).empty());
	EXPECT_EQ(desc.input.tail->action_id, 10u);
}

TEST_F(MSDP_Actions, InvalidRequestsNeverRunAsCommands)
{
	msdp::RequestAction(&desc, msdp::Variable("ACTION_REQUEST", std::make_shared<msdp::StringValue>("quit")));
	EXPECT_NE(desc.pending_output.find("INVALID_REQUEST"), std::string::npos);
	desc.pending_output.clear();
	EXPECT_NE(Hit(1, "SELF").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_NE(Hit(2, "0").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_NE(Hit(3, "1", "CAST").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
}

TEST_F(MSDP_Actions, InvalidSpellsAndFightsAreRejectedBeforeIndexing)
{
	const std::string prefix = "\1COMMAND\2CAST\1ACTION_ID\2" "7\1TARGET_ID\2SELF\1SPELL_ID\2";
	for (const auto* id : {"0", "x", "99999999999999999"})
	{
		EXPECT_NE(Send(prefix + id + "\1FIGHT_ID\2" "0").find("INVALID_REQUEST"), std::string::npos);
	}
	EXPECT_NE(Send(prefix + "16\1FIGHT_ID\2x").find("INVALID_REQUEST"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
}

TEST_F(MSDP_Actions, StartingAndEndingFightDuringWaitInvalidatesRequest)
{
	ASSERT_TRUE(Cast(1).empty());
	viewer->SetEnemy(first.get());
	viewer->SetEnemy(nullptr);
	EXPECT_NE(Run().find("FIGHT_CHANGED"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, ArenaRestrictionDoesNotSpendPermanentSpell)
{
	world[room]->set_flag(ERoomFlag::kDominationArena);
	ASSERT_TRUE(Cast(1).empty());
	EXPECT_NE(Run().find("REQUIREMENTS"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, PreparedSpellIsCancelledWhenMsdpStops)
{
	GET_CAST_SUCCESS(viewer.get()) = 500;
	viewer->SetEnemy(first.get());
	viewer->battle_affects.set(kEafMultyparry);
	ASSERT_TRUE(Cast(1, 1).empty());
	Run();
	ASSERT_EQ(viewer->GetCastSpell(), cure);
	desc.msdp_support(false);
	ASSERT_EQ(viewer->GetCastSpell(), ESpell::kUndefined);
	desc.msdp_support(true);
	process_player_attack(viewer.get(), 0);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
	EXPECT_NE(Cast(1, 1).find("CANCELLED"), std::string::npos);
}

TEST_F(MSDP_Actions, TextCastStillUsesNormalRoundAndDoesNotProduceActionResult)
{
	GET_CAST_SUCCESS(viewer.get()) = 500;
	viewer->SetEnemy(first.get());
	viewer->battle_affects.set(kEafMultyparry);
	auto input = "'" + MUD::Spell(cure).GetName() + "' я";
	DoCast(viewer.get(), input.data(), 0, 0);
	ASSERT_EQ(viewer->GetCastSpell(), cure);
	process_player_attack(viewer.get(), 0);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 0);
	EXPECT_EQ(desc.pending_output.find("ACTION_ID"), std::string::npos);
}

TEST_F(MSDP_Actions, ObserverSeesCommandWithoutTheProtocolFrame)
{
	DescriptorData observer;
	observer.output = observer.small_outbuf;
	observer.bufspace = kSmallBufsize - 1;
	observer.bufptr = 0;
	*observer.output = '\0';
	desc.snoop_by = &observer;
	GET_SPELL_MEM(viewer.get(), cure) = 0;
	ASSERT_TRUE(Cast(1).empty());
	const auto result = Run();
	desc.snoop_by = nullptr;
	EXPECT_NE(result.find("NO_CASTS"), std::string::npos);
	EXPECT_NE(std::string(observer.output).find("колдовать"), std::string::npos);
	EXPECT_EQ(std::string(observer.output).find("ACTION_ID"), std::string::npos);
}

TEST_F(MSDP_Actions, InvisibleOrUnknownTargetDoesNotStartCombat)
{
	const auto id = desc.msdp_view_ids.character(first.get());
	ASSERT_TRUE(Hit(1, id).empty());
	viewer->char_specials.saved.affected_by.set(EAffect::kBlind);
	EXPECT_NE(Run().find("TARGET_GONE"), std::string::npos);
	EXPECT_NE(Hit(2, id).find("TARGET_GONE"), std::string::npos);
	EXPECT_EQ(viewer->GetEnemy(), nullptr);
}

TEST_F(MSDP_Actions, SwitchingToAnotherOpponentPreservesFightNumber)
{
	viewer->SetEnemy(first.get());
	second->SetEnemy(viewer.get());
	const auto id = desc.msdp_view_ids.character(second.get());
	ASSERT_TRUE(Send("\1ACTION_ID\2" "1\1FIGHT_ID\2" "1\1COMMAND\2HIT\1TARGET_ID\2" + id).empty());
	const auto result = Run();
	EXPECT_NE(result.find("RESULT\2SUCCESS"), std::string::npos);
	EXPECT_NE(result.find("FIGHT_ID\2" "1"), std::string::npos);
	EXPECT_EQ(viewer->GetEnemy(), second.get());
	second->SetEnemy(nullptr);
	stop_fighting(viewer.get(), false);
}

TEST_F(MSDP_Actions, UnknownSkillsAndSpellsCannotBypassCharacterRestrictions)
{
	const auto id = desc.msdp_view_ids.character(first.get());
	ASSERT_TRUE(Hit(1, id, "BACKSTAB").empty());
	EXPECT_NE(Run().find("REQUIREMENTS"), std::string::npos);
	GET_SPELL_TYPE(viewer.get(), cure) = {};
	ASSERT_TRUE(Cast(2).empty());
	EXPECT_NE(Run().find("REQUIREMENTS"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, LeavingPlayCancelsPreparedActionBeforeCasting)
{
	GET_CAST_SUCCESS(viewer.get()) = 500;
	viewer->SetEnemy(first.get());
	ASSERT_TRUE(Cast(1, 1).empty());
	Run();
	ASSERT_EQ(viewer->GetCastSpell(), cure);
	desc.state = EConState::kDisconnect;
	EXPECT_FALSE(msdp::BeginPreparedAction(viewer.get()));
	desc.state = EConState::kPlaying;
	EXPECT_NE(Cast(1, 1).find("CANCELLED"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), cure), 1);
}

TEST_F(MSDP_Actions, FirstStrikeReturnsOneResultEvenOnCriticalLuck)
{
	viewer->set_max_hit(500);
	viewer->set_hit(500);
	first->set_max_hit(10000);
	first->set_hit(10000);
	first->set_level(250);
	const auto id = desc.msdp_view_ids.character(first.get());
	ASSERT_TRUE(Hit(1, id).empty());
	const auto result = Run();
	EXPECT_TRUE(result.find("RESULT\2MISS") != std::string::npos || result.find("RESULT\2SUCCESS") != std::string::npos);
	EXPECT_NE(result.find("FIGHT_ID\2" "1"), std::string::npos);
	EXPECT_NE(Hit(1, id).find("EVENT_ID\2" "1"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
	stop_fighting(viewer.get(), false);
	stop_fighting(first.get(), false);
}

TEST_F(MSDP_Actions, ArmedBackstabUsesTheSkillOnce)
{
	const auto result = Stab();
	EXPECT_TRUE(result.find("RESULT\2MISS") != std::string::npos || result.find("RESULT\2SUCCESS") != std::string::npos);
}

TEST_F(MSDP_Actions, AwareOpponentSpotsBackstabEvenWhenTheFollowupBlowHits)
{
	first->SetFlag(EMobFlag::kAware);
	EXPECT_NE(Stab().find("RESULT\2MISS"), std::string::npos);
}

TEST_F(MSDP_Actions, CannotRedirectAnUntargetedSpellToSelf)
{
	const auto food = ESpell::kCreateFood;
	GET_SPELL_TYPE(viewer.get(), food) = ESpellType::kKnow;
	GET_SPELL_MEM(viewer.get(), food) = 1;
	ASSERT_TRUE(Send("\1COMMAND\2CAST\1SPELL_ID\2" "12\1ACTION_ID\2" "1\1TARGET_ID\2SELF\1FIGHT_ID\2" "0").empty());
	EXPECT_NE(Run().find("INVALID_TARGET"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), food), 1);
}

TEST_F(MSDP_Actions, SilenceDoesNotBlockANonverbalSpell)
{
	const auto chill = ESpell::kChillTouch;
	ASSERT_FALSE(MUD::Spell(chill).IsVerbal());
	viewer->char_specials.saved.affected_by.set(EAffect::kSilence);
	GET_SPELL_TYPE(viewer.get(), chill) = ESpellType::kKnow;
	GET_SPELL_MEM(viewer.get(), chill) = 1;
	GET_CAST_SUCCESS(viewer.get()) = -500;
	const auto id = desc.msdp_view_ids.character(first.get());
	ASSERT_TRUE(Send("\1COMMAND\2CAST\1SPELL_ID\2" "8\1ACTION_ID\2" "1\1FIGHT_ID\2" "0\1TARGET_ID\2" + id).empty());
	const auto reply = Run();
	EXPECT_NE(reply.find("RESULT\2MISS"), std::string::npos) << reply;
	EXPECT_EQ(GET_SPELL_MEM(viewer.get(), chill), 0);
}

class MSDP_Repair : public MSDP_Actions
{
 protected:
	IndexData index{921078};
	IndexData* saved_index = nullptr;
	ObjData::shared_ptr item;
	std::string provider;
	std::string object;
	std::string offer;

	void SetUp() override
	{
		MSDP_Actions::SetUp();
		saved_index = mob_index;
		mob_index = &index;
		first->set_rnum(0);
		second->set_rnum(0);
		specials::RegisterMob(index.vnum, specials::ESpecial::kShop);
		auto shop = std::make_shared<ShopExt::shop_node>();
		shop->add_mob_vnum(index.vnum);
		shop->currency = currencies::kGold;
		shop->profit = 80;
		GlobalObjects::Shops().push_back(shop);
		specials::ShopMessagesLoader().Reload(parser_wrapper::DataNode(
			std::string(BYLINS_SOURCE_ROOT) + "/lib.template/cfg/messages/ru/shop_msg.xml"));
		if (currencies::FindByTextIdNoCase(currencies::kGold).GetId() < 0)
		{
			currencies::CurrenciesLoader().Load(parser_wrapper::DataNode("cfg/economics/currencies.xml"));
		}
		currencies::SetHand(*viewer, currencies::kGold, 500, false);
		constexpr ObjVnum vnum = 921079;
		auto rnum = obj_proto.get_rnum(vnum);
		if (rnum == kNothing)
		{
			rnum = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(vnum), vnum));
		}
		item = world_objects.create_raw_from_prototype_by_rnum(rnum);
		item->set_aliases("меч");
		item->set_type(EObjType::kWeapon);
		item->set_material(EObjMaterial::kSteel);
		item->set_current_durability(40);
		item->set_maximum_durability(100);
		item->set_cost(200);
		item->set_timer(150);
		PlaceObjToInventory(item.get(), viewer.get());
		provider = desc.msdp_view_ids.character(second.get());
		object = desc.msdp_view_ids.object(item.get(), msdp::ViewIds::Scope::kInventory);
	}

	void TearDown() override
	{
		GlobalObjects::Shops().pop_back();
		specials::UnregisterMob(index.vnum, specials::ESpecial::kShop);
		first->set_rnum(kNobody);
		second->set_rnum(kNobody);
		mob_index = saved_index;
		viewer->carrying = nullptr;
		item->set_carried_by(nullptr);
		world_objects.remove(item);
		MSDP_Actions::TearDown();
	}

	std::string Quote(int id)
	{
		return Send("\1COMMAND\2REPAIR_QUOTE\1ACTION_ID\2" + std::to_string(id)
			+ "\1PROVIDER_ID\2" + provider + "\1ITEM_ID\2" + object);
	}

	void Estimate()
	{
		ASSERT_TRUE(Quote(1).empty());
		const auto reply = Run();
		ASSERT_NE(reply.find("ACTION_RESULT"), std::string::npos);
		ASSERT_NE(reply.find("TOTAL\2" "120"), std::string::npos) << reply;
		EXPECT_NE(reply.find("CURRENCY\2" + currencies::kGold), std::string::npos);
		EXPECT_NE(reply.find("REV\2" "1"), std::string::npos);
		const auto pos = reply.find("OFFER_ID\2");
		ASSERT_NE(pos, std::string::npos);
		offer = reply.substr(pos + 9, reply.find('\1', pos + 9) - pos - 9);
		ASSERT_FALSE(offer.empty());
		EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
		EXPECT_EQ(item->get_current_durability(), 40);
		EXPECT_EQ(item->get_timer(), 150);
	}

	std::string Pay(int id, int rev = 1)
	{
		return Send("\1COMMAND\2REPAIR\1ACTION_ID\2" + std::to_string(id) + "\1PROVIDER_ID\2" + provider
			+ "\1ITEM_ID\2" + object + "\1OFFER_ID\2" + offer + "\1REV\2" + std::to_string(rev));
	}
};

TEST_F(MSDP_Repair, OffersJoinRoomIdsAndQuoteOnlyTheSelectedMerchant)
{
	desc.msdp_add_report_variable("SERVICE_OFFERS");
	const auto initial = std::exchange(desc.pending_output, {});
	const auto other = desc.msdp_view_ids.character(first.get());
	EXPECT_NE(provider, other);
	EXPECT_NE(initial.find("PROVIDER_ID\2" + provider), std::string::npos);
	EXPECT_NE(initial.find("PROVIDER_ID\2" + other), std::string::npos);
	EXPECT_EQ(initial.find("TOTAL"), std::string::npos);
	desc.msdp_add_report_variable("ROOM_VIEW");
	EXPECT_NE(desc.pending_output.find("ID\2" + provider + "\1NAME"), std::string::npos);
	desc.pending_output.clear();
	ASSERT_NO_FATAL_FAILURE(Estimate());
	desc.msdp_update_items();
	const auto priced = std::exchange(desc.pending_output, {});
	EXPECT_NE(priced.find("OFFER_ID\2" + offer + "\1REV\2" "1\1ITEM_ID\2" + object), std::string::npos);
	EXPECT_NE(priced.find("AMOUNT\2" "60\1TOTAL\2" "120\1CURRENCY\2" + currencies::kGold), std::string::npos);
	EXPECT_EQ(priced.find("TOTAL"), priced.rfind("TOTAL"));
	EXPECT_EQ(priced.rfind("PROVIDER_ID", priced.find("TOTAL")), priced.find("PROVIDER_ID\2" + provider));
	currencies::SetHand(*viewer, currencies::kGold, 119, false);
	desc.msdp_update_items();
	EXPECT_NE(desc.pending_output.find("BLOCK_REASON\2INSUFFICIENT_FUNDS"), std::string::npos);
	desc.pending_output.clear();
	ASSERT_TRUE(Pay(2).empty());
	EXPECT_NE(Run().find("BLOCK_REASON\2INSUFFICIENT_FUNDS"), std::string::npos);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 119);
}

TEST_F(MSDP_Repair, ReturningMasterDoesNotRestoreAnOldPrice)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, first.get());
	EXPECT_EQ(msdp::CurrentRepair(&desc).offer, offer);
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, second.get());
	provider = desc.msdp_view_ids.character(second.get());
	EXPECT_NE(Pay(2).find("BLOCK_REASON\2OFFER_CHANGED"), std::string::npos);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
}

TEST_F(MSDP_Repair, HiddenMerchantAndLostItemInvalidateTheQuote)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	viewer->SetPosition(EPosition::kRest);
	desc.msdp_add_report_variable("SERVICE_OFFERS");
	EXPECT_NE(desc.pending_output.find("BLOCK_REASON\2POSITION"), std::string::npos);
	desc.pending_output.clear();
	viewer->SetPosition(EPosition::kSleep);
	EXPECT_TRUE(msdp::CurrentRepair(&desc).offer.empty());
	viewer->SetPosition(EPosition::kStand);
	ASSERT_TRUE(Quote(2).empty());
	EXPECT_NE(Run().find("RESULT\2SUCCESS"), std::string::npos);
	viewer->carrying = nullptr;
	EXPECT_TRUE(msdp::CurrentRepair(&desc).offer.empty());
	viewer->carrying = item.get();
	ASSERT_TRUE(Quote(3).empty());
	EXPECT_NE(Run().find("RESULT\2SUCCESS"), std::string::npos);
	specials::UnregisterMob(index.vnum, specials::ESpecial::kShop);
	EXPECT_TRUE(msdp::CurrentRepair(&desc).offer.empty());
	msdp::ForgetServices(&desc, viewer.get());
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
}

TEST_F(MSDP_Repair, LeavingCustomerCannotReuseAnEstimate)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	msdp::ForgetServices(&desc, viewer.get());
	EXPECT_TRUE(msdp::CurrentRepair(&desc).offer.empty());
	EXPECT_NE(Pay(2).find("BLOCK_REASON\2OFFER_CHANGED"), std::string::npos);
}

TEST_F(MSDP_Repair, MissingInventoryIdRevokesTheRepair)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	desc.msdp_view_ids.begin(msdp::ViewIds::Scope::kInventory);
	desc.msdp_view_ids.finish(msdp::ViewIds::Scope::kInventory);
	EXPECT_TRUE(msdp::CurrentRepair(&desc).offer.empty());
	EXPECT_NE(Pay(2).find("BLOCK_REASON\2OFFER_CHANGED"), std::string::npos);
}

TEST_F(MSDP_Repair, EvictedEstimateExpiresEvenBeforePayment)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	now = std::chrono::steady_clock::now();
	for (int i = 2; i <= 65; ++i)
	{
		ASSERT_NE(Timed(i, false).find("TARGET_GONE"), std::string::npos);
	}
	EXPECT_TRUE(msdp::CurrentRepair(&desc).offer.empty());
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
}

TEST_F(MSDP_Repair, MerchantCanLeaveAfterTheEstimateExpired)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	now = std::chrono::steady_clock::now();
	for (int i = 2; i <= 65; ++i)
	{
		ASSERT_NE(Timed(i, false).find("TARGET_GONE"), std::string::npos);
	}
	msdp::ForgetServices(&desc, second.get());
	EXPECT_TRUE(msdp::CurrentRepair(&desc).offer.empty());
}

TEST_F(MSDP_Repair, WithoutAPersonalJournalNoQuestIsOffered)
{
	ASSERT_TRUE(msdp::AnnounceService(viewer.get(), second.get(), "QUEST 14 Секрет"));
	desc.msdp_add_report_variable("SERVICE_OFFERS");
	EXPECT_EQ(desc.pending_output.find("Секрет"), std::string::npos);
	EXPECT_NE(desc.pending_output.find("Ремонт"), std::string::npos);
}

TEST_F(MSDP_Repair, NewDamageRequiresNewConfirmation)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	item->set_current_durability(30);
	EXPECT_TRUE(msdp::CurrentRepair(&desc).offer.empty());
	EXPECT_NE(Pay(2).find("BLOCK_REASON\2OFFER_CHANGED"), std::string::npos);
	ASSERT_TRUE(Quote(3).empty());
	EXPECT_NE(Run().find("TOTAL\2" "140"), std::string::npos);
	const auto revised = msdp::CurrentRepair(&desc);
	EXPECT_NE(offer, revised.offer);
	offer = revised.offer;
	ASSERT_TRUE(Pay(4, 3).empty());
	EXPECT_NE(Run().find("RESULT\2SUCCESS"), std::string::npos);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 360);
	EXPECT_TRUE(msdp::CurrentRepair(&desc).offer.empty());
}

TEST_F(MSDP_Repair, ConfirmDisplayedPriceOnceAtTheSelectedMerchant)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	ASSERT_TRUE(Pay(2).empty());
	const auto result = Run();
	EXPECT_NE(result.find("RESULT\2SUCCESS"), std::string::npos) << result;
	EXPECT_NE(result.find("TOTAL\2" "120"), std::string::npos);
	EXPECT_NE(Pay(2).find("RESULT\2SUCCESS"), std::string::npos);
	EXPECT_NE(Pay(3).find("OFFER_CHANGED"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
	EXPECT_EQ(item->get_current_durability(), 100);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 380);
}

TEST_F(MSDP_Repair, ChangedPriceAfterWaitingNeverCharges)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	ASSERT_TRUE(Pay(2).empty());
	item->set_current_durability(30);
	EXPECT_NE(Run().find("OFFER_CHANGED"), std::string::npos);
	EXPECT_NE(Pay(2).find("OFFER_CHANGED"), std::string::npos);
	EXPECT_EQ(item->get_current_durability(), 30);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
}

TEST_F(MSDP_Repair, StaleRevisionOtherMerchantAndLostItemAreRejected)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	EXPECT_NE(Pay(2, 17).find("OFFER_CHANGED"), std::string::npos);
	const auto original = provider;
	provider = desc.msdp_view_ids.character(first.get());
	EXPECT_NE(Pay(3).find("OFFER_CHANGED"), std::string::npos);
	provider = original;
	desc.msdp_view_ids.leave_room();
	desc.msdp_view_ids.observe(viewer.get(), room);
	provider = desc.msdp_view_ids.character(second.get());
	EXPECT_NE(Quote(4).find("ITEM_GONE"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
}

TEST_F(MSDP_Repair, NoFundsLeavesDurabilityAndBalanceUnchanged)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	currencies::SetHand(*viewer, currencies::kGold, 119, false);
	ASSERT_TRUE(Pay(2).empty());
	EXPECT_NE(Run().find("INSUFFICIENT_FUNDS"), std::string::npos);
	EXPECT_EQ(item->get_current_durability(), 40);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 119);
}

TEST_F(MSDP_Repair, TextEstimateShowsTheSamePriceWithoutPayment)
{
	char estimate[] = "? меч";
	GlobalObjects::Shops().back()->process_cmd(viewer.get(), first.get(), estimate, "Чинить");
	EXPECT_NE(std::string(desc.output).find("120"), std::string::npos);
	EXPECT_EQ(item->get_current_durability(), 40);
	EXPECT_EQ(item->get_timer(), 150);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
}

TEST_F(MSDP_Repair, InvalidProviderOrItemDoesNotStartAnEstimate)
{
	const auto actual = provider;
	provider = "0";
	EXPECT_NE(Quote(1).find("INVALID_REQUEST"), std::string::npos);
	provider = actual;
	object = "1;quit";
	EXPECT_NE(Quote(2).find("INVALID_REQUEST"), std::string::npos);
	EXPECT_EQ(desc.input.head, nullptr);
}

TEST_F(MSDP_Repair, MerchantNoLongerOffersRepairs)
{
	ASSERT_TRUE(Quote(1).empty());
	specials::UnregisterMob(index.vnum, specials::ESpecial::kShop);
	EXPECT_NE(Run().find("REQUIREMENTS"), std::string::npos);
	EXPECT_EQ(item->get_current_durability(), 40);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
}

TEST_F(MSDP_Repair, NewEstimateInvalidatesAnEarlierOffer)
{
	ASSERT_NO_FATAL_FAILURE(Estimate());
	ASSERT_TRUE(Quote(2).empty());
	EXPECT_NE(Run().find("RESULT\2SUCCESS"), std::string::npos);
	EXPECT_NE(Pay(3).find("OFFER_CHANGED"), std::string::npos);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
}

TEST_F(MSDP_Repair, OrdinaryRepairStillPaysAndMissingEstimateCostsNothing)
{
	char missing[] = "? шлем";
	auto& shop = *GlobalObjects::Shops().back();
	shop.process_cmd(viewer.get(), first.get(), missing, "Чинить");
	EXPECT_NE(std::string(desc.output).find("Укажите одну вещь"), std::string::npos);
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
	char command[] = "меч";
	shop.process_cmd(viewer.get(), first.get(), command, "Чинить");
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 380);
	EXPECT_EQ(item->get_current_durability(), 100);
	EXPECT_EQ(desc.pending_output.find("ACTION_RESULT"), std::string::npos);
}

TEST_F(MSDP_Repair, MerchantSaleEstimateStillUsesTheFullItemPrice)
{
	viewer->set_class(ECharClass::kMerchant);
	viewer->SetFeat(EFeat::kSkilledTrader);
	auto proto = obj_proto[item->get_rnum()];
	const auto timer = proto->get_timer();
	proto->set_timer(150);
	char command[] = "меч";
	GlobalObjects::Shops().back()->process_cmd(viewer.get(), first.get(), command, "Оценить");
	proto->set_timer(timer);
	EXPECT_NE(std::string(desc.output).find("200"), std::string::npos) << desc.output;
	EXPECT_EQ(currencies::GetHand(*viewer, currencies::kGold), 500);
	EXPECT_EQ(item->get_current_durability(), 40);
}

} // namespace msdp_action_tests
