#include <gtest/gtest.h>

#if defined(WITH_LUAJIT_PROTOTYPE)

#include "lua_trigger_fixture.h"

#include "gameplay/affects/affect_data.h"
#include "gameplay/affects/affect_messages.h"
#include "gameplay/affects/affects_loader.h"
#include "gameplay/skills/skills.h"
#include "utils/parser_wrapper.h"

#include <string>

// Аффекты персонажа из Lua: аналог DG dgaffect, %ch.affectedby%, %ch.dispel%.

namespace {

class LuaCharAffectsTest : public lua_trigger_test::LuaTriggerTestBase {
 protected:
	static void SetUpTestSuite() {
		parser_wrapper::DataNode affects_doc(std::string("cfg/affects/affects.xml"));
		affects::AffectsLoader().Load(affects_doc);
		parser_wrapper::DataNode msg_doc(std::string("cfg/messages/ru/affect_msg.xml"));
		// Reload, а не Load: контейнер мог заполнить другой тест, повторный Load игнорируется.
		affects::AffectMessagesLoader().Reload(msg_doc);
	}

	void SetUp() override {
		LuaTriggerTestBase::SetUp();
		MakeRoom();
		owner_->in_room = top_of_world;
	}

	int CountAffects(EAffect type) const {
		int count = 0;
		for (const auto &af : owner_->affected) {
			if (af->affect_type == type) {
				++count;
			}
		}
		return count;
	}

	const Affect<EApply> *FindApply(EApply location) const {
		for (const auto &af : owner_->affected) {
			if (af->affect_type == EAffect::kWitchery && af->location == location) {
				return af.get();
			}
		}
		return nullptr;
	}
};

TEST_F(LuaCharAffectsTest, ApplyAddsAndRemovesOnlyThatApply) {
	EXPECT_EQ(RunScript("return ctx.owner:addAffect{ apply = 'kStr', value = 2, duration = 5 } and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:addAffect{ apply = 'ловкость', value = -1, duration = 5 } and 1 or 0"), 1);
	ASSERT_NE(FindApply(EApply::kStr), nullptr);
	EXPECT_EQ(FindApply(EApply::kStr)->modifier, 2);
	ASSERT_NE(FindApply(EApply::kDex), nullptr);
	EXPECT_EQ(FindApply(EApply::kDex)->modifier, -1);

	EXPECT_EQ(RunScript("return ctx.owner:affectModifier('kWitchery', 'сила')"), 2);
	EXPECT_EQ(RunScript("return ctx.owner:affectModifier('чары', 'kDex')"), -1);

	EXPECT_EQ(RunScript("return ctx.owner:removeApply('сила') and 1 or 0"), 1);
	EXPECT_EQ(FindApply(EApply::kStr), nullptr);
	EXPECT_NE(FindApply(EApply::kDex), nullptr);
	EXPECT_EQ(RunScript("return ctx.owner:affectModifier('kWitchery', 'kStr')"), 0);
	// Снимать уже нечего.
	EXPECT_EQ(RunScript("return ctx.owner:removeApply('kStr') and 1 or 0"), 0);
}

TEST_F(LuaCharAffectsTest, NamedAffectByIdOrRussianName) {
	EXPECT_EQ(RunScript("return ctx.owner:affectedBy('kBlind') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return ctx.owner:addAffect{ affect = 'слепота', duration = 3 } and 1 or 0"), 1);
	EXPECT_EQ(CountAffects(EAffect::kBlind), 1);
	EXPECT_EQ(RunScript("return ctx.owner:affectedBy('kBlind') and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:affectedBy('слепота') and 1 or 0"), 1);

	EXPECT_EQ(RunScript("return ctx.owner:removeAffect('kBlind') and 1 or 0"), 1);
	EXPECT_EQ(CountAffects(EAffect::kBlind), 0);
	EXPECT_EQ(RunScript("return ctx.owner:affectedBy('kBlind') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return ctx.owner:removeAffect('kBlind') and 1 or 0"), 0);
}

TEST_F(LuaCharAffectsTest, MultiWordRussianNameWithDots) {
	EXPECT_EQ(RunScript("return ctx.owner:addAffect{ affect = 'мантия.теней', duration = 3 } and 1 or 0"), 1);
	EXPECT_EQ(CountAffects(EAffect::kShadowCloak), 1);
	EXPECT_EQ(RunScript("return ctx.owner:affectedBy('kShadowCloak') and 1 or 0"), 1);
}

TEST_F(LuaCharAffectsTest, DurationUnitsMatchDgaffect) {
	// Без явных флагов -- как у dgaffect: CalcDuration(длительность * 2).
	RunScript("ctx.owner:addAffect{ apply = 'kStr', value = 1, duration = 4 }");
	ASSERT_NE(FindApply(EApply::kStr), nullptr);
	EXPECT_EQ(FindApply(EApply::kStr)->duration,
		CalcDuration(owner_.get(), owner_.get(), ESkill::kUndefined, 8, 0, 0, 0));

	// Тикает пульсами -- длительность в пульсах как есть.
	RunScript("ctx.owner:addAffect{ apply = 'kDex', value = 1, duration = 7, flags = { 'kAfPulsedec' } }");
	ASSERT_NE(FindApply(EApply::kDex), nullptr);
	EXPECT_EQ(FindApply(EApply::kDex)->duration, 7);

	// Боевой и пульсами -- раунды через CalcDuration без удвоения.
	RunScript("ctx.owner:addAffect{ apply = 'kCon', value = 1, duration = 3, "
		"flags = { 'kAfPulsedec', 'kAfBattledec' } }");
	ASSERT_NE(FindApply(EApply::kCon), nullptr);
	EXPECT_EQ(FindApply(EApply::kCon)->duration,
		CalcDuration(owner_.get(), owner_.get(), ESkill::kUndefined, 3, 0, 0, 0));
}

TEST_F(LuaCharAffectsTest, ExplicitFlagsReplaceSettableOnes) {
	// kWitchery в affects.xml снимается магией. Пустой список -- «без этих флагов».
	RunScript("ctx.owner:addAffect{ apply = 'kStr', value = 1, duration = 5, flags = {} }");
	ASSERT_NE(FindApply(EApply::kStr), nullptr);
	EXPECT_FALSE(FindApply(EApply::kStr)->battleflag.get(kAfDispellable));

	RunScript("ctx.owner:addAffect{ apply = 'kDex', value = 1, duration = 5, flags = { 'kAfBuff' } }");
	ASSERT_NE(FindApply(EApply::kDex), nullptr);
	EXPECT_TRUE(FindApply(EApply::kDex)->battleflag.get(kAfBuff));
	EXPECT_FALSE(FindApply(EApply::kDex)->battleflag.get(kAfDispellable));

	// Без flags -- всё из affects.xml.
	RunScript("ctx.owner:addAffect{ apply = 'kCon', value = 1, duration = 5 }");
	ASSERT_NE(FindApply(EApply::kCon), nullptr);
	EXPECT_TRUE(FindApply(EApply::kCon)->battleflag.get(kAfDispellable));
}

TEST_F(LuaCharAffectsTest, BadArgumentsChangeNothing) {
	const std::string cases[] = {
		"ctx.owner:addAffect{ affect = 'kNoSuchAffect', duration = 3 }",
		"ctx.owner:addAffect{ apply = 'kNoSuchApply', value = 1, duration = 3 }",
		"ctx.owner:addAffect{ apply = 'kStr', duration = 3 }",
		"ctx.owner:addAffect{ apply = 'kStr', value = 1, duration = 0 }",
		"ctx.owner:addAffect{ apply = 'kStr', value = 1, duration = -2 }",
		"ctx.owner:addAffect{ affect = 'kBlind', apply = 'kStr', value = 1, duration = 3 }",
		"ctx.owner:addAffect{ duration = 3 }",
		"ctx.owner:addAffect{ affect = 'kBlind', duration = 3, flags = { 'kAfNoSuchFlag' } }",
		// Разряд аффекта задаёт только affects.xml.
		"ctx.owner:addAffect{ affect = 'kBlind', duration = 3, flags = { 'kAfPoison' } }",
		"ctx.owner:addAffect('kBlind')",
	};
	for (const auto &call : cases) {
		// Ошибка аргументов -- false и строка в лог скрипта, а не ошибка Lua.
		EXPECT_EQ(RunScript("local ok, r = pcall(function() return " + call + " end)\n"
			"return (ok and r == false) and 1 or 0"), 1) << call;
	}
	EXPECT_TRUE(owner_->affected.empty());

	EXPECT_EQ(RunScript("return ctx.owner:affectedBy('kNoSuchAffect') == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:affectModifier('kWitchery', 'kNoSuchApply') == nil and 1 or 0"), 1);
	EXPECT_EQ(RunScript("return ctx.owner:removeAffect('kNoSuchAffect') and 1 or 0"), 0);
	EXPECT_EQ(RunScript("return ctx.owner:removeApply('ничего') and 1 or 0"), 0);
}

TEST_F(LuaCharAffectsTest, HasAffectUnknownNameIsFalse) {
	// Раньше ITEM_BY_NAME бросал исключение на неизвестное имя.
	EXPECT_EQ(RunScript("local ok, r = pcall(function() return ctx.owner:hasAffect('kNoSuchAffect') end)\n"
		"return (ok and r == false) and 1 or 0"), 1);
}

TEST_F(LuaCharAffectsTest, DispelRemovesOnlyDispellable) {
	RunScript("ctx.owner:addAffect{ affect = 'kBlind', duration = 3 }");
	RunScript("ctx.owner:addAffect{ apply = 'kStr', value = 2, duration = 5, flags = {} }");
	ASSERT_EQ(CountAffects(EAffect::kBlind), 1);
	ASSERT_NE(FindApply(EApply::kStr), nullptr);

	EXPECT_EQ(RunScript("return ctx.owner:dispel() and 1 or 0"), 1);
	EXPECT_EQ(CountAffects(EAffect::kBlind), 0);
	// Прибавка без kAfDispellable/kAfCurable остаётся.
	EXPECT_NE(FindApply(EApply::kStr), nullptr);
	EXPECT_EQ(RunScript("return ctx.owner:dispel() and 1 or 0"), 0);
}

} // namespace

#endif // WITH_LUAJIT_PROTOTYPE

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
