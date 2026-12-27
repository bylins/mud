/**
\file ability_resources.cpp - a part of the Bylins engine.
\brief Character ability resources addressed by id (see ability_resources.h).
*/

#include "ability_resources.h"

#include "engine/entities/char_data.h"
#include "gameplay/core/constants.h"   // Mana()
#include "utils/utils.h"               // IS_MANA_CASTER

#include <algorithm>
#include <stdexcept>

namespace {

const std::map<EResource, std::string> kResourceNames{
	{EResource::kUndefined, "kUndefined"},
	{EResource::kMana, "kMana"},
};

}  // namespace

template<>
const std::string &NAME_BY_ITEM<EResource>(const EResource item) {
	return kResourceNames.at(item);
}

template<>
EResource ITEM_BY_NAME<EResource>(const std::string &name) {
	for (const auto &[id, id_name] : kResourceNames) {
		if (id_name == name) {
			return id;
		}
	}
	throw std::out_of_range("unknown EResource: " + name);
}

template<>
const std::map<EResource, std::string> &NAMES_OF<EResource>() {
	return kResourceNames;
}

namespace ability_resources {

bool HasResource(const CharData *ch, EResource id) {
	switch (id) {
		case EResource::kMana:
			return IS_MANA_CASTER(ch);
		default:
			return false;
	}
}

int GetResource(const CharData *ch, EResource id) {
	if (!HasResource(ch, id)) {
		return 0;
	}
	switch (id) {
		case EResource::kMana:
			return ch->mem_queue.stored;
		default:
			return 0;
	}
}

int GetResourceMax(const CharData *ch, EResource id) {
	if (!HasResource(ch, id)) {
		return 0;
	}
	switch (id) {
		case EResource::kMana:
			return Mana(GetRealWis(ch));
		default:
			return 0;
	}
}

int ChangeResource(CharData *ch, EResource id, int delta) {
	if (delta == 0 || !HasResource(ch, id)) {
		return 0;
	}
	const int before = GetResource(ch, id);
	const int after = std::clamp(before + delta, 0, std::max(before, GetResourceMax(ch, id)));
	switch (id) {
		case EResource::kMana:
			ch->mem_queue.stored = after;
			break;
		default:
			return 0;
	}
	return after - before;
}

}  // namespace ability_resources

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
