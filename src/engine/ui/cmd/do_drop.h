#ifndef BYLINS_SRC_CMD_DROP_H_
#define BYLINS_SRC_CMD_DROP_H_

#include "engine/network/msdp/msdp_kills.h"
class CharData;
class ObjData;

void PerformDropGold(CharData* ch, int amount, const msdp::BattleShares& shares = {});
bool PerformDrop(CharData *ch, ObjData *obj, ObjData *source = nullptr);
void DoDrop(CharData *ch, char *argument, int/* cmd*/, int /*subcmd*/);

#endif //BYLINS_SRC_CMD_DROP_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :