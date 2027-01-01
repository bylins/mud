#include <gtest/gtest.h>
#include <string_view>
#include <utility>

#include "engine/core/heartbeat.h"
#include "engine/db/db.h"
#include "engine/db/global_objects.h"
#include "engine/db/obj_prototypes.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/network/msdp/msdp.h"
#include "engine/network/msdp/msdp_books.h"
#include "engine/network/msdp/msdp_constants.h"
#include "engine/network/msdp/msdp_parser.h"
#include "engine/network/telnet.h"
#include "engine/ui/cmd/do_memorize.h"
#include "engine/ui/cmd/do_skills.h"
#include "engine/ui/cmd/do_spells.h"
#include "gameplay/abilities/timed_abilities.h"
#include "gameplay/mechanics/magic_item.h"
#include "gameplay/mechanics/mem_queue.h"
#include "gameplay/mechanics/rune_spells.h"
#include "utils/parser_wrapper.h"

namespace {
class MSDP_Books : public ::testing::Test
{
 protected:
	static constexpr auto cure = ESpell::kCureLight;
	static constexpr auto light = ESpell::kCreateLight;
	const size_t old_size = world.size();
	const RoomRnum old_top = top_of_world;
	DescriptorData desc;
	CharData::shared_ptr player = std::make_shared<CharData>();
	CharData* ch = player.get();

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

	int old_gain = 0;

	void SetUp() override
	{
		if (world.empty())
		{
			world.push_back(new RoomData());
		}
		auto* room = new RoomData();
		room->sector_type = ESector::kCity;
		room->light = 1;
		world.push_back(room);
		top_of_world = static_cast<RoomRnum>(world.size() - 1);
		ch->in_room = top_of_world;
		ch->player_specials = std::make_shared<player_special_data>();
		ch->SetNpcAttribute(false);
		ch->SetPosition(EPosition::kStand);
		ch->set_class(ECharClass::kSorcerer);
		ch->set_level(30);
		ch->set_int(22);
		ch->set_wis(22);
		old_gain = std::exchange(int_app[GetRealInt(ch)].mana_per_tic, 60);
		ch->desc = &desc;
		desc.character = player;
		desc.keytable = kCodePageUTF8;
		desc.state = EConState::kPlaying;
		desc.output = desc.small_outbuf;
		desc.bufspace = kSmallBufsize - 1;
		desc.bufptr = 0;
		*desc.output = '\0';
		desc.msdp_support(true);
		GET_SPELL_TYPE(ch, cure) = ESpellType::kKnow;
		GET_SPELL_MEM(ch, cure) = 1;
	}

	void TearDown() override
	{
		int_app[GetRealInt(ch)].mana_per_tic = old_gain;
		ch->desc = nullptr;
		ch->in_room = kNowhere;
		while (world.size() > old_size)
		{
			delete world.back();
			world.pop_back();
		}
		top_of_world = old_top;
	}

	std::string Request(const std::string& command, const std::string& name = "SPELLBOOK")
	{
		std::string packet{char(IAC), char(SB), msdp::constants::TELOPT_MSDP, msdp::MSDP_VAR};
		packet += command + msdp::MSDP_VAL + name + char(IAC) + char(SE);
		EXPECT_EQ(msdp::handle_conversation(&desc, packet.data(), packet.size()), packet.size());
		return std::exchange(desc.pending_output, {});
	}

	std::string Tick()
	{
		msdp::UpdateBooks(&desc);
		return std::exchange(desc.pending_output, {});
	}

	static std::string SpellId(ESpell id)
	{
		return "SPELL_ID\2" + std::to_string(to_underlying(id));
	}
};

TEST_F(MSDP_Books, SendsOneSnapshotAndOnlyActualChanges)
{
	const auto list = Request("LIST", "REPORTABLE_VARIABLES");
	EXPECT_NE(list.find("SPELLBOOK"), std::string::npos);
	EXPECT_NE(list.find("SKILLS"), std::string::npos);
	const auto first = Request("SEND");
	EXPECT_NE(first.find("REV\2" "1"), std::string::npos);
	EXPECT_NE(first.find("FULL\2" "1"), std::string::npos);
	EXPECT_NE(first.find("CASTS_LEFT\2" "1"), std::string::npos);
	EXPECT_NE(first.find(SpellId(cure)), std::string::npos);
	EXPECT_EQ(first.find(SpellId(light)), std::string::npos);
	EXPECT_EQ(Request("REPORT"), first);
	EXPECT_EQ(Request("SEND"), first);
	EXPECT_TRUE(Tick().empty());

	GET_SPELL_MEM(ch, cure) = 0;
	const auto spent = Tick();
	EXPECT_NE(spent.find("FULL\2" "0"), std::string::npos);
	EXPECT_NE(spent.find("REV\2" "2"), std::string::npos);
	EXPECT_NE(spent.find("CASTS_LEFT\2" "0"), std::string::npos);
	EXPECT_NE(spent.find("NO_CASTS"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
	GET_SPELL_TYPE(ch, light) = ESpellType::kTemp;
	const auto learned = Tick();
	EXPECT_EQ(learned.find(SpellId(cure)), std::string::npos);
	EXPECT_NE(learned.find(SpellId(light)), std::string::npos);
	GET_SPELL_TYPE(ch, light) = 0;
	const auto forgotten = Tick();
	EXPECT_LT(forgotten.find("REMOVED"), forgotten.find(SpellId(light)));
	EXPECT_NE(forgotten.find(SpellId(light)), std::string::npos);
}

TEST_F(MSDP_Books, KeepsQueueOrderAndObservesPauseAndCompletion)
{
	GET_SPELL_TYPE(ch, light) = ESpellType::kKnow;
	GET_SPELL_MEM(ch, cure) = 0;
	for (const auto id : {cure, cure, light, cure})
	{
		MemQ_remember(ch, id);
	}
	const auto order = MemorizationOrder(ch);
	ASSERT_EQ(order.size(), 3u);
	EXPECT_EQ(order.front(), std::make_pair(cure, 2));
	EXPECT_EQ(order.back(), std::make_pair(cure, 1));
	auto* head = ch->mem_queue.queue;
	const auto full = Request("REPORT");
	ASSERT_NE(full.find("QUEUE"), std::string::npos);
	const auto queue = full.substr(full.find("QUEUE"));
	EXPECT_NE(queue.find("COUNT\2" "2"), std::string::npos);
	EXPECT_LT(queue.find(SpellId(cure)), queue.find(SpellId(light)));
	EXPECT_LT(queue.find(SpellId(light)), queue.rfind(SpellId(cure)));
	EXPECT_NE(queue.find("FREE_SLOTS"), std::string::npos);
	EXPECT_NE(queue.find("NEXT_READY_SEC"), std::string::npos);
	EXPECT_EQ(ch->mem_queue.queue, head);
	EXPECT_TRUE(Tick().empty());
	ch->char_specials.saved.affected_by.set(EAffect::kBlind);
	const auto paused = Tick();
	EXPECT_NE(paused.find("PAUSED\2" "1"), std::string::npos);
	EXPECT_EQ(paused.find("NEXT_READY_SEC"), std::string::npos);
	ch->char_specials.saved.affected_by.unset(EAffect::kBlind);
	const auto resumed = Tick();
	EXPECT_NE(resumed.find("PAUSED\2" "0"), std::string::npos);
	EXPECT_NE(resumed.find("NEXT_READY_SEC"), std::string::npos);
	ch->mem_queue.stored = CalcSpellManacost(ch, cure);
	++GET_SPELL_MEM(ch, MemQ_learn(ch));
	const auto learned = Tick();
	EXPECT_NE(learned.find("CASTS_LEFT\2" "1"), std::string::npos);
	EXPECT_EQ(learned.find("COUNT\2" "2"), std::string::npos);
	std::swap(ch->mem_queue.queue->spell_id, ch->mem_queue.queue->next->spell_id);
	const auto moved = Tick();
	EXPECT_LT(moved.find(SpellId(light)), moved.find(SpellId(cure)));
	ch->mem_queue.Clear();
	const auto empty = Tick();
	EXPECT_NE(empty.find("QUEUE"), std::string::npos);
	EXPECT_EQ(empty.find("NEXT_READY_SEC"), std::string::npos);
}

TEST_F(MSDP_Books, FiltersHiddenSkillsAndReportsTraining)
{
	SetSkill(ch, ESkill::kReligion, 50);
	SetSkill(ch, ESkill::kPunch, 10);
	ch->real_abils.Feats.set(to_underlying(EFeat::kSpellSubstitute));
	const auto first = Request("REPORT", "SKILLS");
	EXPECT_NE(first.find("KIND\2SKILL"), std::string::npos);
	EXPECT_NE(first.find("KIND\2FEAT"), std::string::npos);
	EXPECT_NE(first.find("RANK\2" "10\4"), std::string::npos);
	EXPECT_EQ(first.find("ID\2" + std::to_string(to_underlying(ESkill::kReligion)) + "\1"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
	SetSkill(ch, ESkill::kPunch, 90);
	const auto trained = Tick();
	EXPECT_NE(trained.find("RANK\2" "90\4"), std::string::npos);
	EXPECT_EQ(trained.find("FEAT"), std::string::npos);
	EXPECT_EQ(trained.find("SPELLBOOK"), std::string::npos);
}

TEST_F(MSDP_Books, SkillPenaltyHidesNonPositiveRanksInTextAndBook)
{
	const auto id = ESkill::kPunch;
	const auto key = "KIND\2SKILL\1ID\2" + std::to_string(to_underlying(id));
	const std::string name = MUD::Skill(id).GetName();
	SetSkill(ch, id, 10);
	ASSERT_NE(Request("REPORT", "SKILLS").find(key + "\1"), std::string::npos);
	ch->SetAddSkill(id, -11);
	ASSERT_LT(GetSkill(ch, id), 0);
	EXPECT_NE(Tick().find(key + "\4"), std::string::npos);
	DisplaySkills(ch, ch, name.c_str());
	const std::string hidden(desc.output);
	EXPECT_EQ(hidden.find(name), std::string::npos);
	EXPECT_EQ(hidden.find("!Ошибка!"), std::string::npos);
	ch->SetAddSkill(id, 1);
	EXPECT_TRUE(Tick().empty());
	ch->SetAddSkill(id, 7);
	const auto restored = Tick();
	EXPECT_NE(restored.find(key + "\1NAME\2" + name + "\1RANK\2" "7\4"), std::string::npos);
	const auto start = desc.bufptr;
	DisplaySkills(ch, ch, name.c_str());
	const std::string text(desc.output + start);
	EXPECT_NE(text.find(name), std::string::npos);
	EXPECT_NE(text.find(" 7 ("), std::string::npos);
}

TEST_F(MSDP_Books, SkillAndFeatWithTheSameNumberChangeIndependently)
{
	const auto skill = ESkill::kRiding;
	const auto feat = EFeat::kLightWalk;
	ASSERT_EQ(to_underlying(skill), to_underlying(feat));
	const auto number = std::to_string(to_underlying(skill));
	const auto skill_key = "KIND\2SKILL\1ID\2" + number;
	const auto feat_key = "KIND\2FEAT\1ID\2" + number;
	SetSkill(ch, skill, 30);
	ch->real_abils.Feats.set(to_underlying(feat));
	const auto first = Request("REPORT", "SKILLS");
	ASSERT_NE(first.find(skill_key + "\1"), std::string::npos);
	ASSERT_NE(first.find(feat_key + "\1"), std::string::npos);
	ch->real_abils.Feats.reset(to_underlying(feat));
	SetSkill(ch, skill, 42);
	const auto trained = Tick();
	EXPECT_NE(trained.find(skill_key + "\1"), std::string::npos);
	EXPECT_NE(trained.find("RANK\2" "42\4"), std::string::npos);
	EXPECT_NE(trained.find("REMOVED\2\5\2\3\1" + feat_key + "\4"), std::string::npos);
	ch->real_abils.Feats.set(to_underlying(feat));
	SetSkill(ch, skill, 0);
	const auto reversed = Tick();
	EXPECT_NE(reversed.find(feat_key + "\1"), std::string::npos);
	EXPECT_NE(reversed.find("REMOVED\2\5\2\3\1" + skill_key + "\4"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, FirstSpellIsVisibleAndServiceSpellStaysHidden)
{
	const auto first = ESpell::kFirst;
	const auto service = ESpell::kJinx;
	ASSERT_TRUE(MUD::Spell(service).IsInvalid());
	GET_SPELL_TYPE(ch, first) = ESpellType::kKnow;
	GET_SPELL_TYPE(ch, service) = ESpellType::kKnow;
	const auto book = Request("REPORT");
	EXPECT_NE(book.find(SpellId(first) + "\1"), std::string::npos);
	EXPECT_EQ(book.find(SpellId(service)), std::string::npos);
	for (const auto* command : {"", "доступность"})
	{
		std::string option(command);
		const auto start = desc.bufptr;
		DoSpells(ch, option.data(), 0, 0);
		const std::string text(desc.output + start);
		EXPECT_NE(text.find(MUD::Spell(first).GetName()), std::string::npos);
		EXPECT_EQ(text.find(MUD::Spell(service).GetName()), std::string::npos);
	}
	GET_SPELL_TYPE(ch, first) = 0;
	EXPECT_NE(Tick().find(SpellId(first) + "\4"), std::string::npos);
}

TEST_F(MSDP_Books, QuotedSpellEnqueuesBeforeQueueIsRead)
{
	const auto name = MUD::Spell(cure).GetName();
	auto spell = "  '" + name + "'  ";
	ASSERT_FALSE(Request("REPORT").empty());
	do_memorize(ch, spell.data(), 0, 0);
	const auto added = Tick();
	EXPECT_NE(added.find("QUEUE\2\5\2\3\1" + SpellId(cure) + "\1COUNT\2" "1"), std::string::npos);
	const auto before = MemorizationOrder(ch);
	ASSERT_EQ(before.size(), 1u);
	char queue[] = "\t QuEuE \t";
	const auto start = desc.bufptr;
	do_memorize(ch, queue, 0, 0);
	const std::string text(desc.output + start);
	EXPECT_NE(text.find("Порядок заучивания"), std::string::npos);
	EXPECT_NE(text.find(name), std::string::npos);
	EXPECT_EQ(MemorizationOrder(ch), before);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, FullSnapshotsExpireIndividuallyAndChangesStillPass)
{
	using namespace std::chrono;
	desc.state = EConState::kClose;
	ASSERT_TRUE(Request("REPORT").empty());
	desc.state = EConState::kPlaying;
	const auto start = steady_clock::now();
	const auto at = [&](int elapsed)
	{
		msdp::UpdateBooks(&desc, start + milliseconds(elapsed));
		return std::exchange(desc.pending_output, {});
	};
	for (int i = 0; i < 4; ++i)
	{
		desc.keytable = i % 2 ? kCodePageWin : kCodePageUTF8;
		EXPECT_NE(at(i * 200).find("FULL\2" "1"), std::string::npos);
	}
	GET_SPELL_MEM(ch, cure) = 2;
	EXPECT_NE(at(800).find("FULL\2" "0"), std::string::npos);
	desc.keytable = kCodePageUTF8;
	EXPECT_TRUE(at(999).empty());
	EXPECT_NE(at(1000).find("CASTS_LEFT\2" "2"), std::string::npos);
	desc.keytable = kCodePageWin;
	EXPECT_TRUE(at(1199).empty());
	EXPECT_NE(at(1200).find("FULL\2" "1"), std::string::npos);
	EXPECT_TRUE(at(1201).empty());
}

TEST_F(MSDP_Books, AllSpellsPreviewDoesNotTeachOrPublishUnlearnedSpells)
{
	const auto first = Request("REPORT");
	ASSERT_EQ(first.find(SpellId(light)), std::string::npos);
	ch->set_level(1);
	char all[] = "все";
	DoSpells(ch, all, 0, 0);
	const std::string text(desc.output);
	EXPECT_NE(text.find(MUD::Spell(light).GetName()), std::string::npos);
	EXPECT_EQ(text.find(MUD::Spell(ESpell::kBless).GetName()), std::string::npos);
	EXPECT_EQ(GET_SPELL_TYPE(ch, light), 0);
	EXPECT_EQ(Request("SEND").find(SpellId(light)), std::string::npos);
}

TEST_F(MSDP_Books, AllSpellsRespectsRemortRequirementForUnknownSpells)
{
	const auto id = ESpell::kSummon;
	const auto name = MUD::Spell(id).GetName();
	ASSERT_EQ(GET_SPELL_TYPE(ch, id), 0);
	char all[] = "all";
	DoSpells(ch, all, 0, 0);
	EXPECT_EQ(std::string(desc.output).find(name), std::string::npos);
	ch->set_remort(2);
	const auto start = desc.bufptr;
	DoSpells(ch, all, 0, 0);
	EXPECT_NE(std::string(desc.output + start).find(name), std::string::npos);
	EXPECT_EQ(Request("SEND").find(SpellId(id) + "\1"), std::string::npos);
	EXPECT_EQ(GET_SPELL_TYPE(ch, id), 0);
}

TEST_F(MSDP_Books, MemorizationAcceptsExistingDelimitersAndAnOpenQuote)
{
	const auto name = MUD::Spell(cure).GetName();
	for (const auto* mark : {"*", "!", "'"})
	{
		auto input = mark + name + mark;
		const auto original = input;
		do_memorize(ch, input.data(), 0, 0);
		EXPECT_EQ(input, original);
		EXPECT_FALSE(ch->mem_queue.Empty());
		MemQ_flush(ch);
	}
	auto open = "'" + name;
	do_memorize(ch, open.data(), 0, 0);
	const auto order = MemorizationOrder(ch);
	ASSERT_EQ(order.size(), 1u);
	EXPECT_EQ(order.front().first, cure);
	EXPECT_EQ(order.front().second, 1);
}

TEST_F(MSDP_Books, VisibleBlocksDoNotSpendSpells)
{
	Request("REPORT");
	ch->char_specials.saved.affected_by.set(EAffect::kSilence);
	GET_SPELL_MEM(ch, ESpell::kChillTouch) = 1;
	EXPECT_EQ(VisibleSpellBlock(ch, ESpell::kChillTouch), SpellBlock::kNone);
	const auto blocked = Tick();
	EXPECT_NE(blocked.find("BLOCK_REASON\2SILENCE"), std::string::npos);
	EXPECT_NE(blocked.find("AVAILABLE\2" "0"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(ch, cure), 1);
	ch->char_specials.saved.affected_by.unset(EAffect::kSilence);
	ch->SetPosition(EPosition::kRest);
	EXPECT_NE(Tick().find("POSITION"), std::string::npos);
	ch->SetPosition(EPosition::kStand);
	GET_SPELL_MEM(ch, cure) = 0;
	EXPECT_NE(Tick().find("NO_CASTS"), std::string::npos);
	GET_SPELL_TYPE(ch, light) = ESpellType::kKnow;
	GET_SPELL_MEM(ch, light) = 1;
	ch->real_abils.Feats.set(to_underlying(EFeat::kSpellSubstitute));
	const auto substitute = Tick();
	EXPECT_EQ(substitute.find("NO_CASTS"), std::string::npos);
	EXPECT_NE(substitute.find(SpellId(cure)), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(ch, light), 1);
	ch->SetPosition(EPosition::kSleep);
	const auto sleeping = Tick();
	EXPECT_NE(sleeping.find("MEMORY\2" "0"), std::string::npos);
	EXPECT_EQ(sleeping.find("CASTS_LEFT"), std::string::npos);
	ch->SetPosition(EPosition::kStun);
	EXPECT_NE(Tick().find("REMOVED"), std::string::npos);
}

TEST_F(MSDP_Books, ResetsCacheOnLoginEncodingChangeAndUnreport)
{
	desc.state = EConState::kClose;
	EXPECT_TRUE(Request("REPORT").empty());
	EXPECT_TRUE(Tick().empty());
	desc.state = EConState::kPlaying;
	EXPECT_NE(Tick().find("FULL\2" "1"), std::string::npos);
	desc.keytable = kCodePageWin;
	EXPECT_NE(Tick().find("FULL\2" "1"), std::string::npos);
	EXPECT_TRUE(Request("UNREPORT").empty());
	GET_SPELL_MEM(ch, cure) = 2;
	EXPECT_TRUE(Tick().empty());
	EXPECT_NE(Request("REPORT").find("CASTS_LEFT\2" "2"), std::string::npos);
	desc.msdp_support(false);
	EXPECT_TRUE(Tick().empty());
	desc.msdp_support(true);
	ch->SetNpcAttribute(true);
	EXPECT_TRUE(Tick().empty());
	ch->SetNpcAttribute(false);
	EXPECT_NE(Tick().find("FULL\2" "1"), std::string::npos);
}

TEST_F(MSDP_Books, UnreportDoesNotResetTheRequestLimit)
{
	for (int i = 0; i < 4; ++i)
	{
		EXPECT_FALSE(Request("REPORT").empty());
		EXPECT_TRUE(Request("UNREPORT").empty());
	}
	EXPECT_TRUE(Request("REPORT").empty());
	EXPECT_TRUE(Request("SEND").empty());
	EXPECT_TRUE(Tick().empty());
	EXPECT_FALSE(Request("SEND", "SKILLS").empty());
}

TEST_F(MSDP_Books, ExhaustedFullRequestsStillAllowChanges)
{
	ASSERT_FALSE(Request("REPORT").empty());
	for (int i = 0; i < 3; ++i)
	{
		EXPECT_FALSE(Request("SEND").empty());
	}
	GET_SPELL_MEM(ch, cure) = 0;
	EXPECT_NE(Tick().find("NO_CASTS"), std::string::npos);
}

TEST_F(MSDP_Books, RenegotiationDoesNotRefillEitherBook)
{
	for (const auto* name : {"SPELLBOOK", "SKILLS"})
	{
		ASSERT_FALSE(Request("REPORT", name).empty());
		for (int i = 0; i < 3; ++i)
		{
			ASSERT_FALSE(Request("SEND", name).empty());
		}
	}
	desc.msdp_support(false);
	desc.msdp_support(true);
	EXPECT_TRUE(Tick().empty());
	EXPECT_TRUE(Request("SEND").empty());
	EXPECT_TRUE(Request("SEND", "SKILLS").empty());
}

TEST_F(MSDP_Books, DetachingCharacterClearsDataButKeepsConnectionLimit)
{
	ASSERT_FALSE(Request("REPORT").empty());
	for (int i = 0; i < 3; ++i)
	{
		ASSERT_FALSE(Request("SEND").empty());
	}
	desc.character.reset();
	EXPECT_TRUE(Tick().empty());
	desc.character = player;
	EXPECT_TRUE(Tick().empty());
	EXPECT_FALSE(Request("SEND", "SKILLS").empty());
}

TEST_F(MSDP_Books, DeltaSeparatesAddedChangedAndRemovedSpells)
{
	for (auto id : {ESpell::kArmor, ESpell::kBless, ESpell::kFireball, light})
	{
		GET_SPELL_TYPE(ch, id) = ESpellType::kKnow;
	}
	ASSERT_FALSE(Request("REPORT").empty());
	for (auto id : {ESpell::kArmor, ESpell::kFireball, light})
	{
		GET_SPELL_TYPE(ch, id) = 0;
	}
	GET_SPELL_MEM(ch, cure) = 3;
	GET_SPELL_TYPE(ch, ESpell::kHeal) = ESpellType::kKnow;
	const auto delta = Tick();
	const auto split = delta.find("REMOVED");
	ASSERT_NE(split, std::string::npos);
	const auto entries = delta.substr(0, split);
	const auto removed = delta.substr(split);
	EXPECT_NE(entries.find("FULL\2" "0"), std::string::npos);
	EXPECT_NE(entries.find("CASTS_LEFT\2" "3"), std::string::npos);
	EXPECT_EQ(delta.find(SpellId(ESpell::kBless)), std::string::npos);
	for (auto id : {cure, ESpell::kHeal})
	{
		EXPECT_NE(entries.find(SpellId(id)), std::string::npos);
		EXPECT_EQ(removed.find(SpellId(id)), std::string::npos);
	}
	for (auto id : {ESpell::kArmor, ESpell::kFireball, light})
	{
		EXPECT_EQ(entries.find(SpellId(id) + "\1"), std::string::npos);
		EXPECT_NE(removed.find(SpellId(id) + "\4"), std::string::npos);
	}
	EXPECT_TRUE(Tick().empty());
	const auto full = Request("SEND");
	EXPECT_NE(full.find(SpellId(ESpell::kBless)), std::string::npos);
	EXPECT_NE(full.find("REMOVED\2\5\6"), std::string::npos);
}

TEST_F(MSDP_Books, TextOptionsIgnoreCaseAndOuterSpacesButRequireTheWholeName)
{
	MemQ_remember(ch, cure);
	for (const auto* input : {"  ОчЕреДЬ  ", " QUEUE "})
	{
		std::string option(input);
		const auto start = desc.bufptr;
		do_memorize(ch, option.data(), 0, 0);
		EXPECT_NE(std::string(desc.output + start).find("Порядок заучивания"), std::string::npos);
	}
	for (const auto* input : {"  ДоСтУпНость  ", " AVAILABILITY "})
	{
		std::string option(input);
		const auto start = desc.bufptr;
		DoSpells(ch, option.data(), 0, 0);
		EXPECT_NE(std::string(desc.output + start).find("Видимые ограничения"), std::string::npos);
	}
	char extra[] = "очередь лечения";
	const auto start = desc.bufptr;
	do_memorize(ch, extra, 0, 0);
	EXPECT_EQ(std::string(desc.output + start).find("Порядок заучивания"), std::string::npos);
	EXPECT_EQ(MemorizationOrder(ch).size(), 1u);
}

TEST_F(MSDP_Books, NpcCannotReadEitherListOrAskForSpellAvailability)
{
	ch->SetNpcAttribute(true);
	char availability[] = "доступность";
	DoSpells(ch, availability, 0, 0);
	EXPECT_EQ(desc.bufptr, 0);
	EXPECT_TRUE(Request("REPORT").empty());
	EXPECT_TRUE(Request("REPORT", "SKILLS").empty());
	EXPECT_TRUE(Tick().empty());
	ch->SetNpcAttribute(false);
	const auto fresh = Tick();
	EXPECT_NE(fresh.find("SPELLBOOK"), std::string::npos);
	EXPECT_NE(fresh.find("SKILLS"), std::string::npos);
}

TEST_F(MSDP_Books, WarcryDoesNotAppearInEitherSpellList)
{
	const auto cry = ESpell::kWarcryOfChallenge;
	ASSERT_TRUE(MUD::Spell(cry).IsFlagged(kMagWarcry));
	GET_SPELL_TYPE(ch, cry) = ESpellType::kKnow;
	const auto book = Request("REPORT");
	EXPECT_NE(book.find(SpellId(cure)), std::string::npos);
	EXPECT_EQ(book.find(SpellId(cry)), std::string::npos);
	char availability[] = "доступность";
	DoSpells(ch, availability, 0, 0);
	const std::string text(desc.output);
	EXPECT_NE(text.find(MUD::Spell(cure).GetName()), std::string::npos);
	EXPECT_EQ(text.find(MUD::Spell(cry).GetName()), std::string::npos);
}

TEST_F(MSDP_Books, TextShowsTheSameQueueAndVisibleReasons)
{
	char queue[] = "очередь";
	char availability[] = "доступность";
	do_memorize(ch, queue, 0, 0);
	EXPECT_NE(std::string(desc.output).find("ничего не запоминаете"), std::string::npos);
	MemQ_remember(ch, cure);
	char empty[] = "";
	do_memorize(ch, empty, 0, 0);
	EXPECT_NE(std::string(desc.output).find("Вы запоминаете"), std::string::npos);
	do_memorize(ch, queue, 0, 0);
	EXPECT_NE(std::string(desc.output).find("Порядок заучивания"), std::string::npos);
	DoSpells(ch, availability, 0, 0);
	EXPECT_NE(std::string(desc.output).find("видимых ограничений нет"), std::string::npos);
	ch->char_specials.saved.affected_by.set(EAffect::kSilence);
	DoSpells(ch, availability, 0, 0);
	EXPECT_NE(std::string(desc.output).find("молчание"), std::string::npos);
	ch->char_specials.saved.affected_by.unset(EAffect::kSilence);
	ch->SetPosition(EPosition::kRest);
	DoSpells(ch, availability, 0, 0);
	EXPECT_NE(std::string(desc.output).find("неподходящее положение"), std::string::npos);
	ch->SetPosition(EPosition::kStand);
	GET_SPELL_MEM(ch, cure) = 0;
	DoSpells(ch, availability, 0, 0);
	EXPECT_NE(std::string(desc.output).find("нет запаса"), std::string::npos);
}

TEST_F(MSDP_Books, SpreadsUpdatesOverOneSecond)
{
	desc.desc_num = 3;
	desc.next = nullptr;
	Request("REPORT");
	GET_SPELL_MEM(ch, cure) = 0;
	msdp::UpdateBooksForPulse(&desc, 2);
	EXPECT_TRUE(desc.pending_output.empty());
	Heartbeat heartbeat;
	for (const auto& step : heartbeat.steps())
	{
		if (step.name() == "MSDP books")
		{
			auto* saved = std::exchange(descriptor_list, &desc);
			step.action()->perform(kPassesPerSec + 3, 0);
			descriptor_list = saved;
		}
	}
	EXPECT_NE(desc.pending_output.find("NO_CASTS"), std::string::npos);
	EXPECT_EQ(desc.pending_output.find("QUEUE"), std::string::npos);
	EXPECT_NE(desc.pending_output.find("FREE_SLOTS"), std::string::npos);
}

TEST_F(MSDP_Books, OnlyDisplaysKnownChargesAndCooldowns)
{
	SetSkill(ch, ESkill::kWarcry, 50);
	ch->real_abils.Feats.set(to_underlying(EFeat::kLightWalk));
	const auto full = Request("REPORT", "SKILLS");
	EXPECT_NE(full.find("CHARGES_LEFT"), std::string::npos);
	ch->timed_skill[ESkill::kWarcry] = time(nullptr) + 86400;
	ch->timed_feat[EFeat::kLightWalk] = time(nullptr) + 120;
	const auto limited = Tick();
	EXPECT_NE(limited.find("NO_CHARGES"), std::string::npos);
	EXPECT_NE(limited.find("COOLDOWN"), std::string::npos);
	EXPECT_EQ(limited.find("WAIT_MS"), std::string::npos);
	ch->set_class(ECharClass::kMagus);
	ch->real_abils.Feats.set(to_underlying(EFeat::kNavVeil));
	EXPECT_NE(Tick().find("CHARGES_LEFT\2" "4"), std::string::npos);
	ch->timed_feat[EFeat::kNavVeil] = time(nullptr) + 86400;
	EXPECT_NE(Tick().find("NO_CHARGES"), std::string::npos);
}

TEST_F(MSDP_Books, DeferredSnapshotUsesLatestStateAfterTheLimitExpires)
{
	ASSERT_FALSE(Request("REPORT").empty());
	for (int i = 0; i < 3; ++i)
	{
		ASSERT_FALSE(Request("SEND").empty());
	}
	desc.keytable = kCodePageWin;
	EXPECT_TRUE(Tick().empty());
	GET_SPELL_MEM(ch, cure) = 2;
	EXPECT_TRUE(Tick().empty());
	ASSERT_FALSE(Request("REPORT", "SKILLS").empty());
	const auto later = std::chrono::steady_clock::now() + std::chrono::seconds(1);
	msdp::UpdateBooks(&desc, later);
	const auto fresh = std::exchange(desc.pending_output, {});
	EXPECT_NE(fresh.find("FULL\2" "1"), std::string::npos);
	EXPECT_NE(fresh.find("CASTS_LEFT\2" "2"), std::string::npos);
	EXPECT_EQ(fresh.find("SKILLS"), std::string::npos);
	msdp::UpdateBooks(&desc, later);
	EXPECT_TRUE(desc.pending_output.empty());
}

TEST_F(MSDP_Books, PreviewRoundsPartialMinutesAndDoesNotExpireTimers)
{
	const auto now = time(nullptr);
	const auto feat = EFeat::kLightWalk;
	const auto skill = ESkill::kWarcry;
	const auto charges = PreviewSkillCharges(ch, skill, now);
	const auto hours = SkillChargeHours(ch, skill);
	ASSERT_GT(charges, 0);
	ch->timed_feat[feat] = now + 61;
	ch->timed_skill[skill] = now + hours * 60;
	EXPECT_EQ(PreviewFeatTime(ch, feat, now), 2);
	EXPECT_EQ(PreviewFeatTime(ch, feat, now + 1), 1);
	EXPECT_EQ(PreviewFeatTime(ch, feat, now + 61), 0);
	EXPECT_EQ(PreviewSkillCharges(ch, skill, now), charges - 1);
	EXPECT_EQ(PreviewSkillCharges(ch, skill, now + hours * 60), charges);
	EXPECT_EQ(PreviewSkillCharges(ch, ESkill::kPunch, now), 0);
	EXPECT_EQ(SkillChargesLeft(ch, ESkill::kPunch), 0);
	EXPECT_EQ(SkillChargesLeft(ch, skill), charges - 1);
	EXPECT_EQ(ch->timed_feat.at(feat), now + 61);
	EXPECT_EQ(ch->timed_skill.at(skill), now + hours * 60);
	EXPECT_GT(IsTimedByFeat(ch, feat), 0);
	EXPECT_GT(IsTimedBySkill(ch, skill), 0);
	ch->timed_feat[feat] = now - 1;
	ch->timed_skill[skill] = now - 1;
	EXPECT_EQ(IsTimedByFeat(ch, feat), 0);
	EXPECT_EQ(IsTimedBySkill(ch, skill), 0);
	EXPECT_FALSE(ch->timed_feat.contains(feat));
	EXPECT_FALSE(ch->timed_skill.contains(skill));
	EXPECT_EQ(IsTimedByFeat(ch, feat), 0);
	EXPECT_EQ(IsTimedBySkill(ch, skill), 0);
	EXPECT_EQ(PreviewSkillCharges(ch, skill, now), charges);
	EXPECT_TRUE(ch->timed_feat.empty());
	EXPECT_TRUE(ch->timed_skill.empty());
}

TEST_F(MSDP_Books, ReadingSkillsLeavesExpiredTimersForTheGame)
{
	ch->set_class(ECharClass::kMagus);
	ch->real_abils.Feats.set(to_underlying(EFeat::kLightWalk));
	ch->real_abils.Feats.set(to_underlying(EFeat::kNavVeil));
	SetSkill(ch, ESkill::kWarcry, 50);
	const auto ready = Request("REPORT", "SKILLS");
	ASSERT_NE(ready.find("CHARGES_LEFT\2" "4"), std::string::npos);
	ASSERT_NE(ready.find("KIND\2SKILL"), std::string::npos);
	const auto expired = time(nullptr) - 60;
	ch->timed_feat[EFeat::kLightWalk] = expired;
	ch->timed_feat[EFeat::kNavVeil] = expired;
	ch->timed_skill[ESkill::kWarcry] = expired;
	const auto feats = ch->timed_feat;
	const auto skills = ch->timed_skill;
	EXPECT_TRUE(Tick().empty());
	EXPECT_EQ(ch->timed_feat, feats);
	EXPECT_EQ(ch->timed_skill, skills);
	EXPECT_EQ(Request("SEND", "SKILLS"), ready);
	EXPECT_EQ(ch->timed_feat, feats);
	EXPECT_EQ(ch->timed_skill, skills);
}

TEST_F(MSDP_Books, ExpiringCooldownRestoresAvailabilityOnce)
{
	ch->real_abils.Feats.set(to_underlying(EFeat::kLightWalk));
	ch->timed_feat[EFeat::kLightWalk] = time(nullptr) + 120;
	const auto blocked = Request("REPORT", "SKILLS");
	ASSERT_NE(blocked.find("COOLDOWN"), std::string::npos);
	const auto expired = time(nullptr) - 1;
	ch->timed_feat[EFeat::kLightWalk] = expired;
	const auto ready = Tick();
	EXPECT_NE(ready.find("FULL\2" "0"), std::string::npos);
	EXPECT_NE(ready.find("KIND\2FEAT"), std::string::npos);
	EXPECT_EQ(ready.find("COOLDOWN"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
	ASSERT_TRUE(ch->timed_feat.contains(EFeat::kLightWalk));
	EXPECT_EQ(ch->timed_feat.at(EFeat::kLightWalk), expired);
}

TEST_F(MSDP_Books, ClassChangeRemovesOnlyTheFeatOutsideTheNewClass)
{
	ch->real_abils.Feats.set(to_underlying(EFeat::kNavVeil));
	ch->real_abils.Feats.set(to_underlying(EFeat::kLightWalk));
	ch->set_class(ECharClass::kMagus);
	const auto veil = "KIND\2FEAT\1ID\2" + std::to_string(to_underlying(EFeat::kNavVeil));
	const auto walk = "KIND\2FEAT\1ID\2" + std::to_string(to_underlying(EFeat::kLightWalk));
	const auto first = Request("REPORT", "SKILLS");
	ASSERT_NE(first.find(veil + "\1"), std::string::npos);
	ASSERT_NE(first.find(walk + "\1"), std::string::npos);
	ch->set_class(ECharClass::kSorcerer);
	const auto change = Tick();
	EXPECT_NE(change.find(veil + "\4"), std::string::npos);
	EXPECT_EQ(change.find(walk + "\4"), std::string::npos);
	EXPECT_TRUE(ch->HaveFeat(EFeat::kNavVeil));
	ch->set_class(ECharClass::kMagus);
	EXPECT_NE(Tick().find(veil + "\1"), std::string::npos);
}

TEST_F(MSDP_Books, ArenaGrantsUntrainedSkillUntilThePlayerLeaves)
{
	const auto punch = "KIND\2SKILL\1ID\2" + std::to_string(to_underlying(ESkill::kPunch));
	ASSERT_EQ(Request("REPORT", "SKILLS").find(punch + "\1"), std::string::npos);
	world[ch->in_room]->set_flag(ERoomFlag::kDominationArena);
	const auto gained = Tick();
	EXPECT_NE(gained.find(punch + "\1"), std::string::npos);
	EXPECT_GT(GetSkill(ch, ESkill::kPunch), 0);
	world[ch->in_room]->unset_flag(ERoomFlag::kDominationArena);
	EXPECT_NE(Tick().find(punch + "\4"), std::string::npos);
	EXPECT_EQ(GetSkill(ch, ESkill::kPunch), 0);
}

TEST_F(MSDP_Books, LeavingArenaKeepsInbornMagicAndRemovesOnlyArenaSkills)
{
	const auto school = ESkill::kLightMagic;
	const auto magic = "KIND\2SKILL\1ID\2" + std::to_string(to_underlying(school));
	const auto punch = "KIND\2SKILL\1ID\2" + std::to_string(to_underlying(ESkill::kPunch));
	ch->real_abils.Feats.set(to_underlying(EFeat::kInbornMagic));
	world[ch->in_room]->set_flag(ERoomFlag::kDominationArena);
	const auto arena = Request("REPORT", "SKILLS");
	ASSERT_NE(arena.find(punch + "\1"), std::string::npos);
	ASSERT_NE(arena.find(magic + "\1"), std::string::npos);
	world[ch->in_room]->unset_flag(ERoomFlag::kDominationArena);
	const auto outside = Tick();
	EXPECT_NE(outside.find(punch + "\4"), std::string::npos);
	EXPECT_EQ(outside.find(magic + "\4"), std::string::npos);
	const auto rank = GetSkill(ch, school);
	ASSERT_GT(rank, 0);
	const auto full = Request("SEND", "SKILLS");
	EXPECT_NE(full.find(magic + "\1NAME\2" + MUD::Skill(school).GetName() + "\1RANK\2" + std::to_string(rank)), std::string::npos);
	EXPECT_EQ(full.find(punch + "\1"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, LosingInbornMagicRestoresTrainingWithoutRemovingTheSkill)
{
	const auto school = ESkill::kLightMagic;
	const auto id = "KIND\2SKILL\1ID\2" + std::to_string(to_underlying(school));
	const auto row = id + "\1NAME\2" + MUD::Skill(school).GetName() + "\1RANK\2";
	SetSkill(ch, school, 25);
	ch->real_abils.Feats.set(to_underlying(EFeat::kInbornMagic));
	const auto rank = GetSkill(ch, school);
	ASSERT_GT(rank, 25);
	const auto first = Request("REPORT", "SKILLS");
	ASSERT_NE(first.find(row + std::to_string(rank)), std::string::npos);
	EXPECT_EQ(first.find(row), first.rfind(row));
	ch->real_abils.Feats.reset(to_underlying(EFeat::kInbornMagic));
	const auto trained = Tick();
	EXPECT_NE(trained.find(row + "25\4"), std::string::npos);
	EXPECT_EQ(trained.find(id + "\4"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, ImmortalMemoryDisplayLeavesActualSpellCountsIntact)
{
	GET_SPELL_TYPE(ch, light) = ESpellType::kKnow;
	ch->set_name("Стрибог");
	ch->set_level(kLvlGreatGod);
	char empty[] = "";
	do_memorize(ch, empty, 0, 0);
	const std::string shown(desc.output);
	EXPECT_NE(shown.find(std::string("[ 1] ") + MUD::Spell(cure).GetName()), std::string::npos);
	EXPECT_NE(shown.find(std::string("[ 0] ") + MUD::Spell(light).GetName()), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(ch, cure), 1);
	EXPECT_EQ(GET_SPELL_MEM(ch, light), 0);
	ch->set_name("Ученик");
	ch->set_level(30);
	const auto start = desc.bufptr;
	do_memorize(ch, empty, 0, 0);
	const std::string ordinary(desc.output + start);
	EXPECT_NE(ordinary.find(std::string("[ 1] ") + MUD::Spell(cure).GetName()), std::string::npos);
	EXPECT_EQ(ordinary.find(MUD::Spell(light).GetName()), std::string::npos);
}

TEST_F(MSDP_Books, MemorizationPermissionChangesWithoutReconnecting)
{
	auto spell = "'" + MUD::Spell(cure).GetName() + "'";
	ch->set_name("Стрибог");
	ch->set_level(kLvlGreatGod);
	ASSERT_FALSE(Request("REPORT").empty());
	do_memorize(ch, spell.data(), 0, 0);
	EXPECT_TRUE(ch->mem_queue.Empty());
	EXPECT_TRUE(Tick().empty());
	ch->set_name("Ученик");
	ch->set_level(30);
	do_memorize(ch, spell.data(), 0, 0);
	const auto order = MemorizationOrder(ch);
	ASSERT_EQ(order.size(), 1u);
	EXPECT_EQ(order.front().first, cure);
	EXPECT_EQ(order.front().second, 1);
	EXPECT_NE(Tick().find("QUEUE\2\5\2\3\1" + SpellId(cure)), std::string::npos);
	ch->set_name("Стрибог");
	ch->set_level(kLvlGreatGod);
	do_memorize(ch, spell.data(), 0, 0);
	EXPECT_EQ(MemorizationOrder(ch), order);
}

TEST_F(MSDP_Books, EmptySpellNameCannotSelectTheFirstSpell)
{
	ch->set_class(ECharClass::kWizard);
	GET_SPELL_TYPE(ch, ESpell::kArmor) = ESpellType::kKnow;
	GET_SPELL_MEM(ch, cure) = 0;
	ASSERT_FALSE(Request("REPORT").empty());
	for (const auto* empty : {"''", "*   *", "!._!", "'"})
	{
		std::string input(empty);
		const auto start = desc.bufptr;
		do_memorize(ch, input.data(), 0, 0);
		EXPECT_TRUE(ch->mem_queue.Empty()) << empty;
		EXPECT_NE(std::string(desc.output + start).find("название заклинания"), std::string::npos);
		EXPECT_TRUE(Tick().empty());
	}
	auto armor = "'" + MUD::Spell(ESpell::kArmor).GetName() + "'";
	do_memorize(ch, armor.data(), 0, 0);
	const auto order = MemorizationOrder(ch);
	ASSERT_EQ(order.size(), 1u);
	EXPECT_EQ(order.front().first, ESpell::kArmor);
}

TEST_F(MSDP_Books, QueueWithExtraArgumentsCannotEnqueueASpell)
{
	MemQ_remember(ch, cure);
	const auto order = MemorizationOrder(ch);
	ASSERT_EQ(order.size(), 1u);
	ASSERT_FALSE(Request("REPORT").empty());
	for (const auto* prefix : {" Очередь  ", "\tQUEUE\t", "очередь", "queue"})
	{
		auto input = std::string(prefix) + "'" + MUD::Spell(cure).GetName() + "'";
		const auto start = desc.bufptr;
		do_memorize(ch, input.data(), 0, 0);
		EXPECT_NE(std::string(desc.output + start).find("запомнить очередь"), std::string::npos);
		EXPECT_EQ(MemorizationOrder(ch), order);
		EXPECT_TRUE(Tick().empty());
	}
}

TEST_F(MSDP_Books, UnknownOrUnlearnedSpellDoesNotChangeTheBook)
{
	GET_SPELL_TYPE(ch, cure) = 0;
	GET_SPELL_MEM(ch, cure) = 0;
	ASSERT_FALSE(Request("REPORT").empty());
	char unknown[] = "'несуществующее заклинание'";
	do_memorize(ch, unknown, 0, 0);
	EXPECT_NE(std::string(desc.output).find("таких выражений"), std::string::npos);
	EXPECT_TRUE(ch->mem_queue.Empty());
	EXPECT_TRUE(Tick().empty());
	auto spell = "'" + MUD::Spell(cure).GetName() + "'";
	do_memorize(ch, spell.data(), 0, 0);
	EXPECT_NE(std::string(desc.output).find("изучить"), std::string::npos);
	EXPECT_TRUE(ch->mem_queue.Empty());
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, ImmortalCanInspectExistingQueueWithoutChangingIt)
{
	MemQ_remember(ch, cure);
	const auto order = MemorizationOrder(ch);
	ASSERT_EQ(order.size(), 1u);
	ch->set_name("Стрибог");
	ch->set_level(kLvlGreatGod);
	char queue[] = "QUEUE";
	do_memorize(ch, queue, 0, 0);
	EXPECT_NE(std::string(desc.output).find(MUD::Spell(cure).GetName()), std::string::npos);
	auto spell = "*" + MUD::Spell(cure).GetName() + "*";
	do_memorize(ch, spell.data(), 0, 0);
	EXPECT_NE(std::string(desc.output).find("Господи"), std::string::npos);
	EXPECT_EQ(MemorizationOrder(ch), order);
}

TEST_F(MSDP_Books, InbornMagicAddsUntrainedSchoolsAndKeepsLearnedSkills)
{
	const auto school = ESkill::kLightMagic;
	const auto id = "KIND\2SKILL\1ID\2" + std::to_string(to_underlying(school));
	const auto punch = "KIND\2SKILL\1ID\2" + std::to_string(to_underlying(ESkill::kPunch));
	SetSkill(ch, ESkill::kPunch, 30);
	const auto first = Request("REPORT", "SKILLS");
	ASSERT_NE(first.find(punch + "\1"), std::string::npos);
	ASSERT_EQ(first.find(id + "\1"), std::string::npos);
	ch->real_abils.Feats.set(to_underlying(EFeat::kInbornMagic));
	const auto rank = GetSkill(ch, school);
	ASSERT_GT(rank, 0);
	const auto gained = Tick();
	EXPECT_NE(gained.find(id + "\1NAME\2" + MUD::Skill(school).GetName() + "\1RANK\2" + std::to_string(rank)), std::string::npos);
	EXPECT_EQ(gained.find(punch), std::string::npos);
	EXPECT_FALSE(ch->GetCharSkills().contains(school));
	ch->real_abils.Feats.reset(to_underlying(EFeat::kInbornMagic));
	const auto lost = Tick();
	EXPECT_NE(lost.find(id + "\4"), std::string::npos);
	EXPECT_EQ(lost.find(punch), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, DeniedSkillSnapshotDoesNotConsumePendingChanges)
{
	SetSkill(ch, ESkill::kPunch, 20);
	ASSERT_FALSE(Request("REPORT", "SKILLS").empty());
	for (int i = 0; i < 3; ++i)
	{
		ASSERT_FALSE(Request("SEND", "SKILLS").empty());
	}
	SetSkill(ch, ESkill::kPunch, 40);
	ASSERT_TRUE(Request("SEND", "SKILLS").empty());
	ASSERT_TRUE(Request("SEND", "SKILLS").empty());
	EXPECT_FALSE(Request("SEND").empty());
	const auto changed = Tick();
	EXPECT_NE(changed.find("SKILLS\2\3\1REV\2" "2\1FULL\2" "0"), std::string::npos);
	EXPECT_NE(changed.find("RANK\2" "40\4"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, ImmortalMayReadQueueButCannotEnqueueSpells)
{
	ch->set_name("Стрибог");
	ch->set_level(kLvlGreatGod);
	char queue[] = " Очередь ";
	do_memorize(ch, queue, 0, 0);
	EXPECT_NE(std::string(desc.output).find("ничего не запоминаете"), std::string::npos);
	const auto start = desc.bufptr;
	auto spell = "'" + MUD::Spell(cure).GetName() + "'";
	do_memorize(ch, spell.data(), 0, 0);
	EXPECT_NE(std::string(desc.output + start).find("Господи"), std::string::npos);
	EXPECT_TRUE(ch->mem_queue.Empty());
}

TEST_F(MSDP_Books, WhitespaceShowsCurrentMemoryWithoutChangingQueue)
{
	MemQ_remember(ch, cure);
	const auto order = MemorizationOrder(ch);
	char blank[] = " \t  ";
	do_memorize(ch, blank, 0, 0);
	const std::string text(desc.output);
	EXPECT_NE(text.find("Вы запоминаете"), std::string::npos);
	EXPECT_EQ(text.find("в символы"), std::string::npos);
	EXPECT_EQ(MemorizationOrder(ch), order);
	const auto start = desc.bufptr;
	do_memorize(ch, nullptr, 0, 0);
	EXPECT_NE(std::string(desc.output + start).find("Вы запоминаете"), std::string::npos);
	EXPECT_EQ(MemorizationOrder(ch), order);
}

TEST_F(MSDP_Books, ReadingRuneBookDoesNotUseRunes)
{
	using Key = ObjVal::EValueKey;
	constexpr ObjVnum vnum = 921074;
	auto rnum = obj_proto.get_rnum(vnum);
	if (rnum == kNothing)
	{
		rnum = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(vnum), vnum));
	}
	auto& proto = *obj_proto[rnum];
	proto.set_type(EObjType::kMagicIngredient);
	proto.SetValue(Key::kIngredientProto, vnum);
	ObjData rune(proto);
	rune.set_spec_param(kItemRunes);
	rune.SetValue(Key::kIngredientLastUse, 12);
	ch->set_class(ECharClass::kMagus);
	GET_SPELL_TYPE(ch, cure) = ESpellType::kRunes;
	const auto prev_mana = std::exchange(mana[GetRealWis(ch)], 2000);
	const auto recipes = spell_create;
	const auto runes = MUD::RuneSpells();
	spell_create.erase(cure);
	EXPECT_EQ(GetSpellListing(ch, cure, true), SpellListing::kHidden);
	MUD::RuneSpells()[cure] = {{vnum}, 1};
	spell_create[cure].runes = {{vnum, -1, -1}, -1, 1};
	EXPECT_EQ(Request("REPORT").find(SpellId(cure)), std::string::npos);
	char empty[] = "";
	DoSpells(ch, empty, 0, 0);
	EXPECT_EQ(std::string(desc.output).find(MUD::Spell(cure).GetName()), std::string::npos);
	EXPECT_NE(std::string(desc.output).find("магия вам недоступна"), std::string::npos);
	const auto before_availability = desc.bufptr;
	char availability[] = "availability";
	DoSpells(ch, availability, 0, 0);
	const std::string without_runes(desc.output + before_availability);
	EXPECT_EQ(without_runes.find("Видимые ограничения"), std::string::npos);
	EXPECT_EQ(without_runes.find(MUD::Spell(cure).GetName()), std::string::npos);
	const auto before_all = desc.bufptr;
	char all[] = "все";
	DoSpells(ch, all, 0, 0);
	const std::string with_missing(desc.output + before_all);
	EXPECT_NE(with_missing.find("+--------+"), std::string::npos);
	EXPECT_NE(with_missing.find(MUD::Spell(cure).GetName()), std::string::npos);
	const auto before_alias = desc.bufptr;
	char alias[] = "all";
	DoSpells(ch, alias, 0, 0);
	EXPECT_EQ(std::string(desc.output + before_alias), with_missing);
	ObjData unrelated(proto);
	unrelated.set_type(EObjType::kWeapon);
	unrelated.set_next_content(&rune);
	ch->carrying = &unrelated;
	mana[GetRealWis(ch)] = 0;
	EXPECT_EQ(GetSpellListing(ch, cure, false), SpellListing::kHidden);
	EXPECT_TRUE(Tick().empty());
	mana[GetRealWis(ch)] = 2000;
	const auto ready = Tick();
	EXPECT_NE(ready.find(SpellId(cure)), std::string::npos);
	EXPECT_EQ(ready.find("CASTS_LEFT"), std::string::npos);
	const auto before_ready = desc.bufptr;
	DoSpells(ch, empty, 0, 0);
	const std::string visible(desc.output + before_ready);
	EXPECT_NE(visible.find(MUD::Spell(cure).GetName()), std::string::npos);
	EXPECT_EQ(visible.find("+--------+"), std::string::npos);
	const auto cost = std::to_string(PreviewSpellManacost(ch, cure));
	EXPECT_NE(visible.find(cost + ".>"), std::string::npos);
	GET_SPELL_TYPE(ch, light) = ESpellType::kRunes;
	MUD::RuneSpells()[light] = {{vnum + 1}, 1};
	spell_create[light].runes = {{vnum + 1, -1, -1}, -1, 1};
	const auto start = desc.bufptr;
	DoSpells(ch, all, 0, 0);
	const std::string mixed(desc.output + start);
	const auto price = mixed.find(cost + ".>");
	const auto known = mixed.find(MUD::Spell(cure).GetName());
	const auto missing = mixed.find("+--------+");
	const auto other = mixed.find(MUD::Spell(light).GetName());
	EXPECT_LT(price, known);
	EXPECT_LT(known, missing);
	EXPECT_LT(missing, other);
	EXPECT_NE(other, std::string::npos);
	EXPECT_TRUE(Tick().empty());
	EXPECT_EQ(Request("SEND").find(SpellId(light)), std::string::npos);
	EXPECT_EQ(rune.GetValue(Key::kIngredientLastUse), 12);
	EXPECT_EQ(unrelated.GetValue(Key::kIngredientLastUse), 0);
	unrelated.set_next_content(nullptr);
	ch->carrying = &rune;
	EXPECT_EQ(PreviewSpellManacost(ch, cure), CalcSpellManacost(ch, cure));
	EXPECT_TRUE(CheckRecipeItems(ch, cure, ESpellType::kRunes, false));
	EXPECT_GT(rune.GetValue(Key::kIngredientLastUse), 12);
	ch->carrying = nullptr;
	mana[GetRealWis(ch)] = prev_mana;
	spell_create = recipes;
	MUD::RuneSpells() = runes;
}

TEST_F(MSDP_Books, ItemKnowledgeNeverGrantsACast)
{
	GET_SPELL_TYPE(ch, cure) = ESpellType::kPotionCast;
	const auto item = Request("REPORT");
	EXPECT_NE(item.find(SpellId(cure)), std::string::npos);
	EXPECT_EQ(item.find("CASTS_LEFT"), std::string::npos);
	EXPECT_EQ(item.find("AVAILABLE"), std::string::npos);
	EXPECT_EQ(GetSpellListing(ch, light, false), SpellListing::kHidden);
	EXPECT_EQ(GetSpellListing(ch, light, true), SpellListing::kVisible);
	EXPECT_EQ(GetSpellListing(ch, ESpell::kUndefined, true), SpellListing::kHidden);
	EXPECT_TRUE(Tick().empty());
}


TEST_F(MSDP_Books, OrdinarySendAndUnreportBeforeSubscriptionLeaveNoBook)
{
	EXPECT_TRUE(Request("UNREPORT", "SKILLS").empty());
	EXPECT_FALSE(desc.msdp_books);
	EXPECT_NE(Request("SEND", "LEVEL").find("LEVEL\2" "30"), std::string::npos);
	EXPECT_FALSE(desc.msdp_books);
	desc.msdp_support(false);
	EXPECT_TRUE(Request("SEND").empty());
	desc.msdp_support(true);
	desc.character.reset();
	EXPECT_TRUE(Request("SEND").empty());
	desc.character = player;
	ch->desc = nullptr;
	EXPECT_TRUE(Request("SEND").empty());
	ch->desc = &desc;
	const auto room = std::exchange(ch->in_room, kNowhere);
	EXPECT_TRUE(Request("SEND").empty());
	ch->in_room = static_cast<RoomRnum>(world.size());
	EXPECT_TRUE(Request("SEND").empty());
	ch->in_room = room;
	auto* saved = std::exchange(world[room], nullptr);
	EXPECT_TRUE(Request("SEND").empty());
	world[room] = saved;
	EXPECT_NE(Request("SEND").find(SpellId(cure)), std::string::npos);
}

TEST_F(MSDP_Books, ChangingCharacterStartsBothBooksWithFullSnapshots)
{
	SetSkill(ch, ESkill::kPunch, 10);
	Request("REPORT");
	Request("REPORT", "SKILLS");
	auto other = std::make_shared<CharData>();
	other->player_specials = std::make_shared<player_special_data>();
	other->SetNpcAttribute(false);
	other->set_class(ECharClass::kSorcerer);
	other->set_level(10);
	other->SetPosition(EPosition::kStand);
	other->in_room = ch->in_room;
	other->desc = &desc;
	GET_SPELL_TYPE(other.get(), light) = ESpellType::kKnow;
	desc.character = other;
	const auto fresh = Tick();
	EXPECT_NE(fresh.find("SPELLBOOK\2\3\1REV\2" "1\1FULL\2" "1"), std::string::npos);
	EXPECT_NE(fresh.find("SKILLS\2\3\1REV\2" "1\1FULL\2" "1"), std::string::npos);
	EXPECT_NE(fresh.find(SpellId(light)), std::string::npos);
	EXPECT_EQ(fresh.find(SpellId(cure)), std::string::npos);
	EXPECT_EQ(fresh.find("RANK"), std::string::npos);
	desc.character = player;
	other->desc = nullptr;
	other->in_room = kNowhere;
	EXPECT_NE(Tick().find(SpellId(cure)), std::string::npos);
	desc.character.reset();
	EXPECT_TRUE(Tick().empty());
	desc.character = player;
	EXPECT_NE(Tick().find("FULL\2" "1"), std::string::npos);
}

TEST_F(MSDP_Books, UnsubscribingSkillsKeepsSpellChangesAndAllowsResync)
{
	Request("REPORT");
	Request("REPORT", "SKILLS");
	EXPECT_TRUE(Request("UNREPORT", "SKILLS").empty());
	SetSkill(ch, ESkill::kTurnUndead, 60);
	GET_SPELL_MEM(ch, cure) = 0;
	const auto spent = Tick();
	EXPECT_NE(spent.find("NO_CASTS"), std::string::npos);
	EXPECT_EQ(spent.find("SKILLS"), std::string::npos);
	const auto skills = Request("REPORT", "SKILLS");
	EXPECT_NE(skills.find("FULL\2" "1"), std::string::npos);
	EXPECT_NE(skills.find("CHARGES_LEFT\2" "3"), std::string::npos);
	ch->timed_skill[ESkill::kTurnUndead] = time(nullptr) + 24 * 60;
	EXPECT_NE(Tick().find("NO_CHARGES"), std::string::npos);
	ch->timed_skill.clear();
	EXPECT_NE(Tick().find("AVAILABLE\2" "1"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, RanksAndFeatRequirementsFollowTheViewer)
{
	SetSkill(ch, ESkill::kReligion, 50);
	ch->real_abils.Feats.set(to_underlying(EFeat::kSpellSubstitute));
	ch->set_level(1);
	const auto hidden = "KIND\2SKILL\1ID\2" + std::to_string(to_underlying(ESkill::kReligion));
	const auto novice = Request("REPORT", "SKILLS");
	EXPECT_NE(novice.find("REQUIREMENTS"), std::string::npos);
	EXPECT_EQ(novice.find(hidden + "\1"), std::string::npos);
	// Обычная сборка проверяет права по имени владельца, тестовая учитывает уровень.
	ch->set_name("Стрибог");
	ch->set_level(kLvlGreatGod);
	const auto privileged = Tick();
	EXPECT_NE(privileged.find(hidden + "\1"), std::string::npos);
	EXPECT_NE(privileged.find("AVAILABLE\2" "1"), std::string::npos);
	GET_SPELL_MEM(ch, cure) = 0;
	EXPECT_EQ(VisibleSpellBlock(ch, cure), SpellBlock::kNone);
	ch->set_name("Ученик");
	ch->set_level(30);
	const auto ordinary = Tick();
	EXPECT_NE(ordinary.find("REMOVED\2\5\2\3\1" + hidden + "\4"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, RenamedSkillKeepsItsIdAndRank)
{
	using parser_wrapper::DataNode;
	SetSkill(ch, ESkill::kPunch, 50);
	const auto id = "KIND\2SKILL\1ID\2" + std::to_string(to_underlying(ESkill::kPunch)) + "\1";
	const auto first = Request("REPORT", "SKILLS");
	ASSERT_NE(first.find(id), std::string::npos);
	const std::string path = std::string(BYLINS_SOURCE_ROOT) + "/lib.template/cfg/messages/ru/skill_msg.xml";
	DataNode names(path);
	DataNode skills(std::string("cfg/skills.xml"));
	for (auto item : names.Children("msg_sheaf"))
	{
		const auto* key = item.GetValue("id");
		if (key && std::string_view(key) == "kPunch")
		{
			ASSERT_TRUE(item.GoToChild("name"));
			ASSERT_TRUE(item.SetValue("val", "бой на кулаках"));
			break;
		}
	}
	MUD::SkillMessages().Reload(names.Children());
	MUD::Skills().Reload(skills.Children("skill"));
	const auto renamed = Tick();
	MUD::SkillMessages().Reload(DataNode(path).Children());
	MUD::Skills().Reload(skills.Children("skill"));
	EXPECT_NE(renamed.find("FULL\2" "0"), std::string::npos);
	EXPECT_NE(renamed.find(id + "NAME\2бой на кулаках\1RANK\2" "50"), std::string::npos);
	EXPECT_NE(renamed.find("REMOVED\2\5\6"), std::string::npos);
	EXPECT_NE(Tick().find(id + "NAME\2" + MUD::Skill(ESkill::kPunch).GetName()), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, ADisabledFeatIsRemovedUntilTheRegistryIsRestored)
{
	ch->real_abils.Feats.set(to_underlying(EFeat::kSpellSubstitute));
	const auto feat = "KIND\2FEAT\1ID\2" + std::to_string(to_underlying(EFeat::kSpellSubstitute));
	ASSERT_NE(Request("REPORT", "SKILLS").find(feat), std::string::npos);
	parser_wrapper::DataNode data(std::string("cfg/feats.xml"));
	MUD::Feats().Reload(data.Children("empty"));
	const auto disabled = Tick();
	MUD::Feats().Reload(data.Children("feat"));
	EXPECT_NE(disabled.find(feat), std::string::npos);
	EXPECT_LT(disabled.find("REMOVED"), disabled.find(feat));
	EXPECT_TRUE(ch->HaveFeat(EFeat::kSpellSubstitute));
	const auto restored = Tick();
	EXPECT_LT(restored.find(feat), restored.find("REMOVED"));
	EXPECT_NE(restored.find("AVAILABLE"), std::string::npos);
}

TEST_F(MSDP_Books, ArenaHidesPermanentSpellsFromBothViews)
{
	GET_SPELL_TYPE(ch, light) = ESpellType::kTemp;
	world[ch->in_room]->set_flag(ERoomFlag::kDominationArena);
	const auto arena = Request("REPORT");
	EXPECT_EQ(arena.find(SpellId(cure)), std::string::npos);
	EXPECT_NE(arena.find(SpellId(light)), std::string::npos);
	char availability[] = "availability";
	DoSpells(ch, availability, 0, 0);
	const std::string text(desc.output);
	EXPECT_NE(text.find("Видимые ограничения"), std::string::npos);
	EXPECT_EQ(text.find(MUD::Spell(cure).GetName()), std::string::npos);
	EXPECT_NE(text.find(MUD::Spell(light).GetName()), std::string::npos);
	world[ch->in_room]->unset_flag(ERoomFlag::kDominationArena);
	const auto outside = Tick();
	EXPECT_NE(outside.find(SpellId(cure)), std::string::npos);
	EXPECT_EQ(outside.find(SpellId(light)), std::string::npos);
	ch->SetPosition(EPosition::kSit);
	EXPECT_EQ(VisibleSpellBlock(ch, cure), SpellBlock::kPosition);
	ch->SetPosition(EPosition::kSleep);
	const auto before = desc.bufptr;
	DoSpells(ch, availability, 0, 0);
	const std::string sleeping(desc.output + before);
	EXPECT_EQ(sleeping.find("Видимые ограничения"), std::string::npos);
	EXPECT_NE(sleeping.find("Вам доступна"), std::string::npos);
}

TEST_F(MSDP_Books, QueueAliasPreservesOrderAndMalformedCommandDoesNotEnqueue)
{
	char bad[] = "лечение";
	do_memorize(ch, bad, 0, 0);
	EXPECT_TRUE(ch->mem_queue.Empty());
	EXPECT_NE(std::string(desc.output).find("в символы"), std::string::npos);
	GET_SPELL_TYPE(ch, light) = ESpellType::kKnow;
	MemQ_remember(ch, cure);
	MemQ_remember(ch, light);
	const auto before = desc.bufptr;
	char queue[] = "  queue";
	do_memorize(ch, queue, 0, 0);
	const std::string text(desc.output + before);
	EXPECT_LT(text.find(MUD::Spell(cure).GetName()), text.find(MUD::Spell(light).GetName()));
	EXPECT_NE(text.find(MUD::Spell(light).GetName()), std::string::npos);
	EXPECT_EQ(MemorizationOrder(ch).size(), 2u);
}

TEST_F(MSDP_Books, ArenaPrivilegeMatchesTextAndIsRevokedOnDemotion)
{
	world[ch->in_room]->set_flag(ERoomFlag::kDominationArena);
	ch->set_name("Стрибог");
	ch->set_level(kLvlGreatGod);
	const auto privileged = Request("REPORT");
	EXPECT_NE(privileged.find(SpellId(cure)), std::string::npos);
	char availability[] = "доступность";
	DoSpells(ch, availability, 0, 0);
	EXPECT_NE(std::string(desc.output).find(MUD::Spell(cure).GetName()), std::string::npos);
	ch->set_name("Ученик");
	ch->set_level(30);
	const auto removed = Tick();
	EXPECT_NE(removed.find(SpellId(cure)), std::string::npos);
	EXPECT_LT(removed.find("REMOVED"), removed.find(SpellId(cure)));
	const auto start = desc.bufptr;
	DoSpells(ch, availability, 0, 0);
	EXPECT_EQ(std::string(desc.output + start).find(MUD::Spell(cure).GetName()), std::string::npos);
}

TEST_F(MSDP_Books, LevelRequirementAppliesEvenWithFreeCircleSlots)
{
	ch->set_remort(2);
	ch->set_level(27);
	const auto before = Request("REPORT");
	ASSERT_NE(before.find("CIRCLE\2" "6\1FREE\2"), std::string::npos);
	GET_SPELL_TYPE(ch, ESpell::kSummon) = ESpellType::kKnow;
	GET_SPELL_MEM(ch, ESpell::kSummon) = 1;
	const auto under_level = Tick();
	EXPECT_NE(under_level.find(SpellId(ESpell::kSummon)), std::string::npos);
	EXPECT_EQ(under_level.find("FREE_SLOTS"), std::string::npos);
	ch->set_level(28);
	EXPECT_NE(Tick().find("FREE_SLOTS"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(ch, ESpell::kSummon), 1);
}

TEST_F(MSDP_Books, RestrictedSpellsDoNotConsumeFreeSlots)
{
	const auto first = Request("REPORT");
	ASSERT_NE(first.find("FREE_SLOTS"), std::string::npos);
	constexpr auto restricted = ESpell::kSummon;
	GET_SPELL_TYPE(ch, restricted) = ESpellType::kKnow;
	GET_SPELL_MEM(ch, restricted) = 1;
	const auto locked = Tick();
	EXPECT_NE(locked.find(SpellId(restricted)), std::string::npos);
	EXPECT_NE(locked.find("CIRCLE\2" + std::to_string(kMaxMemoryCircle)), std::string::npos);
	EXPECT_EQ(locked.find("FREE_SLOTS"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(ch, restricted), 1);
	ch->set_remort(2);
	const auto unlocked = Tick();
	EXPECT_NE(unlocked.find(SpellId(restricted)), std::string::npos);
	EXPECT_NE(unlocked.find("CIRCLE\2" "6\1CASTS_LEFT"), std::string::npos);
	ch->set_level(1);
	EXPECT_NE(Tick().find("FREE_SLOTS"), std::string::npos);
	EXPECT_EQ(GET_SPELL_MEM(ch, restricted), 1);
}

TEST_F(MSDP_Books, TimerCorrectsLargeDriftOnly)
{
	MemQ_remember(ch, cure);
	const auto full = Request("REPORT");
	ASSERT_NE(full.find("NEXT_READY_SEC"), std::string::npos);
	ch->mem_queue.stored = 1;
	EXPECT_TRUE(Tick().empty());
	ch->mem_queue.stored = PreviewSpellManacost(ch, cure);
	const auto correction = Tick();
	EXPECT_NE(correction.find("NEXT_READY_SEC"), std::string::npos);
	EXPECT_EQ(correction.find("FREE_SLOTS"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

TEST_F(MSDP_Books, LongQueueTimeUsesTheSameWholeMinutesAsText)
{
	GET_SPELL_TYPE(ch, ESpell::kBless) = ESpellType::kKnow;
	MemQ_remember(ch, ESpell::kBless);
	ASSERT_FALSE(ch->mem_queue.Empty());
	// Герой потерял уровень, пока заклинание оставалось в очереди.
	ch->set_level(1);
	const auto full = Request("REPORT");
	const auto field = full.find("NEXT_READY_SEC\2");
	ASSERT_NE(field, std::string::npos);
	const auto seconds = std::stoi(full.substr(field + std::string_view("NEXT_READY_SEC\2").size()));
	EXPECT_GE(seconds, 6000);
	EXPECT_EQ(seconds % 60, 0);
	EXPECT_TRUE(Tick().empty());
	EXPECT_FALSE(ch->mem_queue.Empty());
}

TEST_F(MSDP_Books, WakingWithoutCirclesSendsAnEmptySlotList)
{
	ch->set_class(ECharClass::kWarrior);
	ch->SetPosition(EPosition::kSleep);
	EXPECT_EQ(Request("REPORT").find("FREE_SLOTS"), std::string::npos);
	ch->SetPosition(EPosition::kStand);
	const auto awake = Tick();
	EXPECT_NE(awake.find("MEMORY\2" "1"), std::string::npos);
	EXPECT_NE(awake.find("FREE_SLOTS\2\5\6"), std::string::npos);
	EXPECT_TRUE(Tick().empty());
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
