// Состязание удачи (AgainstRivalRoll::OppositeLuckTest) -- issue #4383.
//
// Мигалка жертвы проверяла удачу сравнением с броском d100, и мораль выше 100 (предел -- 200) срабатывала
// всегда. Теперь удача жертвы -- состязание с удачей атакующего, а у состязания есть по 5% бросков, которые
// выигрываются и проигрываются при любой морали.

#include <gtest/gtest.h>

#include "gameplay/abilities/abilities_rollsystem.h"
#include "gameplay/abilities/abilities_constants.h"
#include "engine/entities/char_data.h"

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
