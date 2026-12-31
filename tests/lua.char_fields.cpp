#include <gtest/gtest.h>

#if defined(WITH_LUA_SCRIPTING)

#include "lua_trigger_fixture.h"

#include "gameplay/mechanics/inventory.h"
#include "engine/db/global_objects.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/magic/spells_constants.h"
#include "gameplay/skills/skills.h"
#include "gameplay/skills/skills_info.h"
#include "utils/parser_wrapper.h"

#include <memory>
#include <string>

// Поля персонажа, инвентарь и умения из Lua: аналог DG %actor.str%, %actor.clan%,
// %actor.objs%, mskilladd и т. п.

namespace {

class LuaCharFieldsTest : public lua_trigger_test::LuaTriggerTestBase {
 protected:
	// skillAdd пишет через SetSkill, а тот молчит для умений, которых нет в реестре.
	static void SetUpTestSuite() {
		if (MUD::Skills().IsInvalid(ESkill::kBash)) {
			parser_wrapper::DataNode doc(std::string("cfg/skills.xml"));
			SkillsLoader().Load(doc);
		}
	}

	// GetSkillBonus и аффекты смотрят флаги комнаты: без комнаты персонаж висит в пустом мире.
	void SetUp() override {
		LuaTriggerTestBase::SetUp();
		MakeRoom();
		owner_->in_room = top_of_world;
	}

	void TearDown() override {
		if (player_) {
			player_->in_room = kNowhere;
			character_list.remove(player_);
			player_.reset();
		}
		LuaTriggerTestBase::TearDown();
	}

	// Игрок без клана и без соединения; ctx.victim в RunPlayerScript.
	CharData *MakePlayer() {
		player_ = std::make_shared<CharData>();
		player_->player_specials = std::make_shared<player_special_data>();
		player_->set_uid(911003);
		player_->set_level(10);
		// ctx.victim виден только в комнате события.
		player_->in_room = owner_->in_room;
		character_list.push_front(player_);
		chardata_by_uid[player_->get_uid()] = player_.get();
		return player_.get();
	}

	int RunPlayerScript(const std::string &source) {
		auto *prototype = AddPrototype(992000 + top_of_trigt, 0, 0, source);
		lua_scripting::LuaTriggerContext context;
		context.trigger = prototype;
		context.owner = owner_.get();
		context.victim = player_.get();
		context.trigger_type = MOB_TRIGGER;
		return lua_scripting::LuaScriptEngine::RunTrigger(prototype, context);
	}

	static std::string Id(ESkill skill) {
		return std::to_string(to_underlying(skill));
	}

	static std::string Id(ESpell spell) {
		return std::to_string(to_underlying(spell));
	}

	std::shared_ptr<CharData> player_;
};

TEST_F(LuaCharFieldsTest, StatsMatchEngineGetters) {
	owner_->set_str(17);
	owner_->set_str_add(3);
	owner_->set_cha(12);
	EXPECT_EQ(RunScript("return ctx.owner.str"), 17);
	EXPECT_EQ(RunScript("return ctx.owner.strAdd"), 3);
	EXPECT_EQ(RunScript("return ctx.owner.realStr"), static_cast<int>(GetRealStr(owner_.get())));
	EXPECT_EQ(RunScript("return ctx.owner.cha"), 12);
	EXPECT_EQ(RunScript("return ctx.owner.realCha"), static_cast<int>(GetRealCha(owner_.get())));
	EXPECT_EQ(RunScript("return (ctx.owner.int and ctx.owner.wis and ctx.owner.con and ctx.owner.dex"
		" and ctx.owner.intAdd and ctx.owner.realWis) and 1 or 0"), 1);
}

TEST_F(LuaCharFieldsTest, ClanIsNilWithoutClan) {
	MakePlayer();
	EXPECT_EQ(RunPlayerScript("return ctx.victim.clan == nil and 1 or 0"), 1);
	EXPECT_EQ(RunPlayerScript("return ctx.victim.clanRank"), 0);
	EXPECT_EQ(RunScript("return ctx.owner.clan == nil and 1 or 0"), 1);
}

TEST_F(LuaCharFieldsTest, PlayerAndMobFlags) {
	auto *player = MakePlayer();
	// Без соединения игрок -- в линкдропе, моб -- никогда.
	EXPECT_EQ(RunPlayerScript("return ctx.victim.linkdrop and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner.linkdrop and 1 or 0"), 0);

	EXPECT_EQ(RunPlayerScript("return ctx.victim.rentable and 1 or 0"), 1);
	player->player_specials->may_rent = 100;
	EXPECT_EQ(RunPlayerScript("return ctx.victim.rentable and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return ctx.owner.rentable and 1 or 0"), 1);

	player->player_specials->agressor = 4064;
	EXPECT_EQ(RunPlayerScript("return ctx.victim.agressor"), 4064);
	EXPECT_EQ(RunScript("return ctx.owner.agressor"), 0);

	EXPECT_EQ(RunScript("return ctx.owner.isCharmice and 1 or 0"), 0);
	EXPECT_EQ(RunPlayerScript("return ctx.victim.isKiller and 1 or 0"), 0);
}

TEST_F(LuaCharFieldsTest, MobFlagByIdAndUnknownName) {
	owner_->SetFlag(EMobFlag::kAgressive);
	EXPECT_EQ(RunScript("return ctx.owner:hasMobFlag('kAgressive') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:hasMobFlag('kSentinel') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return ctx.owner:hasMobFlag('kNoSuchFlag') == nil and 1 or 0"), 1);
}

TEST_F(LuaCharFieldsTest, ApplyValueSumsAllAffects) {
	Affect<EApply> first;
	first.affect_type = EAffect::kWitchery;
	first.location = EApply::kStr;
	first.modifier = 2;
	first.duration = 10;
	affect_to_char(owner_.get(), first);
	Affect<EApply> second = first;
	second.affect_type = EAffect::kBless;
	second.modifier = 3;
	affect_to_char(owner_.get(), second);

	EXPECT_EQ(RunScript("return ctx.owner:applyValue('kStr')"), 5);
	EXPECT_EQ(RunScript("return ctx.owner:applyValue('сила')"), 5);
	EXPECT_EQ(RunScript("return ctx.owner:applyValue('kDex')"), 0);
	EXPECT_EQ(RunScript("return ctx.owner:applyValue('kNoSuchApply') == nil and 1 or 0"), 1);
}

TEST_F(LuaCharFieldsTest, GroupListsLeaderAndGroupedFollowers) {
	EXPECT_EQ(RunScript("return #ctx.owner:group()"), 0);

	auto outsider = MakeMob(911004);
	owner_->char_specials.saved.affected_by.set(EAffect::kGroup);
	actor_->char_specials.saved.affected_by.set(EAffect::kGroup);
	actor_->set_master(owner_.get());
	outsider->set_master(owner_.get());
	owner_->followers.push_back(actor_.get());
	owner_->followers.push_back(outsider.get());

	// Из любого члена группы -- лидер первым, затем члены; последователь вне группы не входит.
	EXPECT_EQ(RunScript("local g = ctx.actor:group()\n"
		"return (#g == 2 and g[1].uid == ctx.owner.uid and g[2].uid == ctx.actor.uid) and 1 or 0"), 1);

	owner_->followers.clear();
	actor_->set_master(nullptr);
	outsider->set_master(nullptr);
	character_list.remove(outsider);
}

TEST_F(LuaCharFieldsTest, InventoryIsSnapshot) {
	auto *first = MakeObject();
	auto *second = MakeExtraObject();
	PlaceObjToInventory(first, owner_.get());
	PlaceObjToInventory(second, owner_.get());

	EXPECT_EQ(RunScript("return #ctx.owner:inventory()"), 2);
	// Удаление предметов в цикле не обрывает обход.
	EXPECT_EQ(RunScript("local n = 0\n"
		"for _, obj in ipairs(ctx.owner:inventory()) do obj:purge(); n = n + 1 end\n"
		"return n"), 2);
	world_objects.PurgeExtractedList();
	EXPECT_EQ(owner_->carrying, nullptr);
}

TEST_F(LuaCharFieldsTest, SkillAddClampsToOneAndCap) {
	const auto bash = Id(ESkill::kBash);
	EXPECT_EQ(RunScript("return ctx.owner:skillAdd(" + bash + ", 20)"), 20);
	EXPECT_EQ(RunScript("return ctx.owner:skillAdd(" + bash + ", -5)"), 15);
	// Вниз -- не меньше 1, как у DG mskilladd.
	EXPECT_EQ(RunScript("return ctx.owner:skillAdd(" + bash + ", -100)"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:skillAdd(" + bash + ", 100000)"), MUD::Skill(ESkill::kBash).cap);
	EXPECT_EQ(RunScript("return ctx.owner:skillAdd(" + bash + ", 'много') == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:skillAdd(-1, 5) == nil and 1 or 0"), 1);
}

TEST_F(LuaCharFieldsTest, MaxSkillAndRemortCap) {
	EXPECT_EQ(RunScript("return ctx.owner:maxSkill(" + Id(ESkill::kBash) + ")"),
		CalcSkillHardCap(owner_.get(), ESkill::kBash));
	EXPECT_EQ(RunScript("return ctx.owner.maxRemortSkill"), CalcSkillRemortCap(owner_.get()));
	EXPECT_EQ(RunScript("return ctx.owner:maxSkill(-1) == nil and 1 or 0"), 1);
}

TEST_F(LuaCharFieldsTest, SpellTypeAndCount) {
	const auto spell = Id(ESpell::kArmor);
	EXPECT_EQ(RunScript("return ctx.owner:spellType(" + spell + ")"), 0);
	EXPECT_EQ(RunScript("return ctx.owner:spellCount(" + spell + ")"), 0);
	GET_SPELL_TYPE(owner_.get(), ESpell::kArmor) = ESpellType::kKnow;
	GET_SPELL_MEM(owner_.get(), ESpell::kArmor) = 3;
	EXPECT_EQ(RunScript("return ctx.owner:spellType(" + spell + ")"), static_cast<int>(ESpellType::kKnow));
	EXPECT_EQ(RunScript("return ctx.owner:spellCount(" + spell + ")"), 3);
	EXPECT_EQ(RunScript("return ctx.owner:spellAdd(" + spell + ", 100)"), 50);
	EXPECT_EQ(RunScript("return ctx.owner:spellAdd(" + spell + ", -3)"), 47);
	EXPECT_EQ(RunScript("return ctx.owner:spellAdd(" + spell + ", -100)"), 0);
	EXPECT_EQ(RunScript("return ctx.owner:spellAdd(-1, 1) == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:spellType(-1) == nil and 1 or 0"), 1);
}

TEST_F(LuaCharFieldsTest, DirectSettersRespectNpcAndPlayerRestrictions) {
	auto *player = MakePlayer();
	owner_->set_max_hit(100);
	player->set_max_hit(100);

	EXPECT_EQ(RunScript("return ctx.owner:setMaxHp(150) and ctx.owner.maxHp == 150 and 1 or 0"), 1);
	EXPECT_EQ(owner_->get_max_hit(), 150);
	EXPECT_EQ(RunPlayerScript("return ctx.victim:setMaxHp(200) and 1 or 0"), 0);
	EXPECT_EQ(player->get_max_hit(), 100);

	EXPECT_EQ(RunPlayerScript("return ctx.victim:setMaxHpAdd(7) and ctx.victim.maxHpAdd == 7 and 1 or 0"), 1);
	EXPECT_EQ(player->get_hit_add(), 7);
	EXPECT_EQ(RunPlayerScript("return ctx.victim:setMaxMoveAdd(4) and ctx.victim.maxMoveAdd == 4 and 1 or 0"), 1);
	EXPECT_EQ(player->get_move_add(), 4);

	EXPECT_EQ(RunPlayerScript("return ctx.victim:setSizeAdd(5) == false and 1 or 0"), 1);
	EXPECT_EQ(RunPlayerScript("return ctx.victim:setDescription('x') == false and 1 or 0"), 1);
	EXPECT_EQ(RunPlayerScript("return ctx.victim:setName('x') == false and 1 or 0"), 1);
	EXPECT_EQ(RunPlayerScript("return ctx.victim:setCastSuccess(5) == false and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:setMana(10) == false and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:setLoadRoom(931001) == nil and 1 or 0"), 1);

	player->mem_queue.stored = 0;
	EXPECT_EQ(RunPlayerScript("return ctx.victim:setMana(12) and ctx.victim.mana == 12 and 1 or 0"), 1);
	EXPECT_EQ(player->mem_queue.stored, 12);
}

TEST_F(LuaCharFieldsTest, SpellTempRejectsBadArguments) {
	const auto spell = Id(ESpell::kArmor);
	EXPECT_EQ(RunScript("local ok, r = pcall(function() return ctx.owner:spellTemp(" + spell + ", 0) end)\n"
		"return (ok and r == false) and 1 or 0"), 1);
	EXPECT_EQ(RunScript("local ok, r = pcall(function() return ctx.owner:spellTemp(-1, 60) end)\n"
		"return (ok and r == false) and 1 or 0"), 1);
}

TEST_F(LuaCharFieldsTest, StatisticByCategory) {
	MakePlayer();
	player_->IncreaseStatistic(CharStat::MobRip, 4);
	EXPECT_EQ(RunPlayerScript("return ctx.victim:statistic(" + std::to_string(CharStat::MobRip) + ")"), 4);
	EXPECT_EQ(RunPlayerScript("return ctx.victim:statistic(9999) == nil and 1 or 0"), 1);
}

} // namespace

#endif // WITH_LUA_SCRIPTING

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
