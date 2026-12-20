#pragma once

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "utils/logger.h"

namespace utils {

// The caller has closed the temporary file in the destination directory.
// The Windows CRT rename() refuses to replace an existing file. Use the
// same replacement semantics as StateManager::SaveText. Never unlink first.
[[nodiscard]] inline bool ReplaceSavedFile(const std::string &temp, const std::string &path) {
	std::error_code ec;
	std::filesystem::rename(temp, path, ec);
	if (ec) {
		log("SYSERR: cannot replace '%s' with '%s': %s (%d)",
			path.c_str(), temp.c_str(), ec.message().c_str(), ec.value());
		return false;
	}
	return true;
}

// Write bytes unchanged (UTF-8 world files or binary statistics).
[[nodiscard]] inline bool WriteSavedFile(const std::string &path, const std::string &bytes) {
	const std::string temp = path + ".tmp";
	std::ofstream out(temp, std::ios::binary | std::ios::trunc);
	if (!out) {
		log("SYSERR: cannot open '%s' for writing", temp.c_str());
		return false;
	}
	out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
	out.close();
	if (!out) {
		log("SYSERR: cannot write or close '%s'", temp.c_str());
		return false;
	}
	return ReplaceSavedFile(temp, path);
}

}  // namespace utils
