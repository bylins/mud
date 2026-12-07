#ifndef MOBACT_HPP_
#define MOBACT_HPP_

//#include "engine/structs/structs.h"

#include <unordered_map>
#include <vector>

class CharData;    // to avoid inclusion of "char.hpp"

namespace mob_ai {

// Настройки, кхм, ИИ мобов.
extern const short kStupidMob;
extern const short kMiddleAi;
extern const short kHighAi;
extern const short kCharacterHpForMobPriorityAttack;

void mobile_activity(int activity_level, int missed_pulses);
int perform_mob_switch(CharData *ch);
// Хватка строя: моб, который бьет игрока из группы, пробует сменить цель (лишний -- каждый раунд,
// удержанный -- с шансом по уму). on_group_entry -- в клетку вошла группа: пробуют только лишние.
// false -- цель моба не в группе, хватка тут ни при чем (работает прежняя смена цели).
bool TryGripSwitch(CharData *mob, bool on_group_entry);
// В клетку вошел игрок из группы: лишние мобы на его товарищах сразу ищут новую цель.
void OnGroupEnter(CharData *ch);
// respect_sneak: true -- крадущихся моб пропускает, false -- кража не учитывается вовсе.
void do_aggressive_room(CharData *ch, bool respect_sneak);
bool find_master_charmice(CharData *charmice);
int attack_best(CharData *ch, CharData *victim, bool do_mode = false);
bool drop_mob_objects_to_box(CharData *ch);
void extract_charmice(CharData *ch, bool on_ground);

} //namespace mob_ai

#endif // MOBACT_HPP_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
