/**
 \file ability_chance.h - a part of the Bylins engine.
 \brief Шанс броска способности (AgainstRivalRoll и наследники) против защиты цели.

 Защита цели -- половина отрицательного спасброска: -200 дает защиту 100. Спасбросок тем лучше,
 чем он ниже; ноль и положительный дают защиту 0, как и в проверке заклинаний (кубик -200..200,
 при +200 цель уже не спасается).
 Прежний бросок брал max(0, спасбросок) и потому не замечал сильного моба вовсе, а мешал только
 тому, у кого спасбросок плохой.

 Сила способности (умение/2 + параметр/2 + надбавка) проходит через кривую с коленом на 200:
 ниже колена каждое недостающее очко отнимает 1.75, выше каждое очко дает 0.3. Слабый
 заметно слабее, к 30-40 перевоплощениям сила почти у потолка, дальше растет медленно.
 Шанс -- 50% при равенстве силы и защиты, 1% за каждые 5 очков разницы, в пределах 5..95%.
*/

#ifndef BYLINS_SRC_GAMEPLAY_ABILITIES_ABILITY_CHANCE_H_
#define BYLINS_SRC_GAMEPLAY_ABILITIES_ABILITY_CHANCE_H_

namespace abilities::chance {

constexpr double kKnee = 200.0;
constexpr double kBelowKneeFactor = 1.75;
constexpr double kAboveKneeFactor = 0.3;
constexpr double kEvenChance = 50.0;
constexpr double kPointsPerPercent = 5.0;
constexpr int kMinChance = 5;
constexpr int kMaxChance = 95;

// Сила способности после кривой с коленом.
double ApplySkillCurve(double strength);
// Защита цели: max(0, -спасбросок) / 2.
int CalcDefence(int saving);
// Шанс в процентах без пределов.
double CalcRawChance(double strength, double defence);
// Шанс в процентах с внешней надбавкой (например, лидера строя), в пределах [kMinChance, kMaxChance].
int CalcChance(double strength, double defence, double bonus);

} // namespace abilities::chance

#endif // BYLINS_SRC_GAMEPLAY_ABILITIES_ABILITY_CHANCE_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
