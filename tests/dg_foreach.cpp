// foreach в DG: список собирается подстановкой переменных, и пустая переменная в начале дает
// ведущие пробелы. process_foreach_begin отсчитывал позицию следующего слова от начала списка без
// этих пробелов, а process_foreach_done читает ее от начала полного списка, поэтому второй шаг
// цикла попадал в середину первого слова: при одном пробеле -- пустое значение («wat: bad syntax»),
// при двух -- последняя цифра внума («wat: location not found»).

#include "engine/scripting/dg_scripts.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

int process_foreach_begin(const char *cond, void *go, Script *sc, Trigger *trig, int type);
int process_foreach_done(const char *cond, void *go, Script *sc, Trigger *trig, int type);

namespace {

std::vector<std::string> RunForeach(const std::string &cond) {
	Trigger trig(0, "foreach test", WLD_TRIGGER, 0);
	add_var_cntx(trig.var_list, "empty", "", 0);

	std::vector<std::string> values;
	if (!process_foreach_begin(cond.c_str(), nullptr, nullptr, &trig, WLD_TRIGGER)) {
		return values;
	}
	do {
		values.push_back(find_var_cntx(trig.var_list, "bank", 0).value);
	} while (process_foreach_done(cond.c_str(), nullptr, nullptr, &trig, WLD_TRIGGER) && values.size() < 10);
	return values;
}

}  // namespace

TEST(DgForeach, PlainList) {
	EXPECT_EQ(RunForeach("bank 202462 202476"), (std::vector<std::string>{"202462", "202476"}));
}

TEST(DgForeach, OneEmptyVarInFront) {
	EXPECT_EQ(RunForeach("bank %empty% 202462 202476"), (std::vector<std::string>{"202462", "202476"}));
}

TEST(DgForeach, TwoEmptyVarsInFront) {
	EXPECT_EQ(RunForeach("bank %empty% %empty% 202462 202476"),
			  (std::vector<std::string>{"202462", "202476"}));
}

TEST(DgForeach, SingleWordAfterEmptyVar) {
	EXPECT_EQ(RunForeach("bank %empty% 202462"), (std::vector<std::string>{"202462"}));
}

TEST(DgForeach, OnlyEmptyVarsSkipsLoop) {
	EXPECT_TRUE(RunForeach("bank %empty% %empty%").empty());
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
