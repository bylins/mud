/**
\file luck.h - a part of the Bylins engine.
\brief Удача: ее величина, состязание удачи и проверка удачи при умении.
\detail Удача решает исход только через состязание двух сторон (Contest), а не сравнением с броском
фиксированной величины, поэтому предела у нее нет и она может быть отрицательной (невезение). Что удача
значит для конкретной механики (мгновенная смерть, крит способности, откат умения, цена найма), решает
сама механика, вызывая отсюда Contest или SkillTest. Ослабляют и усиливают удачу аффекты, предметы и
способности через apply kMorale, а не проверки в коде.
*/

#pragma once

class CharData;

namespace luck {

// Каждая сторона выигрывает и проигрывает состязание не меньше чем в столько процентов бросков, какой бы ни
// была удача: иначе превосходство в удаче решало бы исход всегда.
constexpr int kContestForcedPercent = 5;
// Проверка удачи при умении: столько процентов бросков решают крит удачи и столько же -- провал.
constexpr int kSkillTestCriticalPercent = 5;

// Удача персонажа: половина обаяния плюс прибавки (apply kMorale).
int Value(const CharData *ch);

// Состязание удачи: true, если actor выиграл у rival.
bool Contest(const CharData *actor, const CharData *rival);
// То же по готовым значениям удачи -- например, против соперника без удачи, когда его нет.
bool Contest(int actor_luck, int rival_luck);

enum class ESkillTestResult {
	kFail = 0,
	kSuccess,
	kCriticalSuccess,
};

// Проверка удачи при умении: бросок d100 от 1 до kSkillTestCriticalPercent -- крит удачи, если ch выиграл
// состязание у vict; от 101 - kSkillTestCriticalPercent -- провал, если проиграл; иначе обычный исход.
// vict может быть nullptr: тогда соперник -- удача 0.
ESkillTestResult SkillTest(const CharData *ch, const CharData *vict);

} // namespace luck

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
