/**
\file groups.h - a part of the Bylins engine.
\authors Created by Sventovit.
\date 15.09.2024.
\brief Код групп игроков и мобов.
\detail Группы, вступление, покидание, дележка опыта - должно быть тут.
*/

#ifndef BYLINS_SRC_GAMEPLAY_MECHANICS_GROUPS_H_
#define BYLINS_SRC_GAMEPLAY_MECHANICS_GROUPS_H_

#include <array>

class CharData;
namespace group {
// В каждой колонке команды «группа» буква и код MSDP обозначают один и тот же аффект.
struct EffectMark
{
	bool active;
	const char* code;
	const char* color;
	const char* letter;
};

struct MemberStatus
{
	std::array<EffectMark, 5> buffs;
	std::array<EffectMark, 8> debuffs;
	bool mounted;
	bool charm_expiring;
	bool skirmisher;
};

MemberStatus GetMemberStatus(CharData* member);
bool same_group(CharData *ch, CharData *tch);
// Содружинники -- свои, даже когда идут разными группами: помощь им не считается
// нападением, и боевые действия за неё не выдаются. Ратник сам разберётся, с кем он
// в одной дружине. Для NPC и для бездружинных -- ложь.
bool same_clan(CharData *ch, CharData *tch);
int perform_group(CharData *ch, CharData *vict);
int max_group_size(CharData *ch);
void RemoveGroupFlags(CharData *ch);
void GoGroup(CharData *ch, const char *mode, char *argument);
void GoUngroup(CharData *ch, const char *name);
void print_list_group(CharData *ch);
void print_group(CharData *ch);
void print_one_line(CharData *ch, CharData *k, int leader, int header);
void do_report(CharData *ch, char * /*argument*/, int/* cmd*/, int/* subcmd*/);
void do_split(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/);
void do_split(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/, int currency_vnum);
}  // namespace group
#endif //BYLINS_SRC_GAMEPLAY_MECHANICS_GROUPS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
