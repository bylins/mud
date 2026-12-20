#include <gtest/gtest.h>

#include "utils/saved_file.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

std::string ReadAll(const std::string &path) {
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

// std::rename() под Windows не заменяет существующий файл: вторая запись терялась.
TEST(SavedFile, OverwritesExistingFile) {
	const std::string path = "saved_file_test.yaml";
	std::filesystem::remove(path);

	ASSERT_TRUE(utils::WriteSavedFile(path, "first\n"));
	ASSERT_TRUE(utils::WriteSavedFile(path, "second\n"));
	EXPECT_EQ(ReadAll(path), "second\n");
	EXPECT_FALSE(std::filesystem::exists(path + ".tmp"));

	std::filesystem::remove(path);
}

TEST(SavedFile, FailedReplaceKeepsOldFile) {
	const std::string path = "saved_file_test_keep.yaml";
	ASSERT_TRUE(utils::WriteSavedFile(path, "old\n"));
	EXPECT_FALSE(utils::ReplaceSavedFile(path + ".missing", path));
	EXPECT_EQ(ReadAll(path), "old\n");

	std::filesystem::remove(path);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
