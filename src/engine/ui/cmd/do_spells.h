#ifndef BYLINS_SRC_CMD_DO_SPELLS_H_
#define BYLINS_SRC_CMD_DO_SPELLS_H_

class CharData;
enum class ESpell;

enum class SpellBlock { kNone, kPosition, kSilence, kNoCasts };
SpellBlock VisibleSpellBlock(CharData* ch, ESpell id);
enum class SpellListing { kHidden, kVisible, kMissingRunes };
SpellListing GetSpellListing(CharData* ch, ESpell spell_id, bool all);

void DoSpells(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/);
void DisplaySpells(CharData *ch, CharData *vict, bool all);

#endif //BYLINS_SRC_CMD_DO_SPELLS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
