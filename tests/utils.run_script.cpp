// Скрипты почты раньше звались через system("python3 x.py <аргументы> &"), и оболочка
// разбирала аргументы: ';', перевод строки и прочее в них становились командами. Теперь
// RunScriptDetached отдает каждый аргумент в argv как есть.

#include <gtest/gtest.h>

#include "utils/run_script.h"

#ifndef _WIN32

#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

namespace {

std::string ReadWhenReady(const std::string &path) {
	for (int i = 0; i < 100; ++i) {
		std::ifstream f(path);
		std::stringstream s;
		s << f.rdbuf();
		if (!s.str().empty()) {
			return s.str();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	return {};
}

TEST(RunScriptDetached, ShellMetacharactersStayOneArgument) {
	const std::string out = "run_script_test.out";
	const std::string marker = "run_script_test.injected";
	std::remove(out.c_str());
	std::remove(marker.c_str());

	const std::string tricky = "x; touch " + marker + "\n$(touch " + marker + ") & `touch " + marker + "`";
	// printf печатает первый аргумент как формат, второй -- как %s: если строка дошла одним
	// аргументом, она выйдет целиком между скобками.
	utils::RunScriptDetached({"sh", "-c", "printf '[%s]' \"$1\" > " + out, "sh", tricky});

	EXPECT_EQ(ReadWhenReady(out), "[" + tricky + "]");
	std::ifstream injected(marker);
	EXPECT_FALSE(injected.good());

	std::remove(out.c_str());
	std::remove(marker.c_str());
}

TEST(RunScriptDetached, MissingProgramDoesNotThrow) {
	EXPECT_NO_THROW(utils::RunScriptDetached({"no-such-program-for-run-script-test"}));
	EXPECT_NO_THROW(utils::RunScriptDetached({}));
}

}  // namespace

#endif

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
