/**
 \file saving.h - a part of the Bylins engine.
 \brief issue.saving-mechanics: the saving-throw system -- types, data and calculation, gathered
        from entities_constants / core/constants / magic into one place.
*/

#ifndef BYLINS_SRC_GAMEPLAY_MECHANICS_SAVING_H_
#define BYLINS_SRC_GAMEPLAY_MECHANICS_SAVING_H_

#include "gameplay/affects/affect_contants.h"   // EApply (ApplyNegative)
#include "engine/structs/meta_enum.h"           // NAME_BY_ITEM / ITEM_BY_NAME / NAMES_OF

#include <array>
#include <map>
#include <string>
#include <vector>

class CharData;

// Character saving-throw ids.
enum class ESaving : int {
	kWill = 0,
	kCritical = 1,
	kStability = 2,
	kReflex = 3,
	kNone = 4,
	kFirst = kWill,
	kLast = kReflex,
};

ESaving &operator++(ESaving &s);

template<>
const std::string &NAME_BY_ITEM<ESaving>(ESaving item);
template<>
ESaving ITEM_BY_NAME<ESaving>(const std::string &name);
template<>
const std::map<ESaving, std::string> &NAMES_OF<ESaving>();

// Maps a defensive apply to the saving type it feeds (and a display name); used to recompute the
// saving bonuses an item/affect grants and to render saving info.
struct ApplyNegative {
	std::string name;
	EApply location;
	ESaving savetype;
};
extern const std::vector<ApplyNegative> apply_negative;
extern const std::map<ESaving, std::string> saving_name;

// Убывающая отдача спас-бросков с одеваемых предметов. По смыслу как слава: там каждое следующее
// вложенное очко дороже, здесь каждое следующее очко с вещей даёт меньше. По каждому спас-броску
// отдельно: R -- модуль суммы отрицательных apply с вещей, в спас идёт E = 900 * R / (900 + R)
// (целое деление). Мелкая вещь почти честная (-30 -> -29), -300 -> -225, -600 -> -360.
// Штрафы (плюсовые apply) не сжимаются. Прочие источники -- база, статы, слава, способности,
// конь, осторожный стиль, бафы -- прибавляются как прежде, линейно.
constexpr int kItemSavingScale = 900;

// Сжатое значение суммы отрицательных apply с вещей (raw <= 0); неотрицательное -- как есть.
int DiminishItemSaving(int raw);

// Убывающая отдача реально срезала этот спас-бросок у персонажа: сжатая сумма с вещей
// меньше сырой. По этому признаку «счет все» красит цифру спаса.
bool IsItemSavingDiminished(const CharData *ch, ESaving saving);

// Копилка вещевых спас-бросков на время пересчёта affect_total: сюда, а не сразу в спас, идут
// отрицательные apply с надетых вещей, бонусы комплектов и материализованные вещевые аффекты.
// ApplyTo прибавляет к спасу уже сжатые суммы.
class ItemSavings {
 public:
	// true -- apply забран в копилку; false -- это не спас или это штраф, применять как обычно.
	bool Collect(EApply location, int modifier);
	int Raw(ESaving saving) const;
	void ApplyTo(CharData *ch) const;

 private:
	std::array<int, static_cast<int>(ESaving::kLast) + 1> raw_{};
};

// Saving-throw calculation. GetBasicSave: class/level base + stat/horse adjustments. CalcSaving:
// adds cautious-style and equipment/buff bonuses. CalcGeneralSaving: rolls the save (true = saved).
int GetBasicSave(CharData *ch, ESaving saving, bool log = false);
int CalcSaving(CharData *killer, CharData *victim, ESaving saving, bool need_log = false);
// Вклад осторожного стиля в спас-бросок: сколько пунктов он снимает с базового спаса
// (0, если стиль не включён). Нужен не только самому расчёту, но и выводу подсчёта
// умения -- раньше эта добавка сидела формулой внутри CalcSaving и в счёте не значилась.
int CalcAwakeSaving(CharData *victim, ESaving saving);
int CalcGeneralSaving(CharData *killer, CharData *victim, ESaving type, int ext_apply);

#endif  // BYLINS_SRC_GAMEPLAY_MECHANICS_SAVING_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
