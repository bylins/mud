// Отрава в еде и питье хранится в ключе kLiquidPoison (issue #4489, подготовка миграции obj val).
//
// Старое val[3] == 1 ("отравлено") при загрузке переносится в kLiquidPoison и обнуляется
// (ConvertDrinkPoisonField). Но "съесть" проверяло сырое val[3], поэтому отравленная еда из мира
// не травила, а заклинание "отравить" писало val[3] = 1, и питьё становилось ядовитым лишь после
// перезагрузки предмета.

#include "engine/entities/obj_data.h"
#include "engine/entities/char_data.h"
#include "engine/ui/cmd/do_eat.h"
#include "engine/structs/structs.h"
#include "gameplay/handlers/spell_handlers.h"
#include "gameplay/magic/magic.h"
#include "gameplay/mechanics/condition.h"
#include "simulator/character_builder.h"
#include "engine/entities/entities_constants.h"
#include "utils/utils.h"
#include "gameplay/mechanics/inventory.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/world_objects.h"
#include "engine/core/obj_handler.h"

#include <gtest/gtest.h>

#include <cstring>

namespace obj_poison_key_test {

constexpr ObjVnum kItemVnum = 100710;

ObjData::shared_ptr MakeItem(EObjType type, const char *name) {
	const auto prototype = std::make_shared<CObjectPrototype>(kItemVnum);
	auto obj = std::make_shared<ObjData>(*prototype);
	obj->set_type(type);
	obj->set_aliases(name);
	obj->set_short_description(name);
	return obj;
}

int Poison(const ObjData::shared_ptr &obj) {
	return obj->GetPotionValueKey(ObjVal::EValueKey::kLiquidPoison);
}

EStageResult CastPoisonOn(const ObjData::shared_ptr &obj) {
	simulator::CharacterBuilder builder;
	builder.make_basic_player(static_cast<short>(ECharClass::kSorcerer), 30);
	const auto caster = builder.get();
	ActionContext ctx(caster.get(), ESpell::kPoison, 30, RollResult{});
	ctx.ovict = obj.get();
	return handlers::AlterPoison(ctx);
}

bool IsPoisoned(const CharData::shared_ptr &ch) {
	for (const auto &af : ch->affected) {
		if (af->affect_type == EAffect::kPoisoned) {
			return true;
		}
	}
	return false;
}

TEST(ObjPoisonKey, PoisonSpellStoresTheKeyOnFoodAndDrink) {
	for (const auto type : {EObjType::kFood, EObjType::kLiquidContainer, EObjType::kFountain}) {
		const auto obj = MakeItem(type, "миска");

		EXPECT_EQ(EStageResult::kSuccess, CastPoisonOn(obj));
		EXPECT_GT(Poison(obj), 0) << "type " << static_cast<int>(type);
		EXPECT_EQ(0, obj->get_val(3)) << "the raw slot is no longer written";
	}
}

TEST(ObjPoisonKey, PoisonSpellFailsOnPoisonedOrInedibleItems) {
	const auto poisoned = MakeItem(EObjType::kFood, "миска");
	poisoned->SetPotionValueKey(ObjVal::EValueKey::kLiquidPoison, 1);
	EXPECT_EQ(EStageResult::kFail, CastPoisonOn(poisoned));

	const auto sword = MakeItem(EObjType::kWeapon, "меч");
	EXPECT_EQ(EStageResult::kFail, CastPoisonOn(sword));
	EXPECT_LT(Poison(sword), 0);
}

// "Попробовать" еду, лежащую в инвентаре: предмет должен быть в мире (world_objects), иначе
// PlaceObjToInventory его не возьмёт.
class ObjPoisonKeyEat : public ::testing::Test {
 protected:
	void SetUp() override {
		builder_.make_basic_player(static_cast<short>(ECharClass::kSorcerer), 30);
		ch_ = builder_.get();
		GET_COND(ch_, condition::kFull) = 24;

		auto rnum = GetObjRnum(kItemVnum);
		if (rnum < 0) {
			rnum = static_cast<ObjRnum>(obj_proto.add(std::make_shared<CObjectPrototype>(kItemVnum), kItemVnum));
		}
		food_ = world_objects.create_raw_from_prototype_by_rnum(rnum);
		food_->set_type(EObjType::kFood);
		food_->set_aliases("хлеб");
		food_->set_short_description("хлеб");
		food_->set_val(0, 5);
		PlaceObjToInventory(food_.get(), ch_.get());
	}

	void TearDown() override {
		if (food_->get_carried_by()) {
			RemoveObjFromChar(food_.get());
		}
		world_objects.remove(food_.get());
	}

	void Taste() {
		char argument[] = "хлеб";
		do_eat(ch_.get(), argument, 0, kScmdTaste);
	}

	simulator::CharacterBuilder builder_;
	CharData::shared_ptr ch_;
	ObjData::shared_ptr food_;
};

// Еда, отравленная в мире: после загрузки отрава уже в ключе, а val[3] обнулено.
TEST_F(ObjPoisonKeyEat, TastingPoisonedFoodPoisons) {
	ASSERT_EQ(ch_.get(), food_->get_carried_by());
	food_->SetPotionValueKey(ObjVal::EValueKey::kLiquidPoison, 1);

	Taste();

	EXPECT_TRUE(IsPoisoned(ch_));
	for (const auto &af : ch_->affected) {
		if (af->affect_type == EAffect::kPoisoned) {
			EXPECT_TRUE(af->battleflag.test(kAfCurable)) << "\"удалить яд\" должно снимать отраву из еды";
		}
	}
}

TEST_F(ObjPoisonKeyEat, TastingCleanFoodDoesNotPoison) {
	ASSERT_EQ(ch_.get(), food_->get_carried_by());

	Taste();

	EXPECT_LT(GET_COND(ch_, condition::kFull), 24) << "the food was tasted";
	EXPECT_FALSE(IsPoisoned(ch_));
}

}  // namespace obj_poison_key_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
