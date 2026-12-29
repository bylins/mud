// Vedun editor: CheckValue (what a value prompt accepts) and utf8::remove_unsafe (the invisible /
// control-character filter applied before it).
//
// Non-ASCII test strings are spelled as UTF-8 byte escapes, as in tests/utf8.cpp.

#include <gtest/gtest.h>

#include "engine/olc/vedun/enum_registry.h"
#include "gameplay/abilities/talents_actions.h"
#include "engine/olc/vedun/scheme.h"
#include "engine/olc/vedun/value_check.h"
#include "utils/parser_wrapper.h"
#include "utils/utf8.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace {

vedun::AttrDef Def(vedun::FieldType type) {
	vedun::AttrDef def;
	def.name = "x";
	def.type = type;
	return def;
}

vedun::AttrDef Ranged(vedun::FieldType type, long min, long max) {
	auto def = Def(type);
	def.min = min;
	def.max = max;
	return def;
}

vedun::AttrDef Listed(vedun::FieldType type, const std::string &enum_type) {
	auto def = Def(type);
	def.enum_type = enum_type;
	return def;
}

std::string Accepted(const vedun::AttrDef &def, const std::string &raw) {
	const auto checked = vedun::CheckValue(&def, raw);
	EXPECT_TRUE(checked.Ok()) << "'" << raw << "' refused: " << checked.error;
	return checked.value;
}

bool Refused(const vedun::AttrDef &def, const std::string &raw) {
	return !vedun::CheckValue(&def, raw).Ok();
}

// "Привет" -- Cyrillic, must pass every text check untouched.
const std::string kPrivet = "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82";

}  // namespace

TEST(Utf8RemoveUnsafe, KeepsOrdinaryText) {
	EXPECT_EQ(utf8::remove_unsafe("kFire|kAir"), "kFire|kAir");
	EXPECT_EQ(utf8::remove_unsafe(kPrivet + " $n &R{name}&n"), kPrivet + " $n &R{name}&n");
	EXPECT_EQ(utf8::remove_unsafe(""), "");
}

TEST(Utf8RemoveUnsafe, DropsDirectionMarksAndInvisibles) {
	EXPECT_EQ(utf8::remove_unsafe("a\xE2\x80\x8F" "b"), "ab");           // U+200F right-to-left mark
	EXPECT_EQ(utf8::remove_unsafe("a\xE2\x80\xAE" "b"), "ab");           // U+202E right-to-left override
	EXPECT_EQ(utf8::remove_unsafe("a\xE2\x81\xA6" "b"), "ab");           // U+2066 left-to-right isolate
	EXPECT_EQ(utf8::remove_unsafe("a\xD8\x9C" "b"), "ab");               // U+061C Arabic letter mark
	EXPECT_EQ(utf8::remove_unsafe("a\xE2\x80\x8B" "b"), "ab");           // U+200B zero-width space
	EXPECT_EQ(utf8::remove_unsafe("a\xE2\x80\x8D" "b"), "ab");           // U+200D zero-width joiner
	EXPECT_EQ(utf8::remove_unsafe("\xEF\xBB\xBF" "ab"), "ab");           // U+FEFF byte order mark
	EXPECT_EQ(utf8::remove_unsafe("a\xC2\xAD" "b"), "ab");               // U+00AD soft hyphen
	EXPECT_EQ(utf8::remove_unsafe("a\xE2\x80\xA8" "b"), "ab");           // U+2028 line separator
	EXPECT_EQ(utf8::remove_unsafe("a\xEF\xB8\x8F" "b"), "ab");           // U+FE0F variation selector
	EXPECT_EQ(utf8::remove_unsafe("a\xF3\xA0\x80\x81" "b"), "ab");       // U+E0001 language tag
	EXPECT_EQ(utf8::remove_unsafe("a\xEE\x80\x80" "b"), "ab");           // U+E000 private use
}

TEST(Utf8RemoveUnsafe, DropsControlsAndBrokenBytes) {
	EXPECT_EQ(utf8::remove_unsafe("a\tb\x1B[1mc\x7F"), "ab[1mc");        // TAB, ESC, DEL
	EXPECT_EQ(utf8::remove_unsafe("a\xC2\x85" "b"), "ab");               // U+0085 C1 control
	EXPECT_EQ(utf8::remove_unsafe("a\xFF" "b\xD0"), "ab");               // ill-formed bytes
}

TEST(VedunCheckValue, IntAcceptsOnlyWholeNumbersInRange) {
	const auto def = Ranged(vedun::FieldType::kInt, -1, 100);
	EXPECT_EQ(Accepted(def, "42"), "42");
	EXPECT_EQ(Accepted(def, "-1"), "-1");
	EXPECT_EQ(Accepted(def, "007"), "7");
	EXPECT_EQ(Accepted(def, " 5 "), "5");
	for (const char *bad : {"101", "-2", "1.5", "+5", "5a", "0x10", "1e2", "--1", "-", "five", "5 6"}) {
		EXPECT_TRUE(Refused(def, bad)) << bad;
	}
	const auto unbounded = Def(vedun::FieldType::kInt);
	EXPECT_EQ(Accepted(unbounded, "2147483647"), "2147483647");
	EXPECT_TRUE(Refused(unbounded, "2147483648"));
	EXPECT_TRUE(Refused(unbounded, "99999999999999999999"));
}

TEST(VedunCheckValue, DoubleAcceptsIntegersAndDecimals) {
	const auto def = Ranged(vedun::FieldType::kDouble, 0, 100);
	EXPECT_EQ(Accepted(def, "5"), "5");
	EXPECT_EQ(Accepted(def, "0.15"), "0.15");
	EXPECT_EQ(Accepted(def, ".5"), "0.5");
	EXPECT_EQ(Accepted(def, "1.50"), "1.5");
	EXPECT_EQ(Accepted(def, "1e1"), "10");
	EXPECT_EQ(Accepted(def, "-0"), "0");
	EXPECT_EQ(Accepted(def, "1."), "1");
	for (const char *bad : {"100.5", "-0.1", "0,5", "nan", "inf", "0x1p3", "+1", ".", "e5", "1e", "1.2.3", "abc"}) {
		EXPECT_TRUE(Refused(def, bad)) << bad;
	}
	EXPECT_TRUE(Refused(Def(vedun::FieldType::kDouble), "1e999"));
}

TEST(VedunCheckValue, BoolAcceptsKnownSpellings) {
	const auto def = Def(vedun::FieldType::kBool);
	for (const char *ok : {"true", "false", "Y", "N", "1", "0"}) {
		EXPECT_EQ(Accepted(def, ok), ok);
	}
	EXPECT_TRUE(Refused(def, "yes"));
	EXPECT_TRUE(Refused(def, "2"));
}

TEST(VedunCheckValue, EnumAndFlagsetAcceptOnlyListMembers) {
	vedun::EnumRegistry::Instance().RegisterNames("ETestColour", {"kRed", "kGreen", "kBlue"});
	const auto one = Listed(vedun::FieldType::kEnum, "ETestColour");
	EXPECT_EQ(Accepted(one, "kGreen"), "kGreen");
	EXPECT_TRUE(Refused(one, "kgreen"));
	EXPECT_TRUE(Refused(one, "kRed|kBlue"));
	EXPECT_TRUE(Refused(one, "~kRed"));

	const auto many = Listed(vedun::FieldType::kFlagset, "ETestColour");
	EXPECT_EQ(Accepted(many, "kRed | kBlue"), "kRed|kBlue");
	EXPECT_EQ(Accepted(many, "kRed|kRed"), "kRed");
	EXPECT_TRUE(Refused(many, "kRed|kPink"));
	EXPECT_TRUE(Refused(many, "kRed||kBlue"));
	EXPECT_TRUE(Refused(many, "kRed|"));
	EXPECT_TRUE(Refused(many, "~kRed"));

	const auto list = Listed(vedun::FieldType::kList, "ETestColour");
	EXPECT_EQ(Accepted(list, "*"), "*");
	EXPECT_TRUE(Refused(many, "*"));
	// "*" already means every one; the game would drop the names next to it.
	EXPECT_TRUE(Refused(list, "*|kRed"));
	EXPECT_TRUE(Refused(list, "kRed | *"));
}

// The combined affect list takes the other spellings EAffect takes.
TEST(VedunCheckValue, AffectOrRoomAffectTakesTheAffectSpellings) {
	vedun::RegisterEditorEnums();
	const auto def = Listed(vedun::FieldType::kEnum, "EAffectOrRoomAffect");
	EXPECT_EQ(Accepted(def, "kWirchery"), "kWirchery");
	EXPECT_EQ(Accepted(def, "kUndefined"), "kUndefined");
	EXPECT_EQ(Accepted(def, "kBlind"), "kBlind");
}

// Every yes/no spelling the editor accepts must mean the same to the game.
TEST(VedunCheckValue, BoolSpellingsReadTheSameInTheActionLoader) {
	const auto path = std::filesystem::temp_directory_path() / "vedun_bool_test.xml";
	for (const auto &[spelling, expected] : {std::pair{"true", true}, std::pair{"Y", true}, std::pair{"y", true},
			std::pair{"1", true}, std::pair{"false", false}, std::pair{"N", false}, std::pair{"n", false},
			std::pair{"0", false}}) {
		EXPECT_EQ(Accepted(Def(vedun::FieldType::kBool), spelling), spelling);
		std::ofstream(path) << "<talent_actions><action reset=\"" << spelling
			<< "\"><alter_obj handler=\"AlterWeaveRestore\" bypass_noalter=\"" << spelling
			<< "\"/></action></talent_actions>";
		parser_wrapper::DataNode doc(path);
		talents_actions::Actions actions;
		ASSERT_EQ(actions.TryBuild(doc), "") << spelling;
		ASSERT_EQ(actions.list().size(), 1u);
		EXPECT_EQ(actions.list().front().GetReset(), expected) << spelling;
		EXPECT_EQ(actions.list().front().GetAlterObj().bypass_noalter, expected) << spelling;
	}
	std::filesystem::remove(path);
}

TEST(VedunCheckValue, UnregisteredListIsNotEditable) {
	EXPECT_TRUE(Refused(Listed(vedun::FieldType::kEnum, "ENoSuchList"), "kAnything"));
	EXPECT_TRUE(Refused(Listed(vedun::FieldType::kFlagset, ""), "kAnything"));
}

TEST(VedunCheckValue, IdsAreLatinIdentifiers) {
	const auto id = Def(vedun::FieldType::kId);
	for (const char *ok : {"kBegin", "Bryansk", "AdditionalPotions", "bone_dog", "Kiev2"}) {
		EXPECT_EQ(Accepted(id, ok), ok);
	}
	for (const char *bad : {"2Kiev", "_x", "k Begin", "k-Begin", "k|Begin"}) {
		EXPECT_TRUE(Refused(id, bad)) << bad;
	}
	EXPECT_TRUE(Refused(id, kPrivet));
	EXPECT_TRUE(Refused(id, std::string(vedun::kMaxIdLength + 1, 'a')));

	const auto ids = Def(vedun::FieldType::kIdList);
	EXPECT_EQ(Accepted(ids, "curse | hex|curse"), "curse|hex");
	EXPECT_TRUE(Refused(ids, "curse|2hex"));
}

TEST(VedunCheckValue, IntListChecksEveryNumber) {
	const auto def = Ranged(vedun::FieldType::kIntList, 0, 99999);
	EXPECT_EQ(Accepted(def, "4008|5008"), "4008|5008");
	EXPECT_EQ(Accepted(def, "04008|4008|5008"), "4008|5008");
	EXPECT_TRUE(Refused(def, "4008|-1"));
	EXPECT_TRUE(Refused(def, "4008|x"));
	EXPECT_TRUE(Refused(def, "4008||5008"));
}

TEST(VedunCheckValue, TextIsKeptAsTypedButMustBeClean) {
	const auto text = Def(vedun::FieldType::kString);
	EXPECT_EQ(Accepted(text, "  ## " + kPrivet), "  ## " + kPrivet);
	EXPECT_EQ(Accepted(text, " "), " ");
	EXPECT_TRUE(Refused(text, ""));
	EXPECT_TRUE(Refused(text, "a\xE2\x80\xAE" "b"));   // right-to-left override
	EXPECT_TRUE(Refused(text, "a\x1B" "b"));
	EXPECT_TRUE(Refused(text, "a\xFF"));
	// An attribute the scheme does not describe is text too.
	EXPECT_TRUE(vedun::CheckValue(nullptr, kPrivet).Ok());
	EXPECT_FALSE(vedun::CheckValue(nullptr, "a\xE2\x80\x8F").Ok());
}

// Every value in the shipped configs must pass its own scheme: a scheme stricter than the data is a
// field the editor would refuse to keep. Set VEDUN_CHECK_CFG_DIR to check another cfg tree (e.g. a
// server's) against the repository schemes.
namespace {

const std::set<std::string> kRuntimeLists = {"ECityId", "ECurrencyId", "ShopItemSetId"};

// The repository's scheme for DATA_FILE, a file under CFG_ROOT: the same relative directory or one
// above it, in lib.template/cfg (lib/cfg is the world repository's, not this one's).
std::filesystem::path SchemeFor(const std::filesystem::path &cfg_root, const std::filesystem::path &data_file) {
	const auto repo_cfg = std::filesystem::path(BYLINS_SOURCE_ROOT) / "lib.template" / "cfg";
	auto dir = repo_cfg / std::filesystem::relative(data_file.parent_path(), cfg_root);
	const std::string name = data_file.stem().string() + ".scheme";
	for (int depth = 0; depth < 4; ++depth) {
		if (std::filesystem::exists(dir / name)) {
			return dir / name;
		}
		if (dir == repo_cfg) {
			break;
		}
		dir = dir.parent_path();
	}
	return {};
}

void CheckNode(const vedun::Scheme &scheme, parser_wrapper::DataNode node, const std::string &parent,
			   const std::string &where, std::vector<std::string> &problems) {
	const std::string name = node.GetName();
	if (const vedun::TagDef *td = scheme.FindTag(name, parent)) {
		for (const auto &[attr, value] : node.Attributes()) {
			const vedun::AttrDef *ad = td->FindAttr(attr);
			// Read-only attributes (the ids of message sheaves, kDefault included) are never typed in.
			if (ad == nullptr || ad->readonly || value.empty() || kRuntimeLists.count(ad->enum_type)) {
				continue;
			}
			const auto checked = vedun::CheckValue(ad, value);
			if (!checked.Ok()) {
				problems.push_back(where + ": <" + name + " " + attr + "=\"" + value + "\">: " + checked.error);
			}
		}
	}
	for (auto &child : node.Children()) {
		CheckNode(scheme, child, name, where, problems);
	}
}

}  // namespace

TEST(VedunCheckValue, ShippedDataPassesItsSchemes) {
	vedun::RegisterEditorEnums();
	const char *env = std::getenv("VEDUN_CHECK_CFG_DIR");
	const std::filesystem::path cfg_root = env && *env
		? std::filesystem::path(env)
		: std::filesystem::path(BYLINS_SOURCE_ROOT) / "lib.template" / "cfg";
	std::vector<std::string> problems;
	int checked_files = 0;
	for (const auto &entry : std::filesystem::recursive_directory_iterator(cfg_root)) {
		if (entry.path().extension() != ".xml") {
			continue;
		}
		const auto scheme_path = SchemeFor(cfg_root, entry.path());
		if (scheme_path.empty()) {
			continue;
		}
		const auto scheme = vedun::LoadScheme(scheme_path);
		parser_wrapper::DataNode doc(entry.path());
		if (doc.IsEmpty()) {
			continue;
		}
		++checked_files;
		const std::string root = doc.GetName();
		for (auto &child : doc.Children()) {
			CheckNode(scheme, child, root, entry.path().filename().string(), problems);
		}
	}
	EXPECT_GT(checked_files, 0);
	for (const auto &problem : problems) {
		ADD_FAILURE() << problem;
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
