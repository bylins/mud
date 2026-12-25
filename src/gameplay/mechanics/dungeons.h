/**
\file dungeons.h - a part of the Bylins engine.
\authors Created by Stribog.
\date 03.09.2024.
\brief
\detail
*/

#ifndef BYLINS_SRC_GAME_MECHANICS_DUNGEONS_H_
#define BYLINS_SRC_GAME_MECHANICS_DUNGEONS_H_

#include "engine/structs/structs.h"
#include "engine/db/db.h"

class CharData;
namespace dungeons {

extern const int kNumberOfZoneDungeons;
extern const ZoneVnum kZoneStartDungeons;

void ListDungeons(CharData *ch);
void DoZoneCopy(CharData *, char *argument, int, int);
ZoneRnum ZoneCopy(ZoneVnum zvn_from);
void DoDungeonReset(CharData * /*ch*/, char *argument, int /*cmd*/, int /*subcmd*/);
void SwapObjectDungeon(CharData *ch);
void ClearRoom(RoomData *room);
void CreateBlankZoneDungeon();
void CreateBlankTrigsDungeon();
void CreateBlankRoomDungeon();
void CreateBlankMobsDungeon();
void CreateBlankObjsDungeon();
ObjData *SwapOriginalObject(ObjData *obj);
void DungeonReset(int zrn);

std::string CreateComplexDungeon(Trigger *trig, const std::vector<std::string>& tokens);
// То же без триггера: причину отказа (несуществующая зона в списке) кладёт в error.
// Возвращает vnum копий через пробел или "0".
std::string CreateComplexDungeon(const std::vector<std::string> &tokens, std::string &error);
// Пересчёт мобов зоны-подземелья под уровень группы, очистка её комнат и репоп -- как DG
// recalczone. false -- зона не подземелье (vnum < kZoneStartDungeons) или её нет.
bool RecalcDungeonZone(ZoneRnum zrn, int remorts, int level, int difficulty);

} // namespace dungeons

#endif //BYLINS_SRC_GAME_MECHANICS_DUNGEONS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
