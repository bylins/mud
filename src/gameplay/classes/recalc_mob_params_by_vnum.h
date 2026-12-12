#ifndef recalc_mob_HPP_
#define recalc_mob_HPP_

#include "engine/structs/structs.h"

class CharData;

// Пересчитывает одного моба по классам его ролей (cfg/mob_classes.xml). Возвращает true, если хоть
// что-то применено. Моба без доступного класса ни для одной роли не трогает (в лог об этом пишет
// пересчёт зоны, одной строкой на зону). zone_vnum -- зона моба: по ней выбираются правила чистки
// (данж или обычная зона).
bool ApplyMobParams(CharData *ch, ZoneVnum zone_vnum, int level, int remorts, int difficulty);

void DGRecalcZone(const char *argument);
void do_recalc_zone(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/);
#endif // recalc_mob_HPP__

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
