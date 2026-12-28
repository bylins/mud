// issue #3988: отбор аффектов для поля .dispel у dg-триггеров. Проверяем, что снимается ровно то,
// что снимает магия, а волшебство надетого и пакет призванного существа остаются на месте.

#include "char.utilities.hpp"

#include "gameplay/affects/affect_data.h"

#include <gtest/gtest.h>

namespace dispellable_affects_test {

void AddAffect(CharData *ch, EAffect affect_type, std::initializer_list<EAffFlag> flags) {
	auto af = std::make_shared<Affect<EApply>>();
	af->modifier = 0;
	af->location = EApply::kNone;
	af->duration = 10;
	af->affect_type = affect_type;
	af->battleflag = flags;
	ch->affected.push_back(af);
}

bool HasAffect(CharData *ch, EAffect affect_type) {
	for (const auto &af : ch->affected) {
		if (af->affect_type == affect_type) {
			return true;
		}
	}
	return false;
}

TEST(DispellableAffects, KeepsEquipmentAndCharmPackage) {
	test_utils::CharacterBuilder builder;
	builder.create_new();
	auto character = builder.get();

	AddAffect(character.get(), EAffect::kBless, {kAfDispellable});
	AddAffect(character.get(), EAffect::kPoisoned, {kAfCurable});
	AddAffect(character.get(), EAffect::kDetectInvisible, {kAfDispellable, kAfFromEquipment});
	AddAffect(character.get(), EAffect::kSanctuary, {kAfDispellable, kAfFromEquipment, kAfFromSet});
	AddAffect(character.get(), EAffect::kBlink, {kAfDispellable, kAfCharmBond});
	AddAffect(character.get(), EAffect::kHold, {});

	EXPECT_TRUE(RemoveDispellableAffects(character.get()));

	EXPECT_FALSE(HasAffect(character.get(), EAffect::kBless));
	EXPECT_FALSE(HasAffect(character.get(), EAffect::kPoisoned));
	EXPECT_TRUE(HasAffect(character.get(), EAffect::kDetectInvisible));
	EXPECT_TRUE(HasAffect(character.get(), EAffect::kSanctuary));
	EXPECT_TRUE(HasAffect(character.get(), EAffect::kBlink));
	EXPECT_TRUE(HasAffect(character.get(), EAffect::kHold));
	EXPECT_EQ(4u, character->affected.size());
}

TEST(DispellableAffects, ReportsNothingRemoved) {
	test_utils::CharacterBuilder builder;
	builder.create_new();
	auto character = builder.get();

	AddAffect(character.get(), EAffect::kDetectInvisible, {kAfDispellable, kAfFromEquipment});
	AddAffect(character.get(), EAffect::kHold, {});

	EXPECT_FALSE(RemoveDispellableAffects(character.get()));
	EXPECT_EQ(2u, character->affected.size());
}

// issue.4492: пул заклинательного снятия смотрит только на невещевые экземпляры.
TEST(DispellableAffects, SpellUnaffectSkipsEquipmentKeepsCastAndInnate) {
	const AffectFlags dispel_flags{kAfDispellable};

	Affect<EApply> from_item;
	from_item.affect_type = EAffect::kSanctuary;
	from_item.battleflag = {kAfDispellable, kAfFromEquipment};
	EXPECT_TRUE(IsEquipmentAffectInstance(from_item));
	EXPECT_FALSE(SpellUnaffectCanTarget(from_item, dispel_flags));

	Affect<EApply> from_set;
	from_set.affect_type = EAffect::kSanctuary;
	from_set.battleflag = {kAfDispellable, kAfFromEquipment, kAfFromSet};
	EXPECT_TRUE(IsEquipmentAffectInstance(from_set));
	EXPECT_FALSE(SpellUnaffectCanTarget(from_set, dispel_flags));

	Affect<EApply> cast_sanct;
	cast_sanct.affect_type = EAffect::kSanctuary;
	cast_sanct.battleflag = {kAfDispellable};
	EXPECT_FALSE(IsEquipmentAffectInstance(cast_sanct));
	EXPECT_TRUE(SpellUnaffectCanTarget(cast_sanct, dispel_flags));

	Affect<EApply> innate;
	innate.affect_type = EAffect::kSanctuary;
	innate.duration = -1;
	innate.battleflag = {kAfDispellable};
	EXPECT_TRUE(SpellUnaffectCanTarget(innate, dispel_flags));

	Affect<EApply> charm_bond;
	charm_bond.affect_type = EAffect::kBless;
	charm_bond.battleflag = {kAfDispellable, kAfCharmBond};
	EXPECT_FALSE(SpellUnaffectCanTarget(charm_bond, dispel_flags));
}

}   // namespace dispellable_affects_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
