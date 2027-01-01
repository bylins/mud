#include <gtest/gtest.h>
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
#include "engine/ui/cmd/do_spells.h"
#include "gameplay/mechanics/magic_item.h"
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

TEST_F(MSDP_Books, RepeatedRequestsCannotSuppressChangesOrBypassTheLimit)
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
	desc.msdp_support(false);
	desc.msdp_support(true);
	ASSERT_FALSE(Tick().empty());
	for (int i = 0; i < 3; ++i)
	{
		EXPECT_FALSE(Request("SEND").empty());
	}
	GET_SPELL_MEM(ch, cure) = 0;
	EXPECT_NE(Tick().find("NO_CASTS"), std::string::npos);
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
	MUD::RuneSpells()[cure] = {{vnum}, 1};
	spell_create[cure].runes = {{vnum, -1, -1}, -1, 1};
	EXPECT_EQ(Request("REPORT").find(SpellId(cure)), std::string::npos);
	ch->carrying = &rune;
	const auto ready = Tick();
	EXPECT_NE(ready.find(SpellId(cure)), std::string::npos);
	EXPECT_EQ(ready.find("CASTS_LEFT"), std::string::npos);
	char empty[] = "";
	DoSpells(ch, empty, 0, 0);
	EXPECT_EQ(rune.GetValue(Key::kIngredientLastUse), 12);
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
	EXPECT_FALSE(ListedSpell(ch, light, false));
	EXPECT_TRUE(ListedSpell(ch, light, true));
	EXPECT_FALSE(ListedSpell(ch, ESpell::kUndefined, true));
	EXPECT_TRUE(Tick().empty());
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
