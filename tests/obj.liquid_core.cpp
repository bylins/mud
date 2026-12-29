#include <gtest/gtest.h>

#include "engine/entities/obj_data.h"

namespace {

constexpr ObjVnum kJarVnum = 100700;

// issue.magic-items-hotfix: у сосуда и фонтана val[0..2] переехали в ключи ObjVal
// (kLiquidCapacity / kLiquidCurrent / kLiquidType), а сами val[] перестали быть
// источником правды.
ObjData::shared_ptr MakeDrinkContainer(int capacity, int current) {
	auto prototype = std::make_shared<CObjectPrototype>(kJarVnum);
	auto jar = std::make_shared<ObjData>(*prototype);
	jar->set_type(EObjType::kLiquidContainer);
	jar->set_val(0, capacity);
	jar->set_val(1, current);
	return jar;
}

TEST(ObjLiquidCore, ValuesRoundTripThroughObjVal) {
	const auto jar = MakeDrinkContainer(500, 144);

	EXPECT_EQ(500, GET_OBJ_VAL(jar, 0));
	EXPECT_EQ(144, GET_OBJ_VAL(jar, 1));
}

// issue #3727: раньше ObjVal::set удалял запись при отрицательном значении, а get_val на
// пропавшем ключе откатывался на сырой val[] -- недостача читалась как 0, на этом погорел
// перелив. С issue #4489 ключ хранит любое число, и уход в минус виден как есть. Код,
// считающий объем жидкости, по-прежнему клампит сам (перелив считает через min()).
TEST(ObjLiquidCore, SubtractingBelowZeroStoresTheDeficit) {
	const auto jar = MakeDrinkContainer(500, 144);

	jar->sub_val(1, 500);

	EXPECT_EQ(-356, GET_OBJ_VAL(jar, 1));
	EXPECT_EQ(-356, jar->GetValue(ObjVal::EValueKey::kLiquidCurrent));
}

// Перелив теперь считает объем через min() и в минус не уходит -- проверяем ту самую
// арифметику: из ведра на 144 глотка в пустую бочку на 500 переливается ровно 144.
TEST(ObjLiquidCore, PourTransfersNoMoreThanTheSourceHolds) {
	const auto bucket = MakeDrinkContainer(144, 144);
	const auto barrel = MakeDrinkContainer(500, 0);

	const int free_space = GET_OBJ_VAL(barrel, 0) - GET_OBJ_VAL(barrel, 1);
	const int amount = std::min(free_space, GET_OBJ_VAL(bucket, 1));
	bucket->sub_val(1, amount);
	barrel->add_val(1, amount);

	EXPECT_EQ(144, amount);
	EXPECT_EQ(144, GET_OBJ_VAL(barrel, 1));
	EXPECT_EQ(0, GET_OBJ_VAL(bucket, 1));
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
