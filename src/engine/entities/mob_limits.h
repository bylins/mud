/**
 \brief Пределы параметров моба.
 \details Единственное место, где они заданы (issue #4223, #4362). Ими пользуются загрузчики мира
 (YAML, SQLite, легаси), OLC, админ-API, пересчёт мобов по классам и проверки в бою. Свои числа
 где-то ещё заводить нельзя: так пределы и разъехались -- OLC разрешал одно, загрузчик после
 перезагрузки молча обрезал до другого.

 Пределы ограничивают то, что лежит в прототипе моба. Боевые правила -- например, потолок
 сопротивления игрока (kMaxPcResist в resist.h) -- это другое, и они живут рядом с механикой.
*/

#ifndef BYLINS_SRC_ENGINE_ENTITIES_MOB_LIMITS_H_
#define BYLINS_SRC_ENGINE_ENTITIES_MOB_LIMITS_H_

#include <algorithm>

namespace mob_limits {

struct Range {
	int min;
	int max;

	[[nodiscard]] constexpr int Clamp(int value) const { return std::clamp(value, min, max); }
	[[nodiscard]] constexpr bool Contains(int value) const { return min <= value && value <= max; }
};

// Уровень.
inline constexpr Range kLevel{0, 100};

// Основные характеристики: сила, ловкость, телосложение, мудрость, ум, обаяние.
inline constexpr Range kBaseStat{1, 100};

// Модификаторы спасбросков (воля, стойкость, реакция, живучесть).
inline constexpr Range kSaving{-400, 400};
// Сопротивления стихиям и прочие EResist.
inline constexpr Range kResistance{-100, 100};
// Поглощение магического, физического урона и аффектов (MR, PR, AR).
inline constexpr Range kSpecialResist{0, 100};

// Боевые параметры. hitroll, damroll и доспех расширены под данные мира: в нём есть мобы
// с отрицательными попаданием и повреждением и с доспехом 120.
inline constexpr Range kHitroll{-50, 500};
inline constexpr Range kDamroll{-200, 50000};
inline constexpr Range kArmorClass{-300, 200};
inline constexpr Range kHpDiceCount{0, 500};
inline constexpr Range kHpDiceSize{0, 100000};
inline constexpr Range kHpBonus{0, 5000000};
inline constexpr Range kDamDiceCount{0, 127};
inline constexpr Range kDamDiceSize{0, 127};
inline constexpr Range kArmour{0, 100};
inline constexpr Range kAbsorb{-200, 200};
inline constexpr Range kCastSuccess{-200, 300};
// Удача решается только состязанием удачи (luck::Contest, gameplay/mechanics/luck.h), а не сравнением с броском
// фиксированной величины, поэтому предела вроде 100 или 200 у неё нет. Отрицательная удача -- невезение.
inline constexpr Range kLuck{-999, 999};
inline constexpr Range kInitiative{-200, 200};
inline constexpr Range kHitReg{-200, 200};
inline constexpr Range kManaReg{-200, 200};
inline constexpr Range kExtraAttack{0, 127};
inline constexpr Range kMaxFactor{0, 127};
// Тип удара без оружия: EDamageSource kHit..kSting (в OLC это NUM_ATTACK_TYPES, там же проверка).
inline constexpr Range kBareHandAttack{0, 16};
// Добавка к физическому урону и к силе заклинаний, в процентах (percent_physdam_add,
// percent_spellpower_add). От -100 и ниже урона нет совсем: боевой код не даёт ему уйти в минус.
inline constexpr Range kDamagePercent{-1000, 1000};
// Число зарядов одного заклинания.
inline constexpr Range kSpellCharges{0, 200};
// Эффективность входящего исцеления по классу моба, в процентах (issue #4486): не хуже, чем у игрока
// (100), и не больше чем в сто раз.
inline constexpr Range kHealEfficiency{100, 10000};

// Прочее.
inline constexpr Range kSize{0, 100};
inline constexpr Range kHeight{0, 200};
inline constexpr Range kWeight{0, 200};
inline constexpr Range kLikeWork{0, 100};
// Перевоплощения -- столько же, сколько у игроков (kMaxRemort): в данже моб получает перевоплощения
// открывшего его игрока со сложностью, а в автобалансе -- диапазон зоны.
inline constexpr Range kRemort{0, 150};

// Обрезает значение, прочитанное из файла мира, и пишет в лог, если пришлось обрезать:
// мир хранит значение, которое игра не примет, и билдер должен об этом узнать.
int ClampOnLoad(const Range &range, int value, int mob_vnum, const char *field);

} // namespace mob_limits

#endif // BYLINS_SRC_ENGINE_ENTITIES_MOB_LIMITS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
