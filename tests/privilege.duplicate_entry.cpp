// Один uid в двух секциях privilege.xml. Раньше побеждала последняя запись в файле: бог из
// <implementators> с группами, которого заодно вписали в <immortals>, терял все группы. Теперь
// остается запись старшего тира, в каком бы порядке они ни шли, и о повторе сообщается.

#include "administration/privilege_db.h"
#include "utils/logger.h"

#include <gtest/gtest.h>

using privilege::EGodTier;
using privilege::GodEntry;
using privilege::PrivilegeDb;

namespace {

GodEntry MakeEntry(EGodTier tier, const std::string &group) {
	GodEntry e;
	e.name = "Тестбог";
	e.uid = 12345;
	e.tier = tier;
	if (!group.empty()) {
		e.groups.insert(group);
	}
	return e;
}

}  // namespace

TEST(PrivilegeDuplicateEntry, SeniorTierWinsWhenItComesFirst) {
	PrivilegeDb db;
	ErrLogCapture capture;
	db.AddEntry(MakeEntry(EGodTier::kImplementator, "goto"));
	db.AddEntry(MakeEntry(EGodTier::kImmortal, ""));

	const auto *entry = db.FindByUid(12345);
	ASSERT_NE(entry, nullptr);
	EXPECT_EQ(entry->tier, EGodTier::kImplementator);
	EXPECT_EQ(entry->groups.count("goto"), 1u);
	ASSERT_EQ(capture.Messages().size(), 1u);
	EXPECT_NE(capture.Messages()[0].find("Действует <implementators>"), std::string::npos);
}

TEST(PrivilegeDuplicateEntry, SeniorTierWinsWhenItComesLast) {
	PrivilegeDb db;
	ErrLogCapture capture;
	db.AddEntry(MakeEntry(EGodTier::kImmortal, ""));
	db.AddEntry(MakeEntry(EGodTier::kImplementator, "goto"));

	const auto *entry = db.FindByUid(12345);
	ASSERT_NE(entry, nullptr);
	EXPECT_EQ(entry->tier, EGodTier::kImplementator);
	EXPECT_EQ(entry->groups.count("goto"), 1u);
	EXPECT_EQ(capture.Messages().size(), 1u);
}

TEST(PrivilegeDuplicateEntry, SameTierKeepsFirst) {
	PrivilegeDb db;
	ErrLogCapture capture;
	db.AddEntry(MakeEntry(EGodTier::kGod, "goto"));
	db.AddEntry(MakeEntry(EGodTier::kGod, "log"));

	const auto *entry = db.FindByUid(12345);
	ASSERT_NE(entry, nullptr);
	EXPECT_EQ(entry->groups.count("goto"), 1u);
	EXPECT_EQ(entry->groups.count("log"), 0u);
	EXPECT_EQ(capture.Messages().size(), 1u);
}

TEST(PrivilegeDuplicateEntry, SingleEntryIsSilent) {
	PrivilegeDb db;
	ErrLogCapture capture;
	db.AddEntry(MakeEntry(EGodTier::kImmortal, ""));

	EXPECT_NE(db.FindByUid(12345), nullptr);
	EXPECT_TRUE(capture.Messages().empty());
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
