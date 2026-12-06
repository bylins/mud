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

 Хватка -- сколько мобов боец удерживает на себе. Дружинник в строю держит 4 места, прочие
 строевики 2, любой вне строя -- одного моба любого веса; сбитый, оглушенный или в захвате не
 держит никого. Моб весит 1, с ролью "танк" 2, босс 3. Первыми держатся те, кто дерется с бойцом
 дольше. Кто не уместился -- лишний: он ищет другую цель каждый раунд и сразу, как в клетку входит
 группа; удержанный пробует уйти реже, по уму, и первым его удерживает сам держащий. Строй ловит
 моба только тем строевиком, у которого для него есть место.
*/

#ifndef BYLINS_SRC_GAMEPLAY_FIGHT_GROUP_FORMATION_H_
#define BYLINS_SRC_GAMEPLAY_FIGHT_GROUP_FORMATION_H_

#include "gameplay/classes/classes_constants.h"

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
	bool takes_grip{true};				// строевику есть место в хватке под этого моба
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
// Сколько емкости у строевиков, которым есть место в хватке под этого моба: из них и выбирается
// принимающий удар. 0 -- ловить некому.
int CalcCatchCapacity(const std::vector<Member> &members, const Formation &formation);
// Строевик, принимающий удар, с весом по емкости среди тех, кому есть место в хватке:
// roll в [1, CalcCatchCapacity(...)]. -1 -- ловить некому.
int PickSkirmisher(const std::vector<Member> &members, const Formation &formation, int roll);

// ---- Хватка ----

constexpr int kGuardGripCapacity = 4;
constexpr int kOtherGripCapacity = 2;
constexpr int kOutsideGripCapacity = 1;
constexpr int kNormalGripWeight = 1;
constexpr int kTankGripWeight = 2;
constexpr int kBossGripWeight = 3;
// Держащий удерживает своего моба броском "держать строй", а потом еще должен перебороть давку:
// с каждым мобом на нем сверх первого -- столько процентов шанса упустить. Давка идет после
// броска, мимо потолка 95%: надбавка строя не клеит моба к танку намертво.
constexpr int kGripLoadPenalty = 15;
// Куда уходит моб: на того, кого никто не бьет, с весом по классу (в десятых долях): дружинник 1,6,
// богатырь и витязь 1,5, охотник и кузнец 1,4, наемник, тать, купец и волхв 1,2, лекарь, колдун,
// волшебник, кудесник и чернокнижник 1. Лишние уходят в первую очередь на бойцов.
constexpr int kGuardSwitchWeight = 16;
constexpr int kHeavySwitchWeight = 15;
constexpr int kLineSwitchWeight = 14;
constexpr int kLightFighterSwitchWeight = 12;
constexpr int kCasterSwitchWeight = 10;
// Лишний уходит на бойца, на котором мобов хотя бы на столько меньше, чем на нынешней цели.
constexpr int kLessCrowdedMargin = 2;

// Малая группа (не больше kSmallGroupSize своих в клетке): строевики меньше мешают друг другу,
// и каждый в строю держит на kSmallGroupGripBonus место больше.
constexpr int kSmallGroupSize = 12;
constexpr int kSmallGroupGripBonus = 1;
// Прорыв: каждый раунд моб с этим шансом в процентах уходит на другого из группы мимо строя --
// ни держащий, ни строевики его в этот раунд не перехватывают. Строевики не делают группу
// непробиваемой даже на одном мобе.
constexpr int kBreakthroughChance = 5;

struct GripHolder {
	bool able{true};				// стоит на ногах и может действовать
	bool in_formation{false};		// в строю
	bool is_guard{false};			// дружинник
	bool small_group{false};		// своих в клетке не больше kSmallGroupSize
	bool holds_boss_alone{false};	// богатырь или витязь: держит босса, если больше никого не держит
};

// Сколько мест в хватке у бойца.
int CalcGripCapacity(const GripHolder &holder);
// Участвует ли моб в хватке. Чармис игрока и моб, которого автор зоны пометил "игнорирует строй",
// мест в хватке не занимают, в давку не входят и хваткой не удерживаются: цель они меняют прежним
// способом, а строй их и так не ловит.
bool TakesPartInGrip(bool is_charmice, bool ignores_formation);
// Сколько мест занимает моб.
int CalcGripWeight(bool is_boss, bool is_tank);
// Кто удержан: weights -- веса мобов на бойце в порядке "кто дерется дольше -- первым". Строевик
// заполняет места по порядку, пропуская не влезающих; вне строя удержан только первый, любого веса.
// Богатырь и витязь держат моба тяжелее своей хватки (босса), только если он первый: тогда больше
// они никого не держат.
std::vector<bool> AssignGrip(const std::vector<int> &weights, const GripHolder &holder);
// Сколько мест в хватке занято удержанными мобами.
int CalcGripUsed(const std::vector<int> &weights, const std::vector<bool> &held);
// Шанс удержанного моба в процентах за раунд попробовать уйти: по уму моба.
int CalcHeldSwitchChance(int intelligence);
// Шанс в процентах упустить моба из-за давки при attackers мобах на держащем.
int CalcGripLoadPenalty(int attackers);
// Держащий переборол давку: roll в [1, 100].
bool HoldsUnderLoad(int attackers, int roll);
// Итоговый шанс держащего удержать моба, в процентах: бросок строя, потом давка.
double CalcHolderKeepChance(int roll_chance, int attackers);

// Кандидат в новую цель моба (нынешняя цель в список не входит).
struct SwitchCandidate {
	bool caster{false};			// кастер (и волхв): на шаг "лишнего" к нему моб не идет
	int weight{kCasterSwitchWeight};	// вес на шаге "к тому, кого никто не бьет" -- CalcSwitchWeight
	bool takes_grip{false};		// строевик, у которого есть место под этого моба
	int attackers{0};			// сколько мобов его бьет, не считая этого
};

enum class ESwitchStep {
	kStay,				// уйти некуда -- моб остается на нынешней цели
	kUnattacked,		// на бойца, которого никто не бьет
	kUnattackedCaster,	// свободных бойцов нет -- на кастера, которого никто не бьет (его ловит строй)
	kFreeGrip,			// на строевика со свободным местом
	kLessCrowded,		// лишний -- на бойца, на котором заметно меньше мобов
	kBreakthrough,		// прорыв -- на любого другого из группы, мимо строя
};

struct SwitchOptions {
	ESwitchStep step{ESwitchStep::kStay};
	std::vector<int> candidates;	// индексы в списке кандидатов
	std::vector<int> weights;		// вес каждого
	int TotalWeight() const;
	// roll в [1, TotalWeight()]; -1, если выбирать не из кого.
	int Pick(int roll) const;
};

// Вес класса на шаге "к тому, кого никто не бьет".
int CalcSwitchWeight(ECharClass char_class);

// Умный моб (ум от kSmartSwitchIntelligence), которого держат, меняет цель прежним способом: по своим
// вкусам, с охотой за кастерами, как без хватки, -- но через строй, где ловит только строевик со
// свободным местом. Лишних ведет хватка при любом уме.
constexpr int kSmartSwitchIntelligence = 30;
bool UsesClassicSwitch(int intelligence, bool held);

// Прорыв в этот раунд: roll в [1, 100].
bool IsBreakthrough(int roll);
// Куда прорывается моб: на любого из кандидатов, с весом по классу.
SwitchOptions ChooseBreakthroughOptions(const std::vector<SwitchCandidate> &candidates);

// Куда может уйти моб: по порядку шагов, первый непустой шаг. here -- сколько мобов, кроме этого,
// бьет его нынешнюю цель; held -- удержан ли он (удержанный на шаг "лишнего" не идет).
SwitchOptions ChooseSwitchOptions(const std::vector<SwitchCandidate> &candidates, int here, bool held);

} // namespace group_formation

#endif // BYLINS_SRC_GAMEPLAY_FIGHT_GROUP_FORMATION_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
