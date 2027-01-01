// Admin API: named object values (issue #4489). An object is read and written as {KEY: n} instead of
// value0..value3, and an editor learns from value_keys which keys the type carries.

#include <gtest/gtest.h>

#include "engine/network/admin_api/parsers.h"
#include "engine/network/admin_api/serializers.h"
#include "engine/entities/obj_data.h"
#include "utils/utils_parse.h"

#include <algorithm>
#include <memory>
#include <stdexcept>

namespace {

using EKey = ObjVal::EValueKey;
using nlohmann::json;

std::unique_ptr<CObjectPrototype> MakeSword() {
	text_id::Init();    // key names; idempotent
	auto sword = std::make_unique<CObjectPrototype>(100711);
	sword->set_type(EObjType::kWeapon);
	sword->SetValue(EKey::kDiceCount, 2);
	sword->SetValue(EKey::kAttackType, -1);
	return sword;
}

TEST(AdminApiObjValues, SerializesNamedValuesAndTheKeysOfTheType) {
	const auto sword = MakeSword();
	const auto out = admin_api::serializers::SerializeObject(*sword, 100711);
	EXPECT_FALSE(out.contains("type_specific"));
	EXPECT_EQ(2, out["values"]["DICE_COUNT"].get<int>());
	EXPECT_EQ(-1, out["values"]["ATTACK_TYPE"].get<int>());
	EXPECT_FALSE(out["values"].contains("DICE_SIDES")) << "the object has no such key";
	const auto &keys = out["value_keys"];
	EXPECT_NE(keys.end(), std::find(keys.begin(), keys.end(), "DICE_SIDES"));
	EXPECT_EQ(keys.end(), std::find(keys.begin(), keys.end(), "BOOK_KIND"));
}

TEST(AdminApiObjValues, ParsesNamedValues) {
	auto sword = MakeSword();
	admin_api::parsers::ParseObjectUpdate(sword.get(), json::parse(R"({"values": {"dice_sides": 6, "DICE_COUNT": 0}})"));
	EXPECT_EQ(6, sword->GetValue(EKey::kDiceSides));
	EXPECT_FALSE(sword->HasValue(EKey::kDiceCount)) << "0 removes the key";
	EXPECT_EQ(-1, *sword->FindValue(EKey::kAttackType)) << "a key not listed stays";

	EXPECT_THROW(admin_api::parsers::ParseObjectUpdate(sword.get(), json::parse(R"({"values": {"BOOK_KIND": 1}})")),
		std::invalid_argument);
	EXPECT_THROW(admin_api::parsers::ParseObjectUpdate(sword.get(), json::parse(R"({"values": {"NO_SUCH": 1}})")),
		std::invalid_argument);
}

// The type changed: keys of the old type go, the new type's keys come in the same request.
TEST(AdminApiObjValues, ATypeChangeDropsTheKeysOfTheOldType) {
	auto sword = MakeSword();
	admin_api::parsers::ParseObjectUpdate(sword.get(), json::parse(
		R"({"type": )" + std::to_string(static_cast<int>(EObjType::kArmor)) + R"(, "values": {"ARMOUR": 3}})"));
	EXPECT_EQ(EObjType::kArmor, sword->get_type());
	EXPECT_EQ(3, sword->GetValue(EKey::kArmour));
	EXPECT_FALSE(sword->HasValue(EKey::kDiceCount));
	EXPECT_FALSE(sword->HasValue(EKey::kAttackType));
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
