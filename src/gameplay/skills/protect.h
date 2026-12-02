#ifndef BYLINS_PROTECT_H
#define BYLINS_PROTECT_H

class CharData;

void go_protect(CharData *ch, CharData *vict);
void do_protect(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/);
CharData *TryToFindProtector(CharData *victim, CharData *ch);
// Может ли прикрывающий закрыть своего прямо сейчас: на ногах, не слеп, не скован, не выбит из боя.
bool IsAbleToProtect(const CharData *protector);
// Держит ли кого-то сейчас "прикрыть": рядом есть прикрывающий его игрок, способный прикрыть.
bool IsProtectedNow(const CharData *victim);

#endif //BYLINS_PROTECT_H
