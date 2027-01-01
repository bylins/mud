#include <gtest/gtest.h>

#include "engine/core/target_resolver.h"
#include "engine/db/db.h"
#include "engine/db/global_objects.h"
#include "engine/db/world_characters.h"
#include "engine/entities/char_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/network/msdp/msdp.h"
#include "engine/network/msdp/msdp_constants.h"
#include "engine/network/msdp/msdp_senders.h"
#include "engine/network/msdp/msdp_notifications.h"
#include "engine/network/msdp/msdp_view_ids.h"
#include "engine/network/telnet.h"
#include "engine/ui/interpreter.h"
#include "gameplay/fight/common.h"
#include "gameplay/mechanics/sight.h"
#include "utils/mud_string.h"
#include "utils/utils_string.h"

#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace msdp_target_tests {

TEST(MSDP_TargetSyntax, OnlyAtFollowedByAnAsciiDigitIsReserved) {
	for (const auto *arg : {"@1", "@123", "@0", "@01", "@12abc", "@4.волк", "@18446744073709551616"}) {
		EXPECT_TRUE(msdp::IsViewTarget(arg)) << arg;
	}
	for (const auto *arg : {"", "@", "@@", "волк", "@волк", "12", "1.волк", "волк@1", "#123", "id:123"}) {
		EXPECT_FALSE(msdp::IsViewTarget(arg)) << arg;
	}
}

TEST(MSDP_TargetSyntax, CommonCommandParsersPreserveAtToken) {
	char command[] = "сравнить @123";
	char verb[kMaxInputLength];
	char target[kMaxInputLength];
	auto *rest = one_argument(command, verb);
	one_argument(rest, target);
	EXPECT_STREQ(target, "@123");
	EXPECT_EQ(utils::ExtractFirstArgumentLower("  @123  "), "@123");
}

class MSDP_Targets : public ::testing::Test {
 protected:
	DescriptorData desc;
	CharData::shared_ptr viewer = std::make_shared<CharData>();
	CharData::shared_ptr first = std::make_shared<CharData>();
	CharData::shared_ptr second = std::make_shared<CharData>();
	const std::size_t old_size = world.size();
	const RoomRnum old_top = top_of_world;
	RoomRnum room = kNowhere;

	void SetUp() override {
		if (world.empty()) {
			world.push_back(new RoomData());
		}
		auto *place = new RoomData();
		place->sector_type = ESector::kCity;
		place->light = 1;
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
		for (const auto &mob : {first, second}) {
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
		desc.msdp_view_ids.observe(viewer.get(), room);
	}

	void TearDown() override {
		viewer->SetEnemy(nullptr);
		viewer->desc = nullptr;
		viewer->in_room = kNowhere;
		world[room]->people.clear();
		for (const auto &mob : {first, second}) {
			mob->in_room = kNowhere;
			character_list.remove(mob);
		}
		character_list.purge();
		while (world.size() > old_size) {
			delete world.back();
			world.pop_back();
		}
		top_of_world = old_top;
	}

	std::string Target(CharData *mob) {
		return "@" + desc.msdp_view_ids.character(mob);
	}

	CharData *Find(std::string_view name) {
		return target_resolver::FindCharInRoom(viewer.get(), name);
	}
};

TEST_F(MSDP_Targets, NumericAliasesKeepLegacyLookupUntilFirstIssuedId) {
	first->SetCharAliases("волк 123abc");
	second->SetCharAliases("волк 123abc");
	EXPECT_FALSE(msdp::ViewTargetsEnabled(viewer.get()));
	EXPECT_FALSE(msdp::IsViewTarget(viewer.get(), "#123"));
	EXPECT_FALSE(msdp::IsViewTarget(viewer.get(), "@123"));
	EXPECT_EQ(Find("@123"), first.get());
	EXPECT_EQ(Find("2.@123"), second.get());
	EXPECT_EQ(Find("#123"), first.get());
	EXPECT_EQ(Find("#123abc"), first.get());
	EXPECT_EQ(Find("1.#123"), first.get());
	EXPECT_EQ(Find("2.#123"), second.get());
	EXPECT_EQ(Find("0.#123"), nullptr);
	EXPECT_EQ(Find("2.вол"), second.get());
	EXPECT_EQ(FindVictim(viewer.get(), "#123"), first.get());
	EXPECT_EQ(Find("@1"), first.get());  // До выдачи номеров «@1» остаётся началом имени.
	const auto token = Target(second.get());
	ASSERT_TRUE(msdp::ViewTargetsEnabled(viewer.get()));
	EXPECT_TRUE(msdp::IsViewTarget(viewer.get(), "@123"));
	EXPECT_EQ(Find(token), second.get());
	EXPECT_EQ(Find("@123"), nullptr);
	EXPECT_EQ(Find("#123"), first.get());
	EXPECT_EQ(Find("2.#123"), second.get());
	EXPECT_EQ(Find("2.вол"), second.get());
	desc.msdp_view_ids.forget(second.get());
	EXPECT_EQ(Find(token), nullptr);
	EXPECT_EQ(Find("#123"), first.get());
}

TEST_F(MSDP_Targets, ScriptLookupWithoutADescriptorPreservesOrdinalAndScope) {
	first->SetCharAliases("волк 123");
	second->SetCharAliases("волк 123");
	EXPECT_FALSE(msdp::IsViewTarget(nullptr, "@123"));
	EXPECT_FALSE(msdp::IsViewTarget(first.get(), "@123"));
	target_resolver::Query q;
	q.scopes = {target_resolver::Scope::kRoom};
	q.room_override = room;
	q.name = "2.@123";
	q.visible_only = false;
	EXPECT_EQ(target_resolver::ResolveChar(nullptr, q), second.get());
	EXPECT_EQ(target_resolver::ResolveChar(first.get(), q), second.get());
	q.name = "#123";
	const auto found = target_resolver::ResolveChars(nullptr, q);
	ASSERT_EQ(found.size(), 2u);
	EXPECT_EQ(found[0], first.get());
	EXPECT_EQ(found[1], second.get());
}

TEST_F(MSDP_Targets, OwnerSubstitutionRemainsNameOnly) {
	first->set_master(viewer.get());
	first->SetCharAliases("двойник Миролад 123");
	viewer->SetCharAliases("Миролад 123");
	world[room]->people = {first.get(), viewer.get(), second.get()};
	EXPECT_EQ(Find("@1"), viewer.get());
	EXPECT_EQ(Find(".Миролад"), viewer.get());
	const auto token = Target(first.get());
	EXPECT_EQ(Find(token), first.get());
	EXPECT_EQ(Find(".Миролад"), viewer.get());
	first->set_master(nullptr);
}

TEST_F(MSDP_Targets, ExactIdentitySurvivesReorderingWithoutChangingNameOrOrdinal) {
	const auto one = Target(first.get());
	const auto two = Target(second.get());
	ASSERT_NE(one, two);
	EXPECT_EQ(Find("волк"), first.get());
	EXPECT_EQ(Find("2.волк"), second.get());
	EXPECT_EQ(Find("я"), viewer.get());
	EXPECT_EQ(Find(two), second.get());
	world[room]->people = {viewer.get(), second.get(), first.get()};
	EXPECT_EQ(Find(one), first.get());
	EXPECT_EQ(Find(two), second.get());
	EXPECT_EQ(Find("2.волк"), first.get());
	EXPECT_EQ(FindVictim(viewer.get(), one), first.get());
	EXPECT_EQ(Find("1." + one), nullptr);
	EXPECT_EQ(Find("2." + one), nullptr);
	target_resolver::Query global;
	global.scopes = {target_resolver::Scope::kWorld};
	global.name = one;
	EXPECT_EQ(target_resolver::ResolveChar(viewer.get(), global), nullptr);
}

TEST_F(MSDP_Targets, PursuitRequiresSeeingTheSameMobAgain) {
	first->set_uid(2000101);
	second->set_uid(2000102);
	auto &ids = desc.msdp_view_ids;
	const auto wolf = Target(first.get());
	const auto other = Target(second.get());
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, first.get());
	EXPECT_EQ(Find(wolf), nullptr);
	EXPECT_EQ(Find(other), second.get());
	EXPECT_EQ(Target(first.get()), wolf);
	ids.begin(msdp::ViewIds::Scope::kRoom);
	ids.finish(msdp::ViewIds::Scope::kRoom);
	EXPECT_EQ(Find(wolf), nullptr);
	EXPECT_EQ(Target(first.get()), wolf);
	EXPECT_EQ(Find(wolf), first.get());
	AFF_FLAGS(first.get()).set(EAffect::kInvisible);
	EXPECT_EQ(Find(wolf), nullptr);
}

TEST_F(MSDP_Targets, SameZonePreservesOnlyMobNumbersAndOnlyAfterReissue) {
	first->set_uid(2000101);
	auto &ids = desc.msdp_view_ids;
	const auto wolf = Target(first.get());
	auto player = std::make_shared<CharData>();
	player->SetNpcAttribute(false);
	player->in_room = room;
	character_list.push_front(player);
	const auto pc = Target(player.get());
	auto *next = new RoomData();
	next->zone_rn = world[room]->zone_rn;
	world.push_back(next);
	++top_of_world;
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, viewer.get());
	EXPECT_EQ(Find(wolf), nullptr);
	viewer->in_room = first->in_room = player->in_room = top_of_world;
	world[room]->people = {second.get()};
	next->people = {viewer.get(), first.get(), player.get()};
	msdp::NotifyRoom(msdp::RoomEvent::kEnter, viewer.get());
	EXPECT_FALSE(ids.matches(viewer.get(), top_of_world, first.get(), wolf));
	EXPECT_NE(Target(player.get()), pc);
	EXPECT_EQ(Target(first.get()), wolf);
	EXPECT_TRUE(ids.matches(viewer.get(), top_of_world, first.get(), wolf));
	next->people.clear();
	player->in_room = kNowhere;
	character_list.remove(player);
}

TEST_F(MSDP_Targets, ZoneBoundaryWithoutASnapshotStillRetiresTheNumber) {
	first->set_uid(2000101);
	const auto wolf = Target(first.get());
	auto *next = new RoomData();
	next->zone_rn = world[room]->zone_rn + 1;
	world.push_back(next);
	++top_of_world;
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, viewer.get());
	viewer->in_room = top_of_world;
	msdp::NotifyRoom(msdp::RoomEvent::kEnter, viewer.get());
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, viewer.get());
	viewer->in_room = room;
	msdp::NotifyRoom(msdp::RoomEvent::kEnter, viewer.get());
	EXPECT_NE(Target(first.get()), wolf);
	EXPECT_EQ(Find(wolf), nullptr);
}

TEST_F(MSDP_Targets, RemovedMobCannotPassItsNumberToAReplacement) {
	first->set_uid(2000101);
	const auto wolf = Target(first.get());
	desc.msdp_view_ids.forget(first.get());
	first->set_purged(true);
	second->set_uid(first->get_uid());
	EXPECT_NE(Target(second.get()), wolf);
	EXPECT_EQ(Find(wolf), nullptr);
	first->set_purged(false);
}

TEST_F(MSDP_Targets, CleanupRetiresPurgedMobsButKeepsLiveOnes) {
	first->set_uid(2000101);
	second->set_uid(2000102);
	const auto wolf = Target(first.get());
	const auto live = Target(second.get());
	desc.msdp_view_ids.leave_room();
	first->set_purged(true);
	for (int tick = 0; tick < 30; ++tick) {
		desc.msdp_update_room_view();
	}
	first->set_purged(false);
	desc.msdp_view_ids.observe(viewer.get(), room);
	EXPECT_NE(Target(first.get()), wolf);
	EXPECT_EQ(Target(second.get()), live);
	desc.msdp_view_ids.reset();
	desc.msdp_view_ids.observe(viewer.get(), room);
	EXPECT_NE(Target(second.get()), live);
}

TEST_F(MSDP_Targets, InvalidAndRetiredReferencesCannotFallBackToNamesOrCurrentEnemy) {
	const auto target = Target(first.get());
	second->SetCharAliases("волк 0 1 01 12abc 12345");
	viewer->SetEnemy(second.get());
	for (const auto *arg : {"@0", "@01", "@12abc", "@12345", "@18446744073709551616"}) {
		EXPECT_EQ(Find(arg), nullptr) << arg;
		EXPECT_EQ(FindVictim(viewer.get(), arg), nullptr) << arg;
	}
	EXPECT_EQ(FindVictim(viewer.get(), ""), second.get());
	desc.msdp_view_ids.forget(first.get());
	EXPECT_EQ(Find(target), nullptr);
	EXPECT_NE(Target(first.get()), target);
}

TEST_F(MSDP_Targets, ObserverRoomAndSnapshotScopeAreRequired) {
	auto &ids = desc.msdp_view_ids;
	const auto token = Target(first.get());
	EXPECT_TRUE(ids.matches(viewer.get(), room, first.get(), token));
	EXPECT_FALSE(ids.matches(second.get(), room, first.get(), token));
	EXPECT_FALSE(ids.matches(viewer.get(), room + 1, first.get(), token));
	EXPECT_FALSE(ids.matches(viewer.get(), room, second.get(), token));
	EXPECT_FALSE(ids.matches(viewer.get(), room, viewer.get(), "@0"));
	ids.begin(msdp::ViewIds::Scope::kInspection);
	ids.finish(msdp::ViewIds::Scope::kInspection);
	EXPECT_EQ(Find(token), first.get());
	ids.begin(msdp::ViewIds::Scope::kRoom);
	ids.finish(msdp::ViewIds::Scope::kRoom);
	EXPECT_EQ(Find(token), nullptr);
	const auto fresh = Target(first.get());
	ids.observe(viewer.get(), room + 1);
	ids.observe(viewer.get(), room);
	EXPECT_EQ(Find(fresh), nullptr);
}

TEST_F(MSDP_Targets, MissingIdDoesNotEnableTargetSyntaxOrReserveANumber)
{
	const auto& ids = desc.msdp_view_ids;
	EXPECT_TRUE(ids.current_id(viewer.get(), room, first.get()).empty());
	EXPECT_FALSE(ids.matches(viewer.get(), room, first.get(), "@1"));
	EXPECT_FALSE(ids.has_issued_ids());
	EXPECT_FALSE(msdp::IsViewTarget(viewer.get(), "@1"));

	// Первым игрок увидел второго волка. Проверка первого не должна занять номер.
	const auto target = Target(second.get());
	EXPECT_EQ(target, "@1");
	EXPECT_EQ(Find(target), second.get());
	EXPECT_TRUE(ids.current_id(viewer.get(), room, first.get()).empty());
	EXPECT_FALSE(ids.matches(viewer.get(), room, first.get(), target));
	EXPECT_EQ(Target(first.get()), "@2");
}

TEST_F(MSDP_Targets, LookupDuringRoomRefreshDoesNotKeepAnUnseenWolf)
{
	auto& ids = desc.msdp_view_ids;
	const auto old = Target(first.get());
	const auto live = Target(second.get());
	ids.begin(msdp::ViewIds::Scope::kRoom);
	EXPECT_EQ(Target(second.get()), live);

	// До конца осмотра в таблице ещё есть оба волка, но игрок видит только второго.
	EXPECT_TRUE(ids.current_id(viewer.get(), room, first.get()).empty());
	EXPECT_FALSE(ids.matches(viewer.get(), room, first.get(), old));
	EXPECT_EQ(ids.current_id(viewer.get(), room, second.get()), live.substr(1));
	EXPECT_TRUE(ids.matches(viewer.get(), room, second.get(), live));
	ids.finish(msdp::ViewIds::Scope::kRoom);

	EXPECT_TRUE(ids.current_id(viewer.get(), room, first.get()).empty());
	EXPECT_EQ(Find(old), nullptr);
	EXPECT_EQ(Find(live), second.get());
	const auto fresh = Target(first.get());
	EXPECT_NE(fresh, old);
	EXPECT_EQ(Find(old), nullptr);
	EXPECT_EQ(Find(fresh), first.get());
}

TEST_F(MSDP_Targets, MatchUsesExactlyTheSuppliedRange)
{
	const auto& ids = desc.msdp_view_ids;
	const auto target = Target(first.get());
	const auto command = target + "0";
	const std::string_view word(command.data(), target.size());
	EXPECT_TRUE(ids.matches(viewer.get(), room, first.get(), word));
	EXPECT_FALSE(ids.matches(viewer.get(), room, first.get(), command));
	EXPECT_FALSE(ids.matches(viewer.get(), room, first.get(), target.substr(1)));
	EXPECT_FALSE(ids.matches(viewer.get(), room, first.get(), "@0" + target.substr(1)));
	EXPECT_FALSE(ids.matches(viewer.get(), room, first.get(), target + "волк"));
	EXPECT_EQ(ids.current_id(viewer.get(), room, first.get()), target.substr(1));
}

TEST_F(MSDP_Targets, ExplicitTargetStillObeysVisibilityAndQueryPredicate) {
	const auto target = Target(first.get());
	ASSERT_EQ(Find(target), first.get());
	target_resolver::Query q;
	q.scopes = {target_resolver::Scope::kRoom};
	q.name = target;
	q.char_predicate = [](CharData *) { return false; };
	EXPECT_EQ(target_resolver::ResolveChar(viewer.get(), q), nullptr);
	AFF_FLAGS(first.get()).set(EAffect::kInvisible);
	EXPECT_EQ(Find(target), nullptr);
}

TEST_F(MSDP_Targets, ALeftRoomOrNonPlayingDescriptorCannotUseThePreviousReference) {
	const auto token = Target(first.get());
	ASSERT_TRUE(msdp::MatchesViewTarget(viewer.get(), first.get(), token));
	desc.state = EConState::kGetName;
	EXPECT_FALSE(msdp::MatchesViewTarget(viewer.get(), first.get(), token));
	desc.state = EConState::kPlaying;
	first->in_room = kNowhere;
	EXPECT_FALSE(msdp::MatchesViewTarget(viewer.get(), first.get(), token));
	first->in_room = room;
	AFF_FLAGS(viewer.get()).set(EAffect::kBlind);
	EXPECT_FALSE(msdp::MatchesViewTarget(viewer.get(), first.get(), token));
}

TEST_F(MSDP_Targets, TokensWithoutLiveOwnershipCannotSelectAnotherEntity) {
	auto &ids = desc.msdp_view_ids;
	auto detached = std::make_shared<CharData>();
	const auto before = Target(detached.get());
	EXPECT_FALSE(ids.matches(viewer.get(), room, detached.get(), before));
	// Оставляем объект по тому же адресу, но убираем его из реестра.
	CharData::shared_ptr borrowed(detached.get(), [](CharData *) {});
	character_list.push_front(borrowed);
	const auto after = Target(detached.get());
	EXPECT_NE(before, after);
	EXPECT_TRUE(ids.matches(viewer.get(), room, detached.get(), after));
	character_list.remove(borrowed);
	character_list.purge();
	borrowed.reset();
	EXPECT_FALSE(ids.matches(viewer.get(), room, detached.get(), after));
}

class MSDP_CharacterView : public MSDP_Targets {
 protected:
	struct Row {
		std::string token;
		std::string type;
	};

	void SetUp() override {
		MSDP_Targets::SetUp();
		desc.msdp_support(true);
		world[room]->description_num = GlobalObjects::descriptions().add("Room");
	}

	// Берём номер из ответа сервера, чтобы сам тест не выдал его цели.
	std::vector<Row> Snapshot() {
		std::stringstream out;
		msdp::StreamSender(out).send(msdp::RoomViewReporter::create(&desc));
		const auto wire = out.str();
		EXPECT_EQ(wire.find("\1SELECTOR\2"), std::string::npos);
		auto pos = wire.find("\1CHARACTERS\2\5");
		const auto end = wire.find("\1OBJECTS\2\5", pos);
		if (pos == std::string::npos || end == std::string::npos) {
			ADD_FAILURE() << "No ROOM_VIEW character array";
			return {};
		}
		std::vector<Row> rows;
		while ((pos = wire.find("\2\3", pos)) < end) {
			const auto close = wire.find('\4', pos);
			if (close >= end) {
				ADD_FAILURE() << "Incomplete character table";
				return {};
			}
			const auto field = [&](std::string_view marker) -> std::string {
				auto begin = wire.find(marker, pos);
				if (begin >= close) {
					return {};
				}
				begin += marker.size();
				return wire.substr(begin, wire.find_first_of("\1\4", begin) - begin);
			};
			EXPECT_GE(wire.find("\1KEYWORD\2", pos), close);
			EXPECT_GE(wire.find("\1FULL_DESCRIPTION\2", pos), close);
			rows.push_back({"@" + field("\1ID\2"), field("\1TYPE\2")});
			pos = close + 1;
		}
		return rows;
	}

	std::string Command(const std::string &command, const std::string &value) {
		std::string request{char(IAC), char(SB), msdp::constants::TELOPT_MSDP, msdp::MSDP_VAR};
		request += command;
		request += msdp::MSDP_VAL;
		request += value;
		request += char(IAC);
		request += char(SE);
		desc.pending_output.clear();
		EXPECT_EQ(msdp::handle_conversation(&desc, request.data(), request.size()), request.size());
		return desc.pending_output;
	}

	std::string Request(const std::string &id) {
		const auto response = msdp::CharacterView(&desc, id);
		if (!response) {
			return {};
		}
		std::string wire(response->required_size(), '\0');
		response->serialize(wire.data(), wire.size());
		EXPECT_EQ(response->name(), "CHARACTER_VIEW");
		return wire;
	}

	void ExpectTarget(const Row &row, CharData *mob) {
		EXPECT_EQ(row.type, "NPC");
		ASSERT_GT(row.token.size(), 1u);
		EXPECT_EQ(Find(row.token), mob) << row.token;
	}
};

TEST_F(MSDP_CharacterView, DescriptionIsACommandAndCannotBeSubscribedOrReplayed) {
	first->player_data.description = "Светлая полоса на спине.";
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	const auto id = rows.front().token.substr(1);
	EXPECT_NE(Command("LIST", "COMMANDS").find("CHARACTER_VIEW"), std::string::npos);
	const auto variables = Command("LIST", "REPORTABLE_VARIABLES");
	EXPECT_NE(variables.find("ROOM_VIEW"), std::string::npos);
	EXPECT_EQ(variables.find("CHARACTER_VIEW"), std::string::npos);
	EXPECT_TRUE(Command("REPORT", "CHARACTER_VIEW").empty());
	EXPECT_FALSE(desc.msdp_subscribed("CHARACTER_VIEW"));
	const auto reply = Command("CHARACTER_VIEW", id);
	const auto pos = reply.find("\1CHARACTER_VIEW\2");
	ASSERT_NE(pos, std::string::npos);
	EXPECT_EQ(reply.find("\1CHARACTER_VIEW\2", pos + 1), std::string::npos);
	EXPECT_NE(reply.find("\1STATUS\2OK"), std::string::npos);
	EXPECT_NE(reply.find("\1ID\2" + id + "\1"), std::string::npos);
	EXPECT_NE(reply.find("\1FULL_DESCRIPTION\2Светлая полоса на спине."), std::string::npos);
	EXPECT_TRUE(Command("SEND", "CHARACTER_VIEW").empty());
	EXPECT_TRUE(Command("SEND", "ROOM_EVENT").empty());
	EXPECT_NE(Command("REPORT", "ROOM_VIEW").find("CHARACTERS"), std::string::npos);
	EXPECT_TRUE(desc.msdp_subscribed("ROOM_VIEW"));
	EXPECT_TRUE(Command("UNREPORT", "ROOM_VIEW").empty());
	EXPECT_FALSE(desc.msdp_subscribed("ROOM_VIEW"));
}

TEST_F(MSDP_CharacterView, InvalidRequestAndDepartedTargetNeverExposeDescription) {
	first->player_data.description = "Шрам над глазом.";
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	const auto id = rows.front().token.substr(1);
	const auto invalid = Command("CHARACTER_VIEW", "\5\2" + id + "\6");
	EXPECT_NE(invalid.find("INVALID_ID"), std::string::npos);
	EXPECT_EQ(invalid.find("FULL_DESCRIPTION"), std::string::npos);
	EXPECT_NE(Command("CHARACTER_VIEW", id).find("Шрам над глазом."), std::string::npos);
	world[room]->people.remove(first.get());
	first->in_room = kNowhere;
	const auto gone = Command("CHARACTER_VIEW", id);
	EXPECT_NE(gone.find("UNAVAILABLE"), std::string::npos);
	EXPECT_EQ(gone.find("FULL_DESCRIPTION"), std::string::npos);
	EXPECT_EQ(gone.find("NAME"), std::string::npos);
	EXPECT_EQ(Find(rows[0].token), nullptr);
	EXPECT_EQ(Find(rows[1].token), second.get());
	viewer->desc = nullptr;
	EXPECT_TRUE(Command("CHARACTER_VIEW", id).empty());
	viewer->desc = &desc;
}

TEST_F(MSDP_CharacterView, WireRequestsShareTheLimitAcrossRoomResubscriptions) {
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	const auto id = rows.front().token.substr(1);
	for (int attempt = 0; attempt < 4; ++attempt) {
		EXPECT_NE(Command("CHARACTER_VIEW", id).find("STATUS\2OK"), std::string::npos);
	}
	Command("REPORT", "ROOM_VIEW");
	Command("UNREPORT", "ROOM_VIEW");
	const auto limited = Command("CHARACTER_VIEW", id);
	EXPECT_NE(limited.find("RATE_LIMITED"), std::string::npos);
	EXPECT_EQ(limited.find("FULL_DESCRIPTION"), std::string::npos);
	EXPECT_TRUE(Command("CHARACTER_VIEW", id).empty());
}

TEST_F(MSDP_CharacterView, RoomEventsRetireTheExactActorEvenIfNowHidden) {
	first->set_uid(2000101);
	second->set_uid(2000102);
	Command("REPORT", "ROOM_EVENT");
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	const auto actor = "\1ACTOR_ID\2" + rows[0].token.substr(1) + "\1";
	desc.pending_output.clear();
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, first.get());
	EXPECT_NE(desc.pending_output.find("TYPE\2LEAVE" + actor), std::string::npos);
	EXPECT_EQ(Find(rows[0].token), nullptr);
	EXPECT_EQ(Find(rows[1].token), second.get());
	desc.pending_output.clear();
	msdp::NotifyRoom(msdp::RoomEvent::kEnter, first.get());
	EXPECT_NE(desc.pending_output.find("TYPE\2ENTER" + actor), std::string::npos);
	EXPECT_EQ(Find(rows[0].token), first.get());
	desc.pending_output.clear();
	AFF_FLAGS(first.get()).set(EAffect::kInvisible);
	msdp::NotifyRoom(msdp::RoomEvent::kLeave, first.get());
	msdp::NotifyRoom(msdp::RoomEvent::kEnter, first.get());
	EXPECT_TRUE(desc.pending_output.empty());
	AFF_FLAGS(first.get()).unset(EAffect::kInvisible);
	EXPECT_EQ(Find(rows[0].token), nullptr);
	EXPECT_EQ(Find(rows[1].token), second.get());
}

TEST_F(MSDP_CharacterView, LocalIdsDoNotSearchGlobalRegistriesOrAnotherRoom) {
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	using target_resolver::Scope;
	target_resolver::Query query;
	query.name = rows.back().token;
	query.scopes = {Scope::kWorld, Scope::kOnlinePcs, Scope::kRnum};
	EXPECT_TRUE(target_resolver::ResolveChars(viewer.get(), query).empty());
	EXPECT_EQ(target_resolver::ResolveChar(viewer.get(), query), nullptr);
	query.scopes.push_back(Scope::kRoom);
	EXPECT_EQ(target_resolver::ResolveChar(viewer.get(), query), second.get());
	world[room]->people.remove(second.get());
	second->in_room = kNowhere;
	EXPECT_TRUE(target_resolver::ResolveChars(viewer.get(), query).empty());
	EXPECT_EQ(target_resolver::FindCharInWorld(viewer.get(), *query.name), nullptr);
	EXPECT_EQ(Find("волк"), first.get());
}

TEST_F(MSDP_CharacterView, FullDescriptionKeepsLinesAndRemovesColorAndProtocolMarkers) {
	first->player_data.description = "&GСерый мех.&n\r\nНа ухе\1шрам.\r\n";
	second->player_data.description.clear();
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	const auto id = rows[0].token.substr(1);
	const auto answer = Request(id);
	EXPECT_NE(answer.find("\1STATUS\2OK"), std::string::npos);
	EXPECT_NE(answer.find("\1ID\2" + id), std::string::npos);
	EXPECT_NE(answer.find("\1FULL_DESCRIPTION\2Серый мех.\r\nНа ухе шрам."), std::string::npos);
	EXPECT_NE(Request(rows[1].token.substr(1)).find("\1FULL_DESCRIPTION\2\1"), std::string::npos);
	first->player_data.description = "Другая внешность.";
	EXPECT_NE(Request(id).find("Другая внешность."), std::string::npos);
}

TEST_F(MSDP_CharacterView, RechecksSightWithoutWaitingForNewSnapshot) {
	first->player_data.description = "Скрытая метка";
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	const auto id = rows[0].token.substr(1);
	AFF_FLAGS(first.get()).set(EAffect::kInvisible);
	const auto hidden = Request(id);
	AFF_FLAGS(first.get()).unset(EAffect::kInvisible);
	EXPECT_NE(hidden.find("\1STATUS\2UNAVAILABLE"), std::string::npos);
	EXPECT_EQ(hidden.find("\1NAME\2"), std::string::npos);
	EXPECT_EQ(hidden.find("\1FULL_DESCRIPTION\2"), std::string::npos);
	EXPECT_EQ(hidden.find("Скрытая метка"), std::string::npos);
	viewer->SetPosition(EPosition::kSleep);
	EXPECT_NE(Request(id).find("UNAVAILABLE"), std::string::npos);
	viewer->SetPosition(EPosition::kStand);
	EXPECT_NE(Request(id).find("Скрытая метка"), std::string::npos);
	desc.msdp_view_ids.leave_room();
	EXPECT_NE(Request(id).find("UNAVAILABLE"), std::string::npos);
}

TEST_F(MSDP_CharacterView, DoesNotIssueIdsOrAnswerOutsidePlay) {
	EXPECT_NE(Request("1").find("UNAVAILABLE"), std::string::npos);
	EXPECT_FALSE(desc.msdp_view_ids.has_issued_ids());
	desc.msdp_support(false);
	EXPECT_TRUE(Request("1").empty());
	desc.msdp_support(true);
	desc.state = EConState::kGetName;
	EXPECT_TRUE(Request("1").empty());
	desc.state = EConState::kPlaying;
}

TEST_F(MSDP_CharacterView, InvalidIdsCountAndResubscriptionDoesNotRefill) {
	for (const auto *id : {"0", "01", "@1", "18446744073709551616"}) {
		EXPECT_NE(Request(id).find("INVALID_ID"), std::string::npos);
	}
	desc.msdp_support(false);
	desc.msdp_support(true);
	EXPECT_NE(Request("1").find("RATE_LIMITED"), std::string::npos);
	EXPECT_TRUE(Request("1").empty());
}

TEST(MSDP_CharacterViewRate, SlidingSecondIsIndependentPerConnection) {
	using Limit = msdp::CharacterViewLimit;
	using Decision = Limit::Decision;
	using namespace std::chrono_literals;
	Limit first;
	Limit second;
	const Limit::Clock::time_point start{};
	for (int i = 0; i < 4; ++i) {
		EXPECT_EQ(first.consume(start + i * 100ms), Decision::kAllow);
	}
	EXPECT_EQ(first.consume(start + 400ms), Decision::kNotify);
	EXPECT_EQ(first.consume(start + 999ms), Decision::kDrop);
	EXPECT_EQ(second.consume(start + 999ms), Decision::kAllow);
	EXPECT_EQ(first.consume(start + 1s), Decision::kAllow);
	EXPECT_EQ(first.consume(start + 1099ms), Decision::kNotify);
	EXPECT_EQ(first.consume(start + 1100ms), Decision::kAllow);
}

TEST_F(MSDP_CharacterView, GuardAndAssistantRemainSelectableByAliasAndId) {
	first->set_name("помощник начальника стражи");
	first->SetCharAliases("помощник начальника стражи");
	second->set_name("начальник стражи");
	second->SetCharAliases("начальник стражи");
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	EXPECT_EQ(Find("начальник"), first.get());
	EXPECT_EQ(Find("!начальника!"), first.get());
	EXPECT_EQ(Find("!начальник!"), second.get());
	EXPECT_EQ(Find("2.!начальник!"), nullptr);
	ExpectTarget(rows[0], first.get());
	ExpectTarget(rows[1], second.get());
}

TEST_F(MSDP_CharacterView, Room38986UsesFullAliasesInsteadOfAnAbbreviatedMapKey) {
	first->set_name("старый бобер");
	first->SetCharAliases("старый бобер");
	second->set_name("маленький бобер");
	second->SetCharAliases("маленький бобер");
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	EXPECT_EQ(Find("боб"), first.get());
	EXPECT_EQ(Find("!боб!"), nullptr);
	EXPECT_EQ(Find("2.!бобер!"), second.get());
	ExpectTarget(rows[0], first.get());
	ExpectTarget(rows[1], second.get());
}

TEST_F(MSDP_CharacterView, SharedNounDoesNotRestrictOtherAliases) {
	first->set_name("белый волк");
	first->SetCharAliases("белый волк");
	second->set_name("серый волк");
	second->SetCharAliases("серый волк");
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	EXPECT_EQ(Find("1.волк"), first.get());
	EXPECT_EQ(Find("1.серый"), second.get());
	EXPECT_EQ(Find("сер"), second.get());
	EXPECT_EQ(Find("2.серый"), nullptr);
	ExpectTarget(rows[0], first.get());
	ExpectTarget(rows[1], second.get());
}

TEST_F(MSDP_CharacterView, OrdinalsFollowRoomOrderButIdsFollowWolves) {
	const auto before = Snapshot();
	ASSERT_EQ(before.size(), 2u);
	EXPECT_EQ(Find("1.волк"), first.get());
	EXPECT_EQ(Find("2.волк"), second.get());
	ExpectTarget(before[0], first.get());
	ExpectTarget(before[1], second.get());
	world[room]->people = {viewer.get(), second.get(), first.get()};
	const auto after = Snapshot();
	ASSERT_EQ(after.size(), 2u);
	EXPECT_EQ(Find("1.волк"), second.get());
	EXPECT_EQ(Find("2.волк"), first.get());
	EXPECT_EQ(after[0].token, before[1].token);
	EXPECT_EQ(after[1].token, before[0].token);
	ExpectTarget(after[0], second.get());
	ExpectTarget(after[1], first.get());
	world[room]->people.remove(second.get());
	second->in_room = kNowhere;
	const auto alone = Snapshot();
	ASSERT_EQ(alone.size(), 1u);
	EXPECT_EQ(Find("1.волк"), first.get());
	EXPECT_EQ(alone[0].token, before[0].token);
	ExpectTarget(alone[0], first.get());
	EXPECT_EQ(Find(before[1].token), nullptr);
}

TEST_F(MSDP_CharacterView, InvisibleWolfDoesNotAffectVisibleOrdinal) {
	const auto both = Snapshot();
	ASSERT_EQ(both.size(), 2u);
	AFF_FLAGS(first.get()).set(EAffect::kInvisible);
	const auto visible = Snapshot();
	ASSERT_EQ(visible.size(), 1u);
	EXPECT_EQ(Find("1.волк"), second.get());
	EXPECT_EQ(visible[0].token, both[1].token);
	ExpectTarget(visible[0], second.get());
	AFF_FLAGS(first.get()).unset(EAffect::kInvisible);
	EXPECT_EQ(Find(both[0].token), nullptr);
}

TEST_F(MSDP_CharacterView, RealAliasCanDifferFromDisplayName) {
	first->set_name("седой незнакомец");
	first->SetCharAliases("отшельник");
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	EXPECT_EQ(Find("отшельник"), first.get());
	ExpectTarget(rows[0], first.get());
}

TEST_F(MSDP_CharacterView, UseIdWhenANameWouldRedirectToTheOwner) {
	first->set_name("Миролад");
	first->SetCharAliases("Миролад");
	first->set_master(viewer.get());
	const auto rows = Snapshot();
	EXPECT_EQ(Find("2.миролад"), viewer.get());
	first->set_master(nullptr);
	ASSERT_EQ(rows.size(), 2u);
	ExpectTarget(rows[0], first.get());
}

TEST_F(MSDP_CharacterView, IdsRemainUsableWithUnusualAliases) {
	first->SetCharAliases("волк;ю @2 коршун");
	second->SetCharAliases("рысь;ю @1");
	const auto rows = Snapshot();
	ASSERT_EQ(rows.size(), 2u);
	EXPECT_EQ(Find(rows[0].token), first.get());
	EXPECT_EQ(Find(rows[1].token), second.get());
}

TEST_F(MSDP_CharacterView, DefaultAppearanceAtHeightAndWeightBoundaries) {
	struct Example {
		EGender sex;
		ubyte height;
		ubyte weight;
		const char *appearance;
	};
	const Example examples[] = {
		{EGender::kFemale, 151, 140, "маленькая плотная дамочка"},
		{EGender::kFemale, 151, 125, "маленькая женщина"},
		{EGender::kFemale, 151, 124, "миниатюрная дамочка"},
		{EGender::kFemale, 152, 145, "невысокая плотная мадам"},
		{EGender::kFemale, 159, 130, "невысокая женщина"},
		{EGender::kFemale, 159, 129, "изящная леди"},
		{EGender::kFemale, 160, 145, "среднего роста женщина"},
		{EGender::kFemale, 165, 144, "среднего роста изящная красавица"},
		{EGender::kFemale, 166, 150, "высокая дородная баба"},
		{EGender::kFemale, 175, 135, "высокая стройная женщина"},
		{EGender::kFemale, 175, 134, "высокая изящная женщина"},
		{EGender::kFemale, 176, 155, "очень высокая крупная дама"},
		{EGender::kFemale, 176, 140, "очень высокая стройная женщина"},
		{EGender::kFemale, 176, 139, "очень высокая худощавая женщина"},
		{EGender::kMale, 165, 170, "маленький, похожий на колобок, мужчина"},
		{EGender::kMale, 165, 150, "маленький плотный мужчина"},
		{EGender::kMale, 165, 149, "маленький плюгавенький мужичонка"},
		{EGender::kMale, 166, 175, "невысокий коренастый крепыш"},
		{EGender::kMale, 175, 160, "невысокий крепкий мужчина"},
		{EGender::kMale, 175, 159, "невысокий худощавый мужчина"},
		{EGender::kMale, 176, 180, "среднего роста коренастый мужчина"},
		{EGender::kMale, 185, 165, "среднего роста крепкий мужчина"},
		{EGender::kMale, 185, 164, "среднего роста худощавый мужчина"},
		{EGender::kMale, 186, 185, "высокий крупный мужчина"},
		{EGender::kMale, 195, 170, "высокий стройный мужчина"},
		{EGender::kMale, 195, 169, "длинный, худощавый мужчина"},
		{EGender::kMale, 196, 190, "огромный мужик"},
		{EGender::kMale, 196, 180, "очень высокий, крупный амбал"},
		{EGender::kMale, 196, 179, "длиннющий, похожий на жердь мужчина"}
	};
	for (const auto &example : examples) {
		SCOPED_TRACE(example.appearance);
		viewer->set_sex(example.sex);
		viewer->set_height(example.height);
		viewer->set_weight(example.weight);
		EXPECT_EQ(sight::CharacterDescription(viewer.get()), std::string("Это ") + example.appearance + ".\r\n");
	}
}

TEST_F(MSDP_CharacterView, PlayerAndNpcsShareOrdinalOrder) {
	DescriptorData other;
	auto player = std::make_shared<CharData>();
	player->player_specials = std::make_shared<player_special_data>();
	player->desc = &other;
	player->in_room = room;
	player->set_name("Волк");
	player->SetCharAliases("Волк");
	character_list.push_front(player);
	world[room]->people.push_front(player.get());
	const auto rows = Snapshot();
	if (rows.size() == 3u) {
		EXPECT_EQ(rows[0].type, "PLAYER");
		const auto id = rows[0].token.substr(1);
		player->set_sex(EGender::kFemale);
		player->set_height(151);
		player->set_weight(125);
		// Осмотр отправляет сообщение обоим игрокам.
		for (auto *connection : {&desc, &other}) {
			connection->output = connection->small_outbuf;
			connection->bufspace = kSmallBufsize - 1;
			connection->bufptr = 0;
			*connection->output = '\0';
		}
		auto target = rows[0].token;
		sight::look_at_target(viewer.get(), target.data(), kScmdLook);
		EXPECT_NE(std::string(desc.output).find("Это маленькая женщина."), std::string::npos);
		EXPECT_NE(Command("CHARACTER_VIEW", id).find("\1FULL_DESCRIPTION\2Это маленькая женщина."), std::string::npos);
		player->player_data.description = "На щеке шрам.\r\n";
		EXPECT_NE(Request(id).find("\1FULL_DESCRIPTION\2На щеке шрам."), std::string::npos);
		EXPECT_EQ(Find("2.!волк!"), first.get());
		EXPECT_EQ(Find("3.!волк!"), second.get());
		ExpectTarget(rows[1], first.get());
		ExpectTarget(rows[2], second.get());
	}
	world[room]->people.remove(player.get());
	character_list.remove(player);
	player->desc = nullptr;
	player->in_room = kNowhere;
	EXPECT_EQ(rows.size(), 3u);
}

}  // namespace msdp_target_tests
