/**
 \file resist.h - a part of the Bylins engine.
 \brief issue.spell-pipeline-cleaning: damage-resistance system -- resist types + apply logic
        (moved out of entities_constants.h / magic_utils).
*/

#ifndef BYLINS_SRC_GAMEPLAY_MECHANICS_RESIST_H_
#define BYLINS_SRC_GAMEPLAY_MECHANICS_RESIST_H_

#include "gameplay/magic/spells_constants.h"   // EElement, ESpell, NAME_BY_ITEM/ITEM_BY_NAME/NAMES_OF

#include <map>
#include <string>

class CharData;

/**
 * Magic damage resistance types.
 */
enum EResist {
	kFire = 0,
	kAir,
	kWater,
	kEarth,
	kVitality,
	kMind,
	kImmunity,
	kDark,
	kFirstResist = kFire,
	kLastResist = kDark
};

EResist &operator++(EResist &r);

template<>
const std::string &NAME_BY_ITEM<EResist>(EResist item);
template<>
EResist ITEM_BY_NAME<EResist>(const std::string &name);
template<>
const std::map<EResist, std::string> &NAMES_OF<EResist>();  // issue.vedun-editor

const int kMaxPcResist = 75;
// Потолок сопротивлений (стихии, живучесть, разум, иммунитет) у моба: не полная неуязвимость.
// Чармис и помощник режутся как игрок, по kMaxPcResist. Защита от магических повреждений (MR)
// режется отдельно, по mob_limits::kResistance.max, -- там 100 законно.
const int kMaxNpcElementResist = 99;

// Cap a resistance by the type of the character who resists (#3644): a player at kMaxPcResist,
// a mob at mob_limits::kResistance.max. The cap belongs to the victim, never to the attacker -- a mob's MR of
// 100 is how a zone author makes it immune to magic, and a player's caster cap must not cut it.
int CapResist(const CharData *resister, int value);

// Map a damage element to its resistance type.
EResist GetResisTypeWithElement(EElement element);
// The resistance type for a spell's element.
EResist GetResistType(ESpell spell_id);
// Apply `ch`'s resistance of `resist_type` to `value` (reduces it; amplifies if resistance < 0).
int ApplyResist(CharData *ch, EResist resist_type, int value);

#endif  // BYLINS_SRC_GAMEPLAY_MECHANICS_RESIST_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
