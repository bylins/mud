#ifndef BYLINS_SRC_GAME_SKILLS_FIRSTAID_H_
#define BYLINS_SRC_GAME_SKILLS_FIRSTAID_H_

#include "gameplay/affects/affect_data.h"

class CharData;

namespace firstaid {

// The affect first aid would cure on `vict`: of type `desired`, or (kUndefined) the curable one with
// the lowest potency. What a worn item gives and the target's own buffs are never picked.
[[nodiscard]] Affect<EApply>::shared_ptr PickCureTarget(CharData *vict, EAffect desired);
// Remove the cured affect of `affect_type`, all its curable nodes; what a worn item gives stays.
void RemoveCuredAffect(CharData *vict, EAffect affect_type);

}  // namespace firstaid

void DoFirstaid(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/);

#endif //BYLINS_SRC_GAME_SKILLS_FIRSTAID_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
