/**
\file heal_efficiency.cpp - a part of the Bylins engine.
\brief Эффективность входящего исцеления (issue #4486).
*/

#include "gameplay/mechanics/heal_efficiency.h"

#include "engine/entities/char_data.h"

#include <algorithm>
#include <limits>

namespace heal_efficiency {

int Percent(const CharData *target) {
	return std::max(0, kBasePercent + target->add_abils.heal_efficiency_add);
}

int Scale(const CharData *target, int amount) {
	if (amount <= 0) {
		return amount;
	}
	// Мобу класс даёт до тысячи процентов и больше: считаем в long long, чтобы не переполнить int.
	const long long scaled = static_cast<long long>(amount) * Percent(target) / kBasePercent;
	return static_cast<int>(std::min<long long>(scaled, std::numeric_limits<int>::max()));
}

} // namespace heal_efficiency

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
