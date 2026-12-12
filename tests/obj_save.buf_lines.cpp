// Разбор файла предметов: '#' и '$' -- граница записи только в начале строки. savevar пишет
// в поле DGsc переменные через '#' ("DGsc: mstime 1796990483#~"), и раньше чтение рвалось
// на этом символе: следующая "запись" начиналась посреди поля, ее внум читался как 0,
// и все вещи после такого предмета пропадали.

#include <gtest/gtest.h>

#include "engine/structs/structs.h"

#include <string>
#include <vector>

extern int get_buf_line(char **source, char *target);
extern int get_buf_lines(char **source, char *target);

TEST(ObjSaveBufLines, HashInsideFieldIsContent) {
	std::string text = "DGsc: mstime 1796990483#~\n#58915\n";
	std::vector<char> data(text.begin(), text.end());
	data.push_back('\0');
	char *pos = data.data();
	std::vector<char> target(kMaxStringLength);

	ASSERT_TRUE(get_buf_lines(&pos, target.data()));
	EXPECT_STREQ("DGsc: mstime 1796990483#", target.data());
	EXPECT_EQ('#', *pos);    // остановились на начале следующей записи
	EXPECT_FALSE(get_buf_lines(&pos, target.data()));    // а дальше нового поля нет
}

TEST(ObjSaveBufLines, DollarInsideFieldIsContent) {
	std::string text = "Clbl: цена 5$~\n$\n";
	std::vector<char> data(text.begin(), text.end());
	data.push_back('\0');
	char *pos = data.data();
	std::vector<char> target(kMaxStringLength);

	ASSERT_TRUE(get_buf_lines(&pos, target.data()));
	EXPECT_STREQ("Clbl: цена 5$", target.data());
	EXPECT_EQ('$', *pos);
}

TEST(ObjSaveBufLines, HashAtLineStartEndsRecord) {
	std::string text = "#200051\nOuid: 1~\n";
	std::vector<char> data(text.begin(), text.end());
	data.push_back('\0');
	char *pos = data.data();
	std::vector<char> target(kMaxStringLength);

	// Чтение, начатое прямо на '#', -- это уже следующая запись.
	EXPECT_FALSE(get_buf_lines(&pos, target.data()));
	EXPECT_EQ(data.data(), pos);
	// Внум после '#' читается строкой целиком.
	++pos;
	ASSERT_TRUE(get_buf_line(&pos, target.data()));
	EXPECT_STREQ("200051", target.data());
}
