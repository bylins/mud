// Имя аффекта в фильтре предметов ищется вместе с ведущим "!" (issue #3774).
//
// В extra_bits лежат два разных флага -- "рассыпется" и "!рассыпется" (не рассыпается).
// Нестрогий поиск шёл через isname, а тот срезает у запроса ведущие не-буквы, поэтому
// "!рассыпется" искалось как "рассыпется" и находило противоположный флаг: какой из пары
// попадётся, решал порядок в таблице, а не запрос. Пара "невидим" / "!невидим" путалась
// в другую сторону -- там первым в таблице лежит вариант с восклицательным знаком.

#include "engine/ui/objects_filter.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>

namespace {

// Разобрать имя аффекта так же, как это делает фильтр "vnum f Аимя", и вернуть
// то, что фильтр считает разобранным (print печатает найденные флаги по именам).
std::string ParseAffect(const char *query) {
	ParseFilter filter(ParseFilter::CLAN);
	char buffer[kMaxInputLength];
	strncpy(buffer, query, sizeof(buffer) - 1);
	buffer[sizeof(buffer) - 1] = '\0';
	if (!filter.init_affect(buffer, strlen(buffer), sizeof(buffer))) {
		return "";
	}
	return filter.print();
}

}  // namespace

TEST(ObjectsFilter_AffectName, LeadingBangBelongsToTheName) {
	EXPECT_EQ(ParseAffect("рассыпется"), "Арассыпется");
	EXPECT_EQ(ParseAffect("!рассыпется"), "А!рассыпется");
}

TEST(ObjectsFilter_AffectName, PairWithBangIsNotConfusedInEitherDirection) {
	// Тут в таблице первым лежит "!невидим", то есть путаница шла в обратную сторону.
	EXPECT_EQ(ParseAffect("невидим"), "Аневидим");
	EXPECT_EQ(ParseAffect("!невидим"), "А!невидим");
}

TEST(ObjectsFilter_AffectName, WordSkippingAndAbbreviationsStillWork) {
	// Слова запроса ищутся по порядку с пропуском, каждое -- по префиксу.
	// issue #4113: имя в таблице теперь пишется словами, запрос по-прежнему через точку.
	EXPECT_EQ(ParseAffect("защита.от.огня"), "Азащита от стихии огня");
	EXPECT_EQ(ParseAffect("вплавить"), "Аможно вплавить 1 камень");
	EXPECT_EQ(ParseAffect("стойк"), "Астойкость");
}

TEST(ObjectsFilter_AffectName, StrictSearchIgnoresSeparatorKind) {
	// issue #4113: строгий поиск ("!" на конце) сверял строки побайтно, а имя в таблице пишется
	// словами -- через пробел. Запрос в фильтр приходит одним словом (значение читается до
	// пробела), поэтому точки в нём должны значить ровно то же, что пробелы в имени.
	EXPECT_EQ(ParseAffect("защита.от.стихии.огня!"), "Азащита от стихии огня");
	EXPECT_EQ(ParseAffect("защита_от_стихии_огня!"), "Азащита от стихии огня");
	// Строгий поиск остаётся строгим: сокращение целым именем не считается.
	EXPECT_EQ(ParseAffect("защита.от.стихии!"), "");
}

TEST(ObjectsFilter_AffectName, UnknownNameIsNotParsed) {
	EXPECT_EQ(ParseAffect("такого.флага.нет"), "");
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
