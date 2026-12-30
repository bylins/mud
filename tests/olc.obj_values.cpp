// issue #4489: the object editor edits the named values of the type, not val0..val3.

#include <gtest/gtest.h>

#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/olc/olc.h"
#include "utils/utils_parse.h"

#include <memory>
#include <string>

void oedit_parse(DescriptorData *d, char *arg);

namespace {

using EKey = ObjVal::EValueKey;

class OeditValues : public ::testing::Test {
 protected:
	void SetUp() override {
		text_id::Init();    // key names; idempotent
		d_.character = std::make_shared<CharData>();
		d_.olc = new olc_data();
		proto_ = std::make_unique<CObjectPrototype>(100711);
		d_.olc->obj = new ObjData(*proto_);
		d_.olc->obj->set_type(EObjType::kWeapon);
		d_.olc->mode = OEDIT_MAIN_MENU;
	}

	void TearDown() override {
		delete d_.olc->obj;
		delete d_.olc;
		d_.olc = nullptr;
		d_.character.reset();
	}

	void Type(const std::string &line) {
		std::string text = line;
		oedit_parse(&d_, text.data());
	}

	ObjData *Obj() { return d_.olc->obj; }

	DescriptorData d_;
	std::unique_ptr<CObjectPrototype> proto_;
};

TEST_F(OeditValues, AWeaponIsEditedByItsKeys) {
	Type("O");
	EXPECT_EQ(OEDIT_VALUES_MENU, d_.olc->mode);
	Type("1");    // DICE_COUNT
	EXPECT_EQ(OEDIT_VALUE_INPUT, d_.olc->mode);
	Type("4");
	EXPECT_EQ(4, Obj()->GetValue(EKey::kDiceCount));
	EXPECT_EQ(OEDIT_VALUES_MENU, d_.olc->mode);
	EXPECT_EQ(1, d_.olc->value) << "the object counts as modified";

	Type("2");    // DICE_SIDES, at most 50
	Type("60");
	EXPECT_FALSE(Obj()->HasValue(EKey::kDiceSides)) << "out of range is refused";
	EXPECT_EQ(OEDIT_VALUE_INPUT, d_.olc->mode) << "and asked again";
	Type("7");
	EXPECT_EQ(7, Obj()->GetValue(EKey::kDiceSides));

	Type("1");
	Type("0");
	EXPECT_FALSE(Obj()->HasValue(EKey::kDiceCount)) << "0 removes the value";
	Type("0");
	EXPECT_EQ(OEDIT_MAIN_MENU, d_.olc->mode);
}

TEST_F(OeditValues, ContainerFlagsAreToggled) {
	Obj()->set_type(EObjType::kContainer);
	Type("O");
	Type("2");    // CONTAINER_FLAGS
	EXPECT_EQ(OEDIT_VALUE_FLAGS, d_.olc->mode);
	Type("1");
	Type("3");
	EXPECT_EQ(EContainerFlag::kCloseable | EContainerFlag::kShutted,
		Obj()->GetValue(EKey::kContainerFlags));
	Type("1");
	EXPECT_EQ(EContainerFlag::kShutted, Obj()->GetValue(EKey::kContainerFlags));
	Type("0");
	EXPECT_EQ(OEDIT_VALUES_MENU, d_.olc->mode);
}

// The leftovers the boot conversion found came from type changes that kept the old values.
TEST_F(OeditValues, ATypeChangeDropsTheValuesOfTheOldType) {
	Obj()->SetValue(EKey::kDiceCount, 3);
	Obj()->SetValue(EKey::kAttackType, 12);
	d_.olc->mode = OEDIT_TYPE;
	Type(std::to_string(static_cast<int>(EObjType::kArmor)));
	EXPECT_EQ(EObjType::kArmor, Obj()->get_type());
	EXPECT_FALSE(Obj()->HasValue(EKey::kDiceCount));
	EXPECT_FALSE(Obj()->HasValue(EKey::kAttackType));
}

TEST_F(OeditValues, OnlyANumberChangesAValue) {
	Obj()->SetValue(EKey::kDiceCount, 3);
	Type("O");
	Type("1");    // DICE_COUNT
	Type("abc");
	EXPECT_EQ(3, Obj()->GetValue(EKey::kDiceCount)) << "not a number: refused";
	EXPECT_EQ(OEDIT_VALUE_INPUT, d_.olc->mode) << "and asked again";
	Type("");
	EXPECT_EQ(3, Obj()->GetValue(EKey::kDiceCount)) << "an empty line leaves the value";
	EXPECT_EQ(OEDIT_VALUES_MENU, d_.olc->mode);
	EXPECT_EQ(0, d_.olc->value) << "and nothing counts as modified";
}

// The content menus offer 0 as "exit".
TEST_F(OeditValues, ZeroLeavesABooksContent) {
	Obj()->set_type(EObjType::kBook);
	Obj()->SetValue(EKey::kBookContent, 5);
	Type("O");
	Type("2");    // BOOK_CONTENT
	Type("0");
	EXPECT_EQ(5, Obj()->GetValue(EKey::kBookContent));
	EXPECT_EQ(OEDIT_VALUES_MENU, d_.olc->mode);
}

// The content is a spell, skill, recipe or feat by the kind: a new kind asks for it again.
TEST_F(OeditValues, ANewBookKindAsksForTheContent) {
	Obj()->set_type(EObjType::kBook);
	Obj()->SetValue(EKey::kBookContent, 5);
	Type("O");
	Type("1");    // BOOK_KIND
	Type(std::to_string(EBook::kSkill));
	EXPECT_EQ(EBook::kSkill, Obj()->GetValue(EKey::kBookKind));
	EXPECT_FALSE(Obj()->HasValue(EKey::kBookContent)) << "the spell number means nothing for a skill book";
	EXPECT_EQ(OEDIT_VALUE_INPUT, d_.olc->mode) << "the content is asked for";
	Type("0");
	EXPECT_EQ(OEDIT_VALUES_MENU, d_.olc->mode);

	Obj()->SetValue(EKey::kBookContent, 5);
	Type("1");
	Type(std::to_string(EBook::kSkill));
	EXPECT_EQ(5, Obj()->GetValue(EKey::kBookContent)) << "the same kind keeps it";
	EXPECT_EQ(OEDIT_VALUES_MENU, d_.olc->mode);
}

TEST_F(OeditValues, ATypeWithoutValuesHasNoMenu) {
	Obj()->set_type(EObjType::kOther);
	Type("O");
	EXPECT_EQ(OEDIT_MAIN_MENU, d_.olc->mode);
}

}  // namespace

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
