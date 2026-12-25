#ifndef recalc_mob_HPP_
#define recalc_mob_HPP_

#include "engine/structs/structs.h"

#include <optional>
#include <string>
#include <vector>

class CharData;

// Пересчитывает одного моба по классам его ролей (cfg/mob_classes.xml). Возвращает true, если моб
// пересчитан. Роль без своего класса считается по запасному классу kUndefined. Моба, у которого
// нет класса ни для одной роли и нет запасного, не трогает (в лог об этом пишет
// пересчёт зоны, одной строкой на зону). zone_vnum -- зона моба. В данже пересчитываются все группы
// параметров ровно по таблице, умения и заклинания сначала стираются, и пересчёт делает ещё свои
// правки (флаги, щиты, атаки, роли). В обычной зоне (автобаланс) -- только группы из
// <regular_zone_groups>, в их режиме, ничего не стирается и не убирается, кроме правил чистки.
bool ApplyMobParams(CharData *ch, ZoneVnum zone_vnum, int level, int remorts, int difficulty);

struct RecalcZoneArgs {
	ZoneVnum zone_vnum;
	int remorts;
	int player_level;
	int difficulty;
};

// Разбирает параметры пересчёта: <зона> <перевоплощения> <уровень> <сложность>. Каждый должен быть
// целым числом, перевоплощения и уровень -- в пределах моба. При ошибке -- nullopt и текст в error.
std::optional<RecalcZoneArgs> ParseRecalcZoneArgs(const std::vector<std::string> &args, std::string &error);

// Перевоплощения и уровень в пределах моба. Нет -- false и текст в error.
bool CheckRecalcZoneArgs(const RecalcZoneArgs &args, std::string &error);

// Пересчитывает мобов зоны данжа и перезагружает её, чтобы уже стоящие мобы получили новые параметры.
// Общая для поля триггера recalczone, команды пересчитатьзону и Lua zone:recalc. Зона не данж, её нет или
// параметры вне пределов (CheckRecalcZoneArgs) -- false и текст в error, зона не трогается.
bool RecalcAndResetZone(const RecalcZoneArgs &args, std::string &error);
void do_recalc_zone(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/);

// Убирает мобов обычной зоны (где бы они ни были, кроме служащих игрокам), пересчитывает её сбалансированные
// прототипы по нынешней таблице классов и сбрасывает зону. Игроки остаются на месте. Возвращает число
// убранных мобов; данж или нет зоны -- nullopt и текст в error.
std::optional<int> RebalanceZone(ZoneVnum zone_vnum, std::string &error);
// Команда rebalance / перебалансировать <зона>.
void do_rebalance_zone(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/);
#endif // recalc_mob_HPP__

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
