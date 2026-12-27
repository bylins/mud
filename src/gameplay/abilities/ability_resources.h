/**
\file ability_resources.h - a part of the Bylins engine.
\brief Character ability resources (mana, and later rage, focus, soul shards...) addressed by id.
\details issue.magus-veil: the single access point for data that spends or restores a character's
 ability resource (<points><resource id="kMana"/>). Today each resource maps onto its hard-coded
 field (kMana = the kMagus mana pool); when the character resource system lands, only the bodies of
 these functions change -- the callers and the data stay as they are.
*/

#ifndef BYLINS_SRC_GAMEPLAY_ABILITIES_ABILITY_RESOURCES_H_
#define BYLINS_SRC_GAMEPLAY_ABILITIES_ABILITY_RESOURCES_H_

#include "engine/structs/meta_enum.h"

#include <map>
#include <string>

class CharData;

enum class EResource {
	kUndefined = 0,
	kMana,   // the kMagus mana pool
	kCount
};

template<>
const std::string &NAME_BY_ITEM<EResource>(EResource item);
template<>
EResource ITEM_BY_NAME<EResource>(const std::string &name);
template<>
const std::map<EResource, std::string> &NAMES_OF<EResource>();

namespace ability_resources {

// Whether `ch` has the resource at all (a non-magus has no mana pool).
[[nodiscard]] bool HasResource(const CharData *ch, EResource id);
// Current amount; 0 for a resource `ch` does not have.
[[nodiscard]] int GetResource(const CharData *ch, EResource id);
// The cap a restore may reach; 0 for a resource `ch` does not have.
[[nodiscard]] int GetResourceMax(const CharData *ch, EResource id);
// Adds `delta` (negative = spend), keeping the amount within [0, max]; an amount already above the cap is
// not cut. Returns the change actually made (0 for a resource `ch` does not have).
int ChangeResource(CharData *ch, EResource id, int delta);

}  // namespace ability_resources

#endif  // BYLINS_SRC_GAMEPLAY_ABILITIES_ABILITY_RESOURCES_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
