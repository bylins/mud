/**
\file nav_veil.h - a part of the Bylins engine.
\brief The "Veil of the Beyond" (вуаль Нави) feat command.
\details The feat kNavVeil lays the affect kNavVeil on its owner only (the service spell kNavVeil does
 the work): while it hangs, part of every incoming hit is paid with mana. The feat has charges, see
 <timed charges=> in cfg/feats.xml.
*/

#ifndef BYLINS_SRC_GAMEPLAY_SKILLS_NAV_VEIL_H_
#define BYLINS_SRC_GAMEPLAY_SKILLS_NAV_VEIL_H_

class CharData;

void DoNavVeil(CharData *ch, char *argument, int cmd, int subcmd);

#endif // BYLINS_SRC_GAMEPLAY_SKILLS_NAV_VEIL_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
