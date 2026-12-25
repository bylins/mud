// Состязание удачи (AgainstRivalRoll::OppositeLuckTest) -- issue #4383.
//
// Мигалка жертвы проверяла удачу сравнением с броском d100, и мораль выше 100 (предел -- 200) срабатывала
// всегда. Теперь удача жертвы -- состязание с удачей атакующего, а у состязания есть по 5% бросков, которые
// выигрываются и проигрываются при любой морали.

#include <gtest/gtest.h>

#include "gameplay/abilities/abilities_rollsystem.h"
#include "gameplay/abilities/abilities_constants.h"
#include "engine/entities/char_data.h"
#include "gameplay/skills/skills.h"

namespace {

CharData::shared_ptr MakeMob(int morale) {
	auto mob = std::make_shared<CharData>();
	mob->SetNpcAttribute(true);
	mob->player_specials = player_special_data::s_for_mobiles;
	mob->set_rnum(-1);
	mob->SetFlag(EMobFlag::kNpc);
	mob->set_cha(0);
	GET_MORALE(mob) = morale;
	return mob;
}

constexpr int kRolls = 20000;

double WinShare(CharData *actor, CharData *rival) {
	int wins = 0;
	for (int i = 0; i < kRolls; ++i) {
		if (abilities_roll::AgainstRivalRoll::OppositeLuckTest(actor, rival)) {
			++wins;
		}
	}
	return 100.0 * wins / kRolls;
}

} // namespace

// Без удачи против наибольшей морали -- всё равно около 5% побед; прежде ни одной.
TEST(LuckContest, HopelessSideStillWinsForcedShare) {
	const auto weak = MakeMob(-50);
	const auto strong = MakeMob(200);
	const double share = WinShare(weak.get(), strong.get());
	EXPECT_GT(share, abilities::kLuckContestForcedPercent - 2.0);
	EXPECT_LT(share, abilities::kLuckContestForcedPercent + 2.0);
}

// И наоборот: наибольшая мораль проигрывает около 5% бросков.
TEST(LuckContest, OverwhelmingSideStillLosesForcedShare) {
	const auto weak = MakeMob(-50);
	const auto strong = MakeMob(200);
	const double share = WinShare(strong.get(), weak.get());
	EXPECT_GT(share, 100.0 - abilities::kLuckContestForcedPercent - 2.0);
	EXPECT_LT(share, 100.0 - abilities::kLuckContestForcedPercent + 2.0);
}

// Равная мораль -- около половины.
TEST(LuckContest, EqualMoraleAboutHalf) {
	const auto a = MakeMob(100);
	const auto b = MakeMob(100);
	const double share = WinShare(a.get(), b.get());
	EXPECT_GT(share, 45.0);
	EXPECT_LT(share, 57.0);
}

namespace {

struct LuckShares {
	double fail{0.0};
	double crit{0.0};
};

LuckShares LuckTestShares(CharData *actor, CharData *rival) {
	int fails = 0;
	int crits = 0;
	for (int i = 0; i < kRolls; ++i) {
		switch (MakeLuckTest(actor, rival)) {
			case ELuckTestResult::kLuckTestFail: ++fails; break;
			case ELuckTestResult::kLuckTestCriticalSuccess: ++crits; break;
			default: break;
		}
	}
	return {100.0 * fails / kRolls, 100.0 * crits / kRolls};
}

} // namespace

// Проверка удачи при умении: 5% бросков решают крит удачи, ещё 5% -- провал, и каждый требует ещё и
// выиграть (проиграть) состязание удачи. При равной удаче -- около 2,5% того и другого.
TEST(MakeLuckTest, EqualLuck_FailAndCritAboutTwoAndHalf) {
	const auto a = MakeMob(100);
	const auto b = MakeMob(100);
	const auto shares = LuckTestShares(a.get(), b.get());
	EXPECT_GT(shares.fail, 1.5);
	EXPECT_LT(shares.fail, 3.7);
	EXPECT_GT(shares.crit, 1.5);
	EXPECT_LT(shares.crit, 3.7);
}

// Удача 200 больше не отменяет провал и не упирается в 15% крита: против равной -- те же 2,5%. Против
// неудачливой жертвы -- почти все 5% бросков дают крит, провалов почти нет.
TEST(MakeLuckTest, OverwhelmingLuck_CritNearFivePercent) {
	const auto strong = MakeMob(200);
	const auto weak = MakeMob(-50);
	const auto shares = LuckTestShares(strong.get(), weak.get());
	EXPECT_GT(shares.crit, 3.8);
	EXPECT_LT(shares.crit, 5.8);
	EXPECT_LT(shares.fail, 0.8);
}

// Без жертвы соперник -- удача 0: неудачливый (удача ниже 0) почти всегда проваливает свои 5% бросков.
TEST(MakeLuckTest, NoVictim_RivalWithoutLuck) {
	const auto unlucky = MakeMob(-50);
	const auto shares = LuckTestShares(unlucky.get(), nullptr);
	EXPECT_GT(shares.fail, 3.8);
	EXPECT_LT(shares.fail, 5.8);
	EXPECT_LT(shares.crit, 0.8);
}
