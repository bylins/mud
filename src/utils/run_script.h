/**
\file run_script.h - a part of the Bylins engine.
\brief Запуск внешнего скрипта без командной оболочки.
\detail Раньше скрипты почты звались через system("python3 x.py <аргументы> &"): аргументы
разбирала оболочка, и любой ее спецсимвол в них становился командой. Здесь каждый аргумент
уходит в argv как есть, оболочки нет, процесс не ждем (его подберет обработчик SIGCHLD).
*/

#ifndef UTILS_RUN_SCRIPT_H_
#define UTILS_RUN_SCRIPT_H_

#include <string>
#include <vector>

namespace utils {

// args[0] -- программа (ищется по PATH), дальше ее аргументы. Ошибка запуска пишется в лог.
void RunScriptDetached(const std::vector<std::string> &args);

}  // namespace utils

#endif  // UTILS_RUN_SCRIPT_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
