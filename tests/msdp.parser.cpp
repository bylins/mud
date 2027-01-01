#include <gtest/gtest.h>

#include "engine/network/telnet.h"
#include "engine/network/msdp/msdp_parser.h"

TEST(MSDP_Parser, EmptyRequest)
{
	const char* request = "";

	size_t conversation_length = 0;
	::msdp::parsed_request_t result;

	EXPECT_EQ(true, !::msdp::parse_request(request, 0, conversation_length, result));
	EXPECT_EQ(0u, conversation_length);
}

TEST(MSDP_Parser, SimpleVariable_Tailless_TailNotRequired)
{
	const char request[] = {::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', ::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e'};

	size_t conversation_length = 0;
	::msdp::parsed_request_t result;

	EXPECT_EQ(true, ::msdp::parse_request(request, sizeof(request), conversation_length, result, false));
	EXPECT_EQ(sizeof(request), conversation_length);
}

TEST(MSDP_Parser, SimpleVariable_Tailless_TailRequired)
{
	const char request[] = { ::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', ::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e' };

	size_t conversation_length = 0;
	::msdp::parsed_request_t result;

	EXPECT_EQ(true, !::msdp::parse_request(request, sizeof(request), conversation_length, result, true));
	EXPECT_EQ(0u, conversation_length);
}

TEST(MSDP_Parser, SimpleVariable_WithTail_TailNotRequired)
{
	const char request[] = { ::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', ::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', char(IAC), char(SE) };

	size_t conversation_length = 0;
	::msdp::parsed_request_t result;

	EXPECT_EQ(true, ::msdp::parse_request(request, sizeof(request), conversation_length, result, false));
	EXPECT_EQ(sizeof(request) - ::msdp::TAIL_LENGTH, conversation_length);
}

TEST(MSDP_Parser, SimpleVariable_WithTail_TailRequired)
{
	const char request[] = { ::msdp::MSDP_VAR, 'n', 'a', 'm', 'e', ::msdp::MSDP_VAL, 'v', 'a', 'l', 'u', 'e', char(IAC), char(SE) };

	size_t conversation_length = 0;
	::msdp::parsed_request_t result;

	EXPECT_EQ(true, ::msdp::parse_request(request, sizeof(request), conversation_length, result, true));
	EXPECT_EQ(sizeof(request), conversation_length);
}

TEST(MSDP_Parser, REPORT_ROOM)
{
	const char request[] = "\x01" "REPORT\x02" "ROOM\xff\xf0";

	size_t conversation_length = 0;
	::msdp::parsed_request_t result;

	EXPECT_EQ(true, ::msdp::parse_request(request, sizeof(request) - 1, conversation_length, result, true));
	EXPECT_EQ(sizeof(request) - 1, conversation_length);
}

TEST(MSDP_Parser, CompositeValueConsumesExactlyOneRequest) {
	const std::string next = "\1SEND\2ROOM_VIEW\xff\xf0";
	for (const auto *value : {"\5\6", "\3\4", "\5\2abc\2def\6", "\3\1ID\2abc\1NAME\2def\4",
							  "\5\2\3\1ID\2abc\4\2def\6", "\3\1IDS\2\5\2abc\2def\6\4"}) {
		const std::string first = std::string("\1CHARACTER_VIEW\2") + value + "\xff\xf0";
		const auto input = first + next;
		size_t used = 0;
		msdp::parsed_request_t request;
		ASSERT_TRUE(msdp::parse_request(input.data(), input.size(), used, request));
		ASSERT_EQ(used, first.size());
		EXPECT_EQ(request->name(), "CHARACTER_VIEW");
		size_t remaining = 0;
		ASSERT_TRUE(msdp::parse_request(input.data() + used, input.size() - used, remaining, request));
		EXPECT_EQ(remaining, next.size());
		EXPECT_EQ(request->name(), "SEND");
	}
}

TEST(MSDP_Parser, IncompleteArrayOrTableDoesNotConsumeTheNextRequest) {
	for (const auto *value : {"\5\2abc", "\3\1ID\2abc", "\5\2abc\4", "\3\1ID\2abc\6",
							  "\3\1ID", "\5\2abc\1NAME\2def\6", "\3\1ID\2abc\2def\4"}) {
		const auto input = std::string("\1CHARACTER_VIEW\2") + value + "\xff\xf0\1SEND\2ROOM_VIEW\xff\xf0";
		size_t used = 0;
		msdp::parsed_request_t request;
		EXPECT_FALSE(msdp::parse_request(input.data(), input.size(), used, request));
		EXPECT_EQ(used, 0u);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
