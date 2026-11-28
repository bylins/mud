/**
 \file group_formation.h - a part of the Bylins engine.
 \brief Строй ("держать строй"): кто кого закрывает и с каким шансом перехватывает удар.

 Строевик закрывает не всю группу, а свой список людей: дружинник до шести, прочие строевые
 классы до трех, себя строевик в список не пишет. Списки раздаются по пирамиде -- сначала
 дружинники с лучшим "спасти", потом остальные, -- а за спиной первыми закрывают самых
 хрупких. Кого держит "прикрыть", в списки не попадает: его закрывает прикрывающий.

 Шанс перехвата -- один бросок строевика против защиты моба (половина спасброска реакции по
 модулю). Сила умения проходит через кривую с коленом на 200: слабый строевик заметно
 слабее, к 30-40 перевоплощениям сила почти у потолка, дальше растет медленно. Лидер с
 "десяцким" не бросает отдельно, а слегка сдвигает шанс строевика.
*/

#ifndef BYLINS_SRC_GAMEPLAY_FIGHT_GROUP_FORMATION_H_
#define BYLINS_SRC_GAMEPLAY_FIGHT_GROUP_FORMATION_H_

#include <vector>

namespace group_formation {

// Колено кривой силы: ниже каждое недостающее очко отнимает kBelowKneeFactor очков, выше
// каждое очко считается за kAboveKneeFactor.
constexpr double kKnee = 200.0;
constexpr double kBelowKneeFactor = 1.75;
constexpr double kAboveKneeFactor = 0.3;
// Шанс при равенстве силы и защиты, и сколько очков перевеса дают один процент.
constexpr double kEvenChance = 50.0;
constexpr double kPointsPerPercent = 5.0;
constexpr int kMinChance = 5;
constexpr int kMaxChance = 95;
// Лидер: качество команды считается той же кривой против постоянной сложности, без защиты
// моба -- командует он своими. Надбавка к шансу строя = (качество - kLeaderPivot) / kLeaderDivider.
constexpr double kLeaderDifficulty = 100.0;
constexpr double kLeaderPivot = 40.0;
constexpr double kLeaderDivider = 5.0;
// Сколько человек за спиной закрывает строевик (себя он не считает).
constexpr int kGuardCoverCapacity = 6;
constexpr int kOtherCoverCapacity = 3;

// Сила умения после кривой с коленом.
double ApplySkillCurve(double strength);
// Защита моба: половина его спасброска по модулю. Положительный спасбросок -- ошибка данных,
// он читается так же, как отрицательный того же размера.
double CalcDefence(int saving);
// Шанс строя в процентах до учета лидера, не обрезанный пределами.
double CalcRawChance(double strength, double defence);
// Надбавка лидера в процентных пунктах (может быть отрицательной у слабого лидера).
double CalcLeaderBonus(double leader_strength);
// Итоговый шанс перехвата в процентах, в пределах [kMinChance, kMaxChance].
int CalcChance(double strength, double defence, double leader_bonus);

struct Member {
	bool in_formation{false};		// стоит в строю и способен прикрыть прямо сейчас
	bool is_guard{false};			// дружинник
	int rescue{0};					// умение "спасти"
	int max_hp{0};
	bool personally_protected{false};	// его прямо сейчас держит "прикрыть"
	bool excluded{false};			// лошадь или компаньон: строй их не закрывает
};

inline constexpr int kNoCover = -1;

// Для каждого участника -- индекс строевика, который его закрывает, или kNoCover.
// Строевики, прикрытые "прикрыть", исключенные и не влезшие в списки остаются kNoCover.
std::vector<int> AssignCover(const std::vector<Member> &members);

} // namespace group_formation

#endif // BYLINS_SRC_GAMEPLAY_FIGHT_GROUP_FORMATION_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
