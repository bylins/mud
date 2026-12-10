/**
\file run_script.cpp - a part of the Bylins engine.
\brief Запуск внешнего скрипта без командной оболочки.
*/

#include "run_script.h"

#include "utils/logger.h"

#ifndef _WIN32
#include <spawn.h>
#include <sys/types.h>
#include <cerrno>
#include <cstring>

extern char **environ;
#endif

namespace utils {

void RunScriptDetached(const std::vector<std::string> &args) {
	if (args.empty()) {
		return;
	}
#ifdef _WIN32
	log("SYSERR: RunScriptDetached: на этой платформе внешние скрипты не запускаются (%s).", args[0].c_str());
#else
	std::vector<char *> argv;
	argv.reserve(args.size() + 1);
	for (const auto &arg : args) {
		argv.push_back(const_cast<char *>(arg.c_str()));
	}
	argv.push_back(nullptr);

	pid_t pid = 0;
	const int rc = posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ);
	if (rc != 0) {
		log("SYSERR: RunScriptDetached: не удалось запустить %s: %s", args[0].c_str(), strerror(rc));
	}
#endif
}

}  // namespace utils

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
