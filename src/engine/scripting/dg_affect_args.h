/**
 \brief Разбор аргументов команды DG Scripts dgaffect (#3675).

 dgaffect <цель> <свойство> <значение> <длительность> [флаги]

 Свойство -- точный id (EApply, например kExpPercent, или EAffect, например kCharmed) либо русское имя:
 apply из apply_types или короткое имя аффекта из сообщений. Id сверяется точно, имена -- по словам
 с сокращениями, как раньше.

 Флаги -- имена EAffFlag через | (kAfBuff|kAfCurable) или число. Явные флаги задают только то, как
 аффект тикает, снимается и какой он природы (OverridableAffectFlags); остальное -- разряды и
 обработчики, на которые опирается код, -- всегда из affects.xml.
*/

#ifndef BYLINS_SRC_ENGINE_SCRIPTING_DG_AFFECT_ARGS_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_DG_AFFECT_ARGS_H_

#include "gameplay/affects/affect_contants.h"

#include <optional>
#include <string>

class CharData;

namespace dg_affect {

// Во что разрешилось свойство: apply (аффект kWitchery с этой location) или именной аффект.
struct Property {
	enum class EKind { kApply, kAffect };
	EKind kind{EKind::kApply};
	EApply location{EApply::kNone};
	EAffect affect{EAffect::kUndefined};
};

// Свойство по id или русскому имени. nullopt -- не найдено.
std::optional<Property> FindProperty(const std::string &name);

// Флаги, которые триггер вправе задать явно: тиканье, снятие, природа.
const AffectFlags &OverridableAffectFlags();

// Разбор параметра флагов (непустого): имена через | или число. nullopt -- ошибка, текст в error.
std::optional<AffectFlags> ParseFlags(const std::string &text, std::string &error);

// Итоговые флаги экземпляра: из конфига всё, кроме OverridableAffectFlags, а их -- из явных.
// Явные флаги вне этого набора не применяются и возвращаются в ignored.
AffectFlags ComposeFlags(const AffectFlags &config, const AffectFlags &explicit_flags, AffectFlags &ignored);

// Снять с персонажа прибавку из триггера (kWitchery) с этой location; прочие прибавки остаются.
void RemoveApply(CharData *ch, EApply location);

}  // namespace dg_affect

#endif  // BYLINS_SRC_ENGINE_SCRIPTING_DG_AFFECT_ARGS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
