/**
 \file group_formation.h - a part of the Bylins engine.
 \brief Строй ("держать строй"): с каким шансом строй перехватывает удар по тому, кто за спиной.

 Все, кто за спиной, прикрыты на равных: шанс один и тот же у кастера и у воина. Шанс растет с
 емкостью строя и падает с числом тех, кого надо закрыть. Дружинник весит в строю 6, прочие
 строевые классы по 3; себя строевик не считает. Кого держит "прикрыть", строй не забирает --
 его закрывает прикрывающий, поэтому богатырь в строю закрывает свои 3 и сверх них прикрытого.

 Удар по тому, кто за спиной, перехватывается так: сначала проверка покрытия (емкость строя
 против числа людей за спиной), затем один строевик, выбранный с весом по емкости, бросает
 "держать строй" (abilities/ability_chance.h). Провал удар дальше по строю не передает. Лидер
 с "десяцким" не бросает отдельно, а слегка сдвигает шанс строевика.
*/

#ifndef BYLINS_SRC_GAMEPLAY_FIGHT_GROUP_FORMATION_H_
#define BYLINS_SRC_GAMEPLAY_FIGHT_GROUP_FORMATION_H_

#include <vector>

namespace group_formation {

// Емкость строевика -- сколько человек за спиной он закрывает (себя он не считает).
constexpr int kGuardCoverCapacity = 6;
constexpr int kOtherCoverCapacity = 3;
// Лидер: качество команды -- шанс по той же кривой против постоянной сложности, без защиты
// моба (командует он своими). Надбавка к шансу строя = (качество - kLeaderPivot) / kLeaderDivider.
constexpr double kLeaderDifficulty = 100.0;
constexpr double kLeaderPivot = 40.0;
constexpr double kLeaderDivider = 5.0;
// Строй держится плечом к плечу: бросок "держать строй" получает надбавку в процентных пунктах
// сверх общей кривой -- kFormationChanceBonus одному строевику и kFormationStepBonus за каждого
// следующего в клетке (двое -- +24, четверо -- +42). Только строй: порез, метание и прочие
// броски ее не видят.
constexpr double kFormationChanceBonus = 15.0;
constexpr double kFormationStepBonus = 9.0;

// Надбавка строя к броску "держать строй" при skirmishers активных строевиках в клетке.
double CalcFormationBonus(int skirmishers);

// Надбавка лидера в процентных пунктах (у слабого лидера бывает отрицательной).
double CalcLeaderBonus(double leader_strength);

struct Member {
	bool in_formation{false};			// стоит в строю и способен прикрыть прямо сейчас
	bool is_guard{false};				// дружинник
	bool personally_protected{false};	// его прямо сейчас держит "прикрыть"
	bool excluded{false};				// лошадь или компаньон: строй их не закрывает
};

// За спиной строя: не в строю, не под "прикрыть" и не лошадь с компаньоном.
bool IsBehind(const Member &member);

struct Formation {
	std::vector<int> skirmishers;	// индексы строевиков
	int capacity{0};				// суммарная емкость строя
	int behind{0};					// сколько человек за спиной
};

Formation Summarize(const std::vector<Member> &members);
// Покрытие строя в процентах: емкость против числа людей за спиной, не больше 100. Если за
// спиной никого нет или строя нет -- 0.
int CalcCoverage(const Formation &formation);
// Строевик, принимающий удар, с весом по емкости: roll в [1, formation.capacity].
int PickSkirmisher(const std::vector<Member> &members, const Formation &formation, int roll);

} // namespace group_formation

#endif // BYLINS_SRC_GAMEPLAY_FIGHT_GROUP_FORMATION_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
