#include "dg_affect_args.h"

#include "gameplay/affects/affect_messages.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/affects/affect_handler.h"
#include "engine/entities/char_data.h"
#include "utils/utils_parse.h"
#include "utils/utils_string.h"

#include <cctype>
#include <stdexcept>

namespace dg_affect {

std::optional<Property> FindProperty(const std::string &name) {
	if (name.empty()) {
		return std::nullopt;
	}
	// Сначала точный id: он однозначен и не зависит от файлов сообщений.
	try {
		const auto location = ITEM_BY_NAME<EApply>(name);
		if (location != EApply::kNone) {
			return Property{Property::EKind::kApply, location, EAffect::kUndefined};
		}
	} catch (const std::out_of_range &) {
	}
	try {
		const auto affect = ITEM_BY_NAME<EAffect>(name);
		if (affect != EAffect::kUndefined) {
			return Property{Property::EKind::kAffect, EApply::kNone, affect};
		}
	} catch (const std::out_of_range &) {
	}
	// Русские имена -- по словам с сокращениями (issue #4113). apply ищется первым, как и раньше.
	// Индекс 0 -- "ничего" (kNone): прибавка к ничему -- не свойство.
	if (const int index = search_block_by_words(name, apply_types); index > 0) {
		return Property{Property::EKind::kApply, static_cast<EApply>(index), EAffect::kUndefined};
	}
	EAffect affect = EAffect::kUndefined;
	if (affects::FindByShortDesc(name, affect)) {
		return Property{Property::EKind::kAffect, EApply::kNone, affect};
	}
	return std::nullopt;
}

const AffectFlags &OverridableAffectFlags() {
	static const AffectFlags kOverridable{
		kAfBattledec, kAfPulsedec, kAfSameTime, kAfDeadkeep,   // как тикает
		kAfDispellable, kAfCurable,                            // чем снимается
		kAfBuff, kAfDebuff                                     // природа
	};
	return kOverridable;
}

std::optional<AffectFlags> ParseFlags(const std::string &text, std::string &error) {
	AffectFlags flags;
	if (text.empty()) {
		error = "empty flags";
		return std::nullopt;
	}
	if (std::isdigit(static_cast<unsigned char>(text[0]))) {
		// Число, как в старых триггерах: 0, 4, упакованное (плоскость << 30) | (1 << бит).
		flags.from_string(text.c_str());
		return flags;
	}
	for (auto name : utils::Split(text, '|')) {
		utils::Trim(name);
		try {
			flags.set(ITEM_BY_NAME<EAffFlag>(name));
		} catch (const std::out_of_range &) {
			error = "unknown flag '" + name + "'";
			return std::nullopt;
		}
	}
	return flags;
}

AffectFlags ComposeFlags(const AffectFlags &config, const AffectFlags &explicit_flags, AffectFlags &ignored) {
	const auto &overridable = OverridableAffectFlags();
	ignored = explicit_flags;
	ignored.subtract(overridable);
	AffectFlags given = explicit_flags;
	given.mask(overridable);
	AffectFlags result = config;
	result.subtract(overridable);
	result.merge(given);
	return result;
}

void RemoveApply(CharData *ch, EApply location) {
	// kWitchery у всех apply из триггеров общий, и снятие по типу уносило бы их разом -- вместе с
	// наградой и проклятие, и наоборот.
	auto it = ch->affected.begin();
	while (it != ch->affected.end()) {
		if ((*it)->affect_type == EAffect::kWitchery && (*it)->location == location) {
			it = RemoveAffect(ch, it);
		} else {
			++it;
		}
	}
	affect_total(ch);
}

}  // namespace dg_affect

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
