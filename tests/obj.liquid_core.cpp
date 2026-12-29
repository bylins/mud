#include <gtest/gtest.h>

#include "engine/entities/obj_data.h"

namespace {

constexpr ObjVnum kJarVnum = 100700;

using EKey = ObjVal::EValueKey;

// issue.magic-items-hotfix: у сосуда и фонтана val[0..2] переехали в ключи ObjVal
// (kLiquidCapacity / kLiquidCurrent / kLiquidType); с issue #4489 слотов нет вовсе.
ObjData::shared_ptr MakeDrinkContainer(int capacity, int current) {
	auto prototype = std::make_shared<CObjectPrototype>(kJarVnum);
	auto jar = std::make_shared<ObjData>(*prototype);
	jar->set_type(EObjType::kLiquidContainer);
	jar->SetValue(EKey::kLiquidCapacity, capacity);
	jar->SetValue(EKey::kLiquidCurrent, current);
	return jar;
}

// issue #3727: раньше ObjVal::set удалял запись при отрицательном значении, а чтение на
// пропавшем ключе откатывалось на сырой val[] -- недостача читалась как 0, на этом погорел
// перелив. С issue #4489 ключ хранит любое число, и уход в минус виден как есть. Код,
// считающий объем жидкости, по-прежнему клампит сам (перелив считает через min()).
TEST(ObjLiquidCore, SubtractingBelowZeroStoresTheDeficit) {
	const auto jar = MakeDrinkContainer(500, 144);

	jar->SetValue(EKey::kLiquidCurrent, jar->GetValue(EKey::kLiquidCurrent) - 500);

	EXPECT_EQ(-356, jar->GetValue(EKey::kLiquidCurrent));
}

// Перелив теперь считает объем через min() и в минус не уходит -- проверяем ту самую
// арифметику: из ведра на 144 глотка в пустую бочку на 500 переливается ровно 144.
TEST(ObjLiquidCore, PourTransfersNoMoreThanTheSourceHolds) {
	const auto bucket = MakeDrinkContainer(144, 144);
	const auto barrel = MakeDrinkContainer(500, 0);

	const int free_space = barrel->GetValue(EKey::kLiquidCapacity) - barrel->GetValue(EKey::kLiquidCurrent);
	const int amount = std::min(free_space, bucket->GetValue(EKey::kLiquidCurrent));
	bucket->SetValue(EKey::kLiquidCurrent, bucket->GetValue(EKey::kLiquidCurrent) - amount);
	barrel->SetValue(EKey::kLiquidCurrent, barrel->GetValue(EKey::kLiquidCurrent) + amount);

	EXPECT_EQ(144, amount);
	EXPECT_EQ(144, barrel->GetValue(EKey::kLiquidCurrent));
	EXPECT_EQ(0, bucket->GetValue(EKey::kLiquidCurrent));
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
