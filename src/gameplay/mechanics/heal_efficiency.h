/**
\file heal_efficiency.h - a part of the Bylins engine.
\brief Эффективность входящего исцеления (issue #4486).
\detail Сколько процентов от лечения доходит до цели. У всех по умолчанию 100%. Аффекты, предметы и
способности меняют её через apply kHealEfficiency (порезы её снижают), мобу её задаёт ещё и класс
(<heal_efficiency> в mob_classes.xml): высокоуровневые мобы лечатся в разы сильнее. Действует на лечение
заклинаниями (и сверх предела жизни тоже), на первую помощь и на перевязку; естественное восстановление,
еда и правка жизни триггерами её не учитывают. Игрокам в «счете» не показывается.
*/

#pragma once

class CharData;

namespace heal_efficiency {

// Эффективность без прибавок, в процентах.
constexpr int kBasePercent = 100;

// Эффективность входящего исцеления цели в процентах: kBasePercent плюс прибавки, не меньше нуля.
int Percent(const CharData *target);

// Сколько из лечения amount дойдёт до цели. Неположительное amount возвращается как есть.
int Scale(const CharData *target, int amount);

} // namespace heal_efficiency

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
