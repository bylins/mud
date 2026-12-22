#include "utils/utils.h"
#include "utils/utils_encoding.h"
#include "utils/native_text.h"
#include "engine/network/descriptor_data.h"

#include <gtest/gtest.h>

#include <cstring>

// Helper to convert UTF-8 string to KOI8-R and return as std::string
std::string Utf8ToKoi(const char* utf8_input)
{
	char output[1024] = {0};
	codepages::utf8_to_koi(const_cast<char*>(utf8_input), output);
	return std::string(output);
}

// Helper to create a string from hex bytes
std::string HexToString(const std::initializer_list<unsigned char>& bytes)
{
	return std::string(bytes.begin(), bytes.end());
}

TEST(Utils_Encoding, KeytableMenuPreservesEncodedSamples)
{
	DescriptorData d;
	d.state = EConState::kGetKeytable;
	d.keytable = kKtSelectmenu;

	// Буква «я» во всех вариантах меню, включая экранирование IAC и замены для zMUD.
	const char menu[] = "0) \xD1\r\n1) \xEF\r\n2) \xFF\xFF\r\n3) \xFF\xFF?\r\n"
						"4) z\r\n5) \xD1\x8F\r\n6) z\r\n";
	char out[sizeof(menu) * 3];
	std::memset(out, '!', sizeof(out));
	d.string_to_client_encoding(menu, out);
	EXPECT_EQ(0, std::memcmp(menu, out, sizeof(menu)));

	d.state = EConState::kGetName;
	d.keytable = kCodePageWin;
	d.string_to_client_encoding("я", out);
	EXPECT_STREQ("\xFF\xFF", out);
}

TEST(Utils_Encoding, Utf8ToKoi_EmptyString)
{
	EXPECT_EQ("", Utf8ToKoi(""));
}

TEST(Utils_Encoding, Utf8ToKoi_AsciiPassthrough)
{
	EXPECT_EQ("Hello World", Utf8ToKoi("Hello World"));
	EXPECT_EQ("123 abc XYZ", Utf8ToKoi("123 abc XYZ"));
	EXPECT_EQ("!@#$%^&*()", Utf8ToKoi("!@#$%^&*()"));
}

TEST(Utils_Encoding, Utf8ToKoi_CyrillicUppercase)
{
	// UTF-8: D090 = A (U+0410), D091 = B (U+0411), etc.
	// KOI8-R: A = E1, B = E2, etc.

	// Test "ABC" in Cyrillic (U+0410 U+0411 U+0412)
	// UTF-8: D0 90 D0 91 D0 92
	std::string utf8_abc = "\xD0\x90\xD0\x91\xD0\x92";
	std::string koi_abc = Utf8ToKoi(utf8_abc.c_str());

	// KOI8-R uppercase A=E1, B=E2, V=F7
	EXPECT_EQ(HexToString({0xE1, 0xE2, 0xF7}), koi_abc);
}

TEST(Utils_Encoding, Utf8ToKoi_CyrillicLowercase)
{
	// Test lowercase Cyrillic
	// UTF-8: D0 B0 D0 B1 D0 B2 (a b v)
	std::string utf8_abc = "\xD0\xB0\xD0\xB1\xD0\xB2";
	std::string koi_abc = Utf8ToKoi(utf8_abc.c_str());

	// KOI8-R lowercase a=C1, b=C2, v=D7
	EXPECT_EQ(HexToString({0xC1, 0xC2, 0xD7}), koi_abc);
}

TEST(Utils_Encoding, Utf8ToKoi_NoBreakSpace)
{
	// NO-BREAK SPACE: U+00A0 = UTF-8 C2 A0 = KOI8-R 9A
	std::string utf8_nbsp = "\xC2\xA0";
	std::string koi_nbsp = Utf8ToKoi(utf8_nbsp.c_str());
	EXPECT_EQ(HexToString({0x9A}), koi_nbsp);

	// Multiple NO-BREAK SPACEs
	std::string utf8_3nbsp = "\xC2\xA0\xC2\xA0\xC2\xA0";
	std::string koi_3nbsp = Utf8ToKoi(utf8_3nbsp.c_str());
	EXPECT_EQ(HexToString({0x9A, 0x9A, 0x9A}), koi_3nbsp);
}

TEST(Utils_Encoding, Utf8ToKoi_DegreeSign)
{
	// Degree sign: U+00B0 = UTF-8 C2 B0 = KOI8-R 9C
	std::string utf8_deg = "\xC2\xB0";
	std::string koi_deg = Utf8ToKoi(utf8_deg.c_str());
	EXPECT_EQ(HexToString({0x9C}), koi_deg);
}

TEST(Utils_Encoding, Utf8ToKoi_CopyrightSign)
{
	// Copyright: U+00A9 = UTF-8 C2 A9 = KOI8-R BF
	std::string utf8_copy = "\xC2\xA9";
	std::string koi_copy = Utf8ToKoi(utf8_copy.c_str());
	EXPECT_EQ(HexToString({0xBF}), koi_copy);
}

TEST(Utils_Encoding, Utf8ToKoi_MixedContent)
{
	// Mix of ASCII, Cyrillic, and special chars
	// "Hi " + Cyrillic A + " " + NO-BREAK SPACE + "!"
	std::string utf8_mixed = "Hi \xD0\x90 \xC2\xA0!";
	std::string koi_mixed = Utf8ToKoi(utf8_mixed.c_str());

	// Expected: "Hi " + E1 (KOI A) + " " + 9A (NBSP) + "!"
	std::string expected = "Hi ";
	expected += (char)0xE1;
	expected += " ";
	expected += (char)0x9A;
	expected += "!";
	EXPECT_EQ(expected, koi_mixed);
}

TEST(Utils_Encoding, Utf8ToKoi_YoUppercase)
{
	// Yo uppercase: U+0401 = UTF-8 D0 81 = KOI8-R B3
	std::string utf8_yo = "\xD0\x81";
	std::string koi_yo = Utf8ToKoi(utf8_yo.c_str());
	EXPECT_EQ(HexToString({0xB3}), koi_yo);
}

TEST(Utils_Encoding, Utf8ToKoi_YoLowercase)
{
	// Yo lowercase: U+0451 = UTF-8 D1 91 = KOI8-R A3
	std::string utf8_yo = "\xD1\x91";
	std::string koi_yo = Utf8ToKoi(utf8_yo.c_str());
	EXPECT_EQ(HexToString({0xA3}), koi_yo);
}

TEST(Utils_Encoding, Utf8ToKoi_UnknownCharReplacement)
{
	// Characters not in KOI8-R should be replaced with KOI8_UNKNOWN_CHAR (?)
	// For example, Euro sign: U+20AC = UTF-8 E2 82 AC
	// (This is the raw converter. native_text::to_koi8 runs the transliteration table first,
	// so through that path the euro sign becomes "EUR" and never reaches the placeholder.)
	std::string utf8_euro = "\xE2\x82\xAC";
	std::string koi_euro = Utf8ToKoi(utf8_euro.c_str());
	EXPECT_EQ("?", koi_euro);
}

TEST(Utils_Encoding, Utf8ToKoi_BoxDrawingChars)
{
	// Box drawing: U+2550 = UTF-8 E2 95 90 = KOI8-R A0
	std::string utf8_box = "\xE2\x95\x90";
	std::string koi_box = Utf8ToKoi(utf8_box.c_str());
	EXPECT_EQ(HexToString({0xA0}), koi_box);
}

// Вывод лога в клиентской кодировке (log_stderr = cp1251/alt) -- issue #3787.
//
// Таблицы koi_to_win/koi_to_alt индексируются koi8-байтами и правят буфер побайтно.
// Движок держит текст нативным (UTF-8), где русская буква занимает два байта, поэтому
// нативный текст обязан пройти через to_koi8 ПЕРЕД таблицей. Отдай его таблице как есть --
// и на выходе будет мусор двойной длины, а не cp1251.
TEST(Utils_Encoding, NativeLogLineConvertsToWindowsCodepage)
{
	// "Ага" в UTF-8 -- три русские буквы, шесть байт.
	const std::string native = native_text::from_koi8(Utf8ToKoi("\xD0\x90\xD0\xB3\xD0\xB0"));

	std::string legacy = native_text::to_koi8(native);
	ASSERT_EQ(legacy.size(), 3u) << "к таблице текст должен приходить однобайтным koi8";

	codepages::koi_to_win(legacy.data(), static_cast<int>(legacy.size()));

	// cp1251: А = 0xC0, г = 0xE3, а = 0xE0.
	EXPECT_EQ(legacy, HexToString({0xC0, 0xE3, 0xE0}));
}

TEST(Utils_Encoding, NativeLogLineKeepsAsciiIntact)
{
	// Ровно тот случай, ради которого конверсия и включается: латиница и цифры в логе
	// не должны меняться ни на шаг.
	std::string legacy = native_text::to_koi8("SYSERR: boot failed (code 42)");
	codepages::koi_to_win(legacy.data(), static_cast<int>(legacy.size()));
	EXPECT_EQ(legacy, "SYSERR: boot failed (code 42)");
}
// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
