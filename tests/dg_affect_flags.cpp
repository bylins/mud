// dgaffect и флаги аффекта (#3675).
//
// Награды из триггеров ("свиток опыта": dgaffect %actor% *множитель 3 20 0) снимались магией: с
// переходом на affects.xml флаги из параметра dgaffect отбрасывались, и аффект получал флаги своего
// типа kWitchery, а там kAfDispellable. Теперь явные флаги задают тиканье, снятие и природу аффекта
// (kAfBuff/kAfDebuff -- бывший атрибут buff= типа) и переживают сейв: он пишет их полем '@', когда
// они не совпадают с affects.xml.

#include "char.utilities.hpp"

#include <gtest/gtest.h>

#include "engine/scripting/dg_affect_args.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/affects/affect_messages.h"
#include "engine/entities/room_data.h"
#include "gameplay/affects/affects_loader.h"
#include "utils/parser_wrapper.h"

#include <string>
#include "shipped_cfg.h"

namespace dg_affect_flags_test {

// --- Свойство ---

TEST(DgAffectProperty, ApplyById) {
	const auto p = dg_affect::FindProperty("kExpBonus");
	ASSERT_TRUE(p);
	EXPECT_EQ(p->kind, dg_affect::Property::EKind::kApply);
	EXPECT_EQ(p->location, EApply::kExpBonus);
}

TEST(DgAffectProperty, AffectById) {
	const auto p = dg_affect::FindProperty("kBlind");
	ASSERT_TRUE(p);
	EXPECT_EQ(p->kind, dg_affect::Property::EKind::kAffect);
	EXPECT_EQ(p->affect, EAffect::kBlind);
}

TEST(DgAffectProperty, ApplyByRussianName) {
	const auto strength = dg_affect::FindProperty("сила");
	ASSERT_TRUE(strength);
	EXPECT_EQ(strength->kind, dg_affect::Property::EKind::kApply);
	EXPECT_EQ(strength->location, EApply::kStr);

	// Так пишет награду свиток опыта.
	const auto multiplier = dg_affect::FindProperty("*множитель");
	ASSERT_TRUE(multiplier);
	EXPECT_EQ(multiplier->location, EApply::kExpBonus);
}

TEST(DgAffectProperty, UnknownAndNothingAreRejected) {
	EXPECT_FALSE(dg_affect::FindProperty("kNoSuchThing"));
	EXPECT_FALSE(dg_affect::FindProperty(""));
	EXPECT_FALSE(dg_affect::FindProperty("kNone"));      // прибавка к ничему -- не свойство
	EXPECT_FALSE(dg_affect::FindProperty("ничего"));
}

// --- Флаги ---

TEST(DgAffectFlags, ParsesNames) {
	std::string error;
	const auto flags = dg_affect::ParseFlags("kAfBuff|kAfCurable", error);
	ASSERT_TRUE(flags) << error;
	EXPECT_TRUE(flags->get(kAfBuff));
	EXPECT_TRUE(flags->get(kAfCurable));
	EXPECT_EQ(flags->count(), 2u);
}

TEST(DgAffectFlags, ParsesNumbers) {
	std::string error;
	const auto none = dg_affect::ParseFlags("0", error);
	ASSERT_TRUE(none);
	EXPECT_TRUE(none->empty());

	const auto pulse = dg_affect::ParseFlags("4", error);
	ASSERT_TRUE(pulse);
	EXPECT_TRUE(pulse->get(kAfPulsedec));
	EXPECT_EQ(pulse->count(), 1u);
}

TEST(DgAffectFlags, UnknownNameIsAnError) {
	std::string error;
	EXPECT_FALSE(dg_affect::ParseFlags("kAfBuff|kAfNoSuchFlag", error));
	EXPECT_NE(error.find("kAfNoSuchFlag"), std::string::npos);
}

TEST(DgAffectFlags, ExplicitZeroDropsDispellable) {
	// kWitchery в affects.xml: kAfDispellable. Явный 0 в триггере -- награда без него.
	const AffectFlags config{kAfDispellable};
	AffectFlags ignored;
	const auto flags = dg_affect::ComposeFlags(config, AffectFlags{}, ignored);
	EXPECT_TRUE(flags.empty());
	EXPECT_TRUE(ignored.empty());
}

TEST(DgAffectFlags, CategoryFlagsStayFromConfig) {
	// Разряды и обработчики, на которые опирается код, триггер не задаёт и не снимает.
	const AffectFlags config{kAfPoison, kAfMustBeHandled, kAfDispellable};
	AffectFlags ignored;
	const auto flags = dg_affect::ComposeFlags(config, AffectFlags{kAfDebuff, kAfEntanglement}, ignored);
	EXPECT_TRUE(flags.get(kAfPoison));
	EXPECT_TRUE(flags.get(kAfMustBeHandled));
	EXPECT_TRUE(flags.get(kAfDebuff));
	EXPECT_FALSE(flags.get(kAfDispellable));   // переопределяемый, в явных его нет
	EXPECT_FALSE(flags.get(kAfEntanglement));  // разряд из триггера не берётся...
	EXPECT_TRUE(ignored.get(kAfEntanglement)); // ...и об этом сообщается
}

// --- Природа аффекта ---

TEST(AffectBuffKind, ExactlyOneFlagIsClear) {
	EXPECT_EQ(affects::BuffKind(AffectFlags{kAfBuff}), affects::EBuff::kYes);
	EXPECT_EQ(affects::BuffKind(AffectFlags{kAfDebuff, kAfCurable}), affects::EBuff::kNo);
}

TEST(AffectBuffKind, BothOrNeitherIsAmbiguous) {
	EXPECT_EQ(affects::BuffKind(AffectFlags{}), affects::EBuff::kAmbiguous);
	EXPECT_EQ(affects::BuffKind(AffectFlags{kAfBuff, kAfDebuff}), affects::EBuff::kAmbiguous);
}

// --- Боевой конфиг ---

TEST(AffectsConfig, KindComesFromFlags) {
	REQUIRE_SHIPPED_CFG();
	// cfg/affects/affects.xml переведён на флаги (tools/migrate_cfg_3675_affect_buff.py): buff= в нём
	// нет, редактор его принимает, а природа читается из флагов типа.
	parser_wrapper::DataNode doc(std::string("cfg/affects/affects.xml"));
	affects::AffectsLoader loader;
	const auto validation = loader.Validate(doc);
	EXPECT_TRUE(validation.ok) << validation.error;
	loader.Load(doc);

	EXPECT_EQ(affects::BuffKind(affects::AffectFlagsByType(EAffect::kBlind)), affects::EBuff::kNo);
	EXPECT_EQ(affects::BuffKind(affects::AffectFlagsByType(EAffect::kSanctuary)), affects::EBuff::kYes);
	// Общая личность прибавок из триггеров: неоднозначна и снимаема, как до #3675.
	const auto &witchery = affects::AffectFlagsByType(EAffect::kWitchery);
	EXPECT_EQ(affects::BuffKind(witchery), affects::EBuff::kAmbiguous);
	EXPECT_TRUE(witchery.get(kAfDispellable));
}

// --- Сейв: поле '@' ---

TEST(AffectSavedFlags, EmptySetRoundTripsAsZero) {
	// Пустой набор пишется "@0" и читается обратно пустым -- "без флагов", а не "из конфига".
	AffectFlags none;
	std::string text = none.tascii(kFlagPlanes);
	utils::Trim(text);
	EXPECT_EQ(text, "0");
	AffectFlags read{kAfDispellable};
	read.from_string(text.c_str());
	EXPECT_TRUE(read.empty());
}

TEST(AffectSavedFlags, BuffFlagSurvivesSerialization) {
	const AffectFlags flags{kAfBuff, kAfCurable};
	std::string text = flags.tascii(kFlagPlanes);
	utils::Trim(text);
	AffectFlags read;
	read.from_string(text.c_str());
	EXPECT_EQ(read, flags);
}

// --- Персонаж: наложение и снятие ---

class RoomFixture {
	std::size_t saved_world_size_ = world.size();

 public:
	RoomRnum room_rn{0};

	RoomFixture() {
		// Пересчёт выходит сразу в kNowhere (нулевая комната): кладём пустоту и работаем во второй.
		while (world.size() < 2) {
			auto *room = new RoomData();
			room->vnum = kRoomVnum + static_cast<int>(world.size());
			world.push_back(room);
		}
		room_rn = static_cast<RoomRnum>(world.size() - 1);
	}

	~RoomFixture() {
		while (world.size() > saved_world_size_) {
			delete world.back();
			world.pop_back();
		}
	}

	static constexpr int kRoomVnum = 970300;
};

Affect<EApply> ScriptedApply(EApply location, int modifier, const AffectFlags &flags) {
	Affect<EApply> af;
	af.affect_type = EAffect::kWitchery;
	af.location = location;
	af.modifier = modifier;
	af.duration = 10;
	af.battleflag = flags;
	return af;
}

TEST(AffectOwnFlags, KeptAsGiven) {
	RoomFixture rooms;
	test_utils::CharacterBuilder builder;
	builder.create_new();
	const auto ch = builder.get();
	ch->in_room = rooms.room_rn;

	affect_to_char_with_own_flags(ch.get(), ScriptedApply(EApply::kExpBonus, 3, AffectFlags{kAfBuff}));
	ASSERT_EQ(ch->affected.size(), 1u);
	EXPECT_EQ(ch->affected.front()->battleflag, AffectFlags{kAfBuff});
	EXPECT_EQ(affects::AffectBuffKind(*ch->affected.front()), affects::EBuff::kYes);
}

TEST(AffectOwnFlags, ReimposeTakesNewFlags) {
	// Награда, выданная до #3675, висит со снимаемыми флагами конфига. Повторная выдача с явными
	// флагами должна их заменить, а не оставить снимаемыми.
	RoomFixture rooms;
	test_utils::CharacterBuilder builder;
	builder.create_new();
	const auto ch = builder.get();
	ch->in_room = rooms.room_rn;

	affect_to_char_with_own_flags(ch.get(), ScriptedApply(EApply::kExpBonus, 2, AffectFlags{kAfDispellable}));
	ImposeAffectWithOwnFlags(ch.get(), ScriptedApply(EApply::kExpBonus, 3, AffectFlags{}));
	ASSERT_EQ(ch->affected.size(), 1u);
	const auto &af = *ch->affected.front();
	EXPECT_TRUE(af.battleflag.empty());
	EXPECT_EQ(af.modifier, 3);
}

TEST(DgAffectRemove, OnlyTheNamedApplyGoes) {
	// kWitchery у всех прибавок из триггеров общий; снять надо одну, а не все.
	RoomFixture rooms;
	test_utils::CharacterBuilder builder;
	builder.create_new();
	const auto ch = builder.get();
	ch->in_room = rooms.room_rn;

	affect_to_char_with_own_flags(ch.get(), ScriptedApply(EApply::kExpBonus, 3, AffectFlags{kAfBuff}));
	affect_to_char_with_own_flags(ch.get(), ScriptedApply(EApply::kSavingWill, -30, AffectFlags{kAfDebuff}));
	ASSERT_EQ(ch->affected.size(), 2u);

	dg_affect::RemoveApply(ch.get(), EApply::kSavingWill);
	ASSERT_EQ(ch->affected.size(), 1u);
	EXPECT_EQ(ch->affected.front()->location, EApply::kExpBonus);
}

}  // namespace dg_affect_flags_test

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
