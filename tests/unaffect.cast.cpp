// issue.4492: заклинания не снимают аффекты с вещей. Проверяем на настоящих заклинаниях из
// cfg/spells.xml. Ещё проверяем, что новая вещь вытесняет аффект старой и что моб не развеивает
// того, у кого бафы только с вещей.
//
// Персонаж колдует сам на себя, поэтому проверок ПК нет. Мир для этих тестов не нужен.

#include "char.utilities.hpp"

#include "engine/db/global_objects.h"
#include "engine/entities/obj_data.h"
#include "gameplay/affects/affect_data.h"
// Внутренний заголовок магии. Берём его, чтобы проверить только снятие: полному касту нужен мир.
#include "gameplay/magic/magic_internal.h"
#include "gameplay/magic/spells_info.h"
#include "utils/parser_wrapper.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>

// Функция из fight.cpp, в заголовке её нет.
bool HasDispellableBuff(const CharData *vict);

namespace unaffect_cast_test {

constexpr long kItemUid = 449200;

const AffectFlags kCast{kAfDispellable, kAfBuff};
const AffectFlags kItem{kAfDispellable, kAfBuff, kAfFromEquipment};
const AffectFlags kSet{kAfDispellable, kAfBuff, kAfFromEquipment, kAfFromSet};

class UnaffectCast : public ::testing::Test {
 protected:
	void SetUp() override {
		test_utils::CharacterBuilder builder;
		builder.create_new();
		ch_ = builder.get();
		ch_->in_room = kNowhere;
	}

	void TearDown() override {
		// Вещь удалит сам тест, поэтому забираем её у персонажа.
		ch_->equipment[EEquipPos::kFingerR] = nullptr;
	}

	void Add(EAffect type, const AffectFlags &flags) {
		auto af = std::make_shared<Affect<EApply>>();
		af->modifier = 0;
		af->location = EApply::kNone;
		af->duration = 10;
		af->affect_type = type;
		af->battleflag = flags;
		af->caster_id = flags.get(kAfFromEquipment) ? kItemUid : 0;
		ch_->affected.push_back(af);
	}

	void Wear() {
		item_ = std::make_shared<ObjData>(CObjectPrototype(4492));
		item_->set_uid(kItemUid);
		ch_->equipment[EEquipPos::kFingerR] = item_.get();
	}

	[[nodiscard]] long Count(EAffect type, bool from_item) const {
		return std::count_if(ch_->affected.begin(), ch_->affected.end(), [&](const auto &af) {
			return af->affect_type == type && af->battleflag.get(kAfFromEquipment) == from_item;
		});
	}

	void CastActions(ESpell spell_id, const talents_actions::Actions &actions) {
		ActionContext ctx(ch_.get(), spell_id, 30, RollResult{});
		ctx.UseExternalActions(&actions.list());
		ctx.cvict = ch_.get();
		CastUnaffects(ctx);
	}

	// Колдуем настоящее заклинание из cfg/spells.xml.
	void Cast(ESpell spell_id) {
		parser_wrapper::DataNode doc(std::string("cfg/spells.xml"));
		spells::SpellInfoBuilder builder;
		for (auto &node : doc.Children("spell")) {
			if (NAME_BY_ITEM<ESpell>(spell_id) != node.GetValue("id")) {
				continue;
			}
			const auto spell = builder.Build(node);
			ASSERT_TRUE(spell);
			ASSERT_FALSE(spell->actions.list().empty());
			CastActions(spell_id, spell->actions);
			return;
		}
		FAIL() << "no spell in cfg/spells.xml: " << NAME_BY_ITEM<ESpell>(spell_id);
	}

	CharData::shared_ptr ch_;
	std::shared_ptr<ObjData> item_;
};

// Случай из issue: один наколдованный баф, остальные с вещей. Выбор случайный, поэтому повторяем.
TEST_F(UnaffectCast, DispelMagicAlwaysFindsTheCastAffectAmongItems) {
	for (int i = 0; i < 50; ++i) {
		ch_->affected.clear();
		Add(EAffect::kDetectInvisible, kItem);
		Add(EAffect::kFly, kItem);
		Add(EAffect::kBless, kCast);
		Add(EAffect::kSanctuary, kSet);
		Add(EAffect::kInfravision, kItem);

		Cast(ESpell::kDispellMagic);

		ASSERT_EQ(Count(EAffect::kBless, false), 0) << "cast " << i;
		ASSERT_EQ(ch_->affected.size(), 4u) << "cast " << i;
	}
}

TEST_F(UnaffectCast, DispelMagicLeavesItemsAndSetsAlone) {
	Add(EAffect::kDetectInvisible, kItem);
	Add(EAffect::kSanctuary, kSet);

	Cast(ESpell::kDispellMagic);

	EXPECT_EQ(Count(EAffect::kDetectInvisible, true), 1);
	EXPECT_EQ(Count(EAffect::kSanctuary, true), 1);
}

// Один и тот же аффект и с вещи, и наколдован. Снимаем только наколдованный.
TEST_F(UnaffectCast, ItemTwinSurvivesAndTheItemIsNotSuppressed) {
	Wear();
	Add(EAffect::kSanctuary, kItem);
	Add(EAffect::kSanctuary, kCast);

	Cast(ESpell::kDispellMagic);

	EXPECT_EQ(Count(EAffect::kSanctuary, false), 0);
	EXPECT_EQ(Count(EAffect::kSanctuary, true), 1);
	EXPECT_FALSE(item_->is_affect_suppressed(EAffect::kSanctuary));
}

// "Силки" снимают один аффект из своего списка.
TEST_F(UnaffectCast, NamedAnyOfSkipsItems) {
	Add(EAffect::kFly, kItem);
	Add(EAffect::kFly, kCast);

	Cast(ESpell::kToils);

	EXPECT_EQ(Count(EAffect::kFly, false), 0);
	EXPECT_EQ(Count(EAffect::kFly, true), 1);
}

// "Воздушный щит" снимает все аффекты из своего списка.
TEST_F(UnaffectCast, NamedAllOfSkipsItems) {
	Add(EAffect::kIceShield, kItem);
	Add(EAffect::kFireShield, kItem);
	Add(EAffect::kIceShield, kCast);
	Add(EAffect::kFireShield, kCast);

	Cast(ESpell::kAirShield);

	EXPECT_EQ(Count(EAffect::kIceShield, false), 0);
	EXPECT_EQ(Count(EAffect::kFireShield, false), 0);
	EXPECT_EQ(Count(EAffect::kIceShield, true), 1);
	EXPECT_EQ(Count(EAffect::kFireShield, true), 1);
}

// Один и тот же аффект висит и как баф, и как дебаф. С debuff_only снимаем только дебаф.
TEST_F(UnaffectCast, DebuffOnlyWithNamedListKeepsTheBuff) {
	const char *src = "unaffect_cast_test.xml";
	{
		std::ofstream f(src);
		f << R"(<talent_actions><action>)"
			 R"(<unaffect affect_flags="kAfDispellable" dispel_bonus="100" debuff_only="Y">)"
			 R"(<remove any_of="kWitchery" /></unaffect></action></talent_actions>)";
	}
	talents_actions::Actions actions;
	{
		parser_wrapper::DataNode doc(src);
		actions.Build(doc);
	}
	std::remove(src);
	ASSERT_EQ(actions.list().size(), 1u);

	Add(EAffect::kWitchery, kCast);
	Add(EAffect::kWitchery, {kAfDispellable, kAfDebuff});

	// Шанс снять дебаф не выше 95%, поэтому пробуем несколько раз.
	for (int i = 0; i < 100 && ch_->affected.size() > 1; ++i) {
		CastActions(ESpell::kUndefined, actions);
	}

	ASSERT_EQ(ch_->affected.size(), 1u);
	EXPECT_TRUE(ch_->affected.front()->battleflag.get(kAfBuff));
}

TEST_F(UnaffectCast, CharmPackageIsKept) {
	Add(EAffect::kBless, {kAfDispellable, kAfBuff, kAfCharmBond});

	Cast(ESpell::kDispellMagic);

	EXPECT_EQ(Count(EAffect::kBless, false), 1);
}

// Призматическая аура вытесняет освящение с вещи, и оно гаснет на самой вещи.
TEST_F(UnaffectCast, EquippingAConflictStillSuppressesTheItem) {
	parser_wrapper::DataNode doc(std::string("cfg/spells.xml"));
	MUD::Spells().Reload(doc.Children("spell"));
	Wear();
	Add(EAffect::kSanctuary, kItem);
	Add(EAffect::kBless, kItem);

	DisplaceConflictingAffects(ch_.get(), EAffect::kPrismaticAura, 10.0);

	// Другим тестам нужен пустой список заклинаний, поэтому очищаем его за собой.
	MUD::Spells().Reload(doc.Children("no_such_node"));

	EXPECT_EQ(Count(EAffect::kSanctuary, true), 0);
	EXPECT_TRUE(item_->is_affect_suppressed(EAffect::kSanctuary));
	EXPECT_EQ(Count(EAffect::kBless, true), 1);
	EXPECT_FALSE(item_->is_affect_suppressed(EAffect::kBless));
}

// Моб не колдует развеивание на того, у кого бафы только с вещей.
TEST_F(UnaffectCast, MobAiIgnoresItemBuffs) {
	Add(EAffect::kSanctuary, kItem);
	Add(EAffect::kFly, kSet);
	EXPECT_FALSE(HasDispellableBuff(ch_.get()));

	Add(EAffect::kBless, kCast);
	EXPECT_TRUE(HasDispellableBuff(ch_.get()));
}

}  // namespace unaffect_cast_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
