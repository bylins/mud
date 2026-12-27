/**
\file illumination.h - a part of the Bylins engine.
\authors Created by Sventovit.
\date 19.09.2024.
\brief Освещенность/затемнение комнат.
\detail Все, что связано со степенью освещения и затемнения комнат надо будет пернести сюда.
*/

#ifndef BYLINS_SRC_GAMEPLAY_MECHANICS_ILLUMINATION_H_
#define BYLINS_SRC_GAMEPLAY_MECHANICS_ILLUMINATION_H_

#include "engine/structs/structs.h"

class CharData;

// issue.handler-cleaning: light-state constants (moved from handler.h).
const int kLightNo = 0;
const int kLightYes = 1;
const int kLightUndef = 2;

bool IsWearingLight(CharData *ch);
void CheckLight(CharData *ch, int was_equip, int was_single, int was_holylight, int was_holydark, int koef);

bool is_dark(RoomRnum room);
bool IsDefaultDark(RoomRnum room_rnum);

// Освещенность комнаты на время одного act(). Строка уходит каждому в комнате, и на каждую
// подстановку имени проверяется, видит ли получатель персонажа, а значит, темно ли в комнате;
// is_dark при этом обходит всех в комнате и их экипировку. Пока объект жив, is_dark считает
// комнату один раз. Вложенные объекты разрешены, запомненное забывается с последним из них.
class RoomDarknessScope {
 public:
	RoomDarknessScope();
	~RoomDarknessScope();
	RoomDarknessScope(const RoomDarknessScope &) = delete;
	RoomDarknessScope &operator=(const RoomDarknessScope &) = delete;
};

// Забыть запомненную освещенность: триггер, запущенный изнутри act(), может поменять свет.
void ForgetRoomDarkness();

#endif //BYLINS_SRC_GAMEPLAY_MECHANICS_ILLUMINATION_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
