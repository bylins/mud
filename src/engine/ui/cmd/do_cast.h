#ifndef BYLINS_CAST_H
#define BYLINS_CAST_H

class CharData;
enum class ESpell;

ESpell FindSubstituteSpellId(CharData* ch, ESpell spell_id);

void DoCast(CharData *ch, char *argument, int/* cmd*/, int /*subcmd*/);

#endif //BYLINS_CAST_H

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
