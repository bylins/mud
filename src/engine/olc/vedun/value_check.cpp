/**
 \file value_check.cpp - a part of the Bylins engine.
 \brief Vedun editor: checking a typed value before it is written into the data file.
*/

#include "value_check.h"

#include "engine/olc/vedun/enum_registry.h"
#include "utils/utf8.h"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <set>
#include <vector>

namespace vedun {

namespace {

bool IsSpace(char c) {
	return c == ' ' || c == '\t';
}

std::string_view Trim(std::string_view s) {
	while (!s.empty() && IsSpace(s.front())) {
		s.remove_prefix(1);
	}
	while (!s.empty() && IsSpace(s.back())) {
		s.remove_suffix(1);
	}
	return s;
}

// '|'-separated tokens, each trimmed. An empty token ("a||b", a trailing '|') is kept as "" so the
// caller can refuse it.
std::vector<std::string_view> SplitPipe(std::string_view s) {
	std::vector<std::string_view> out;
	std::size_t start = 0;
	while (true) {
		const auto pos = s.find('|', start);
		out.push_back(Trim(s.substr(start, pos == std::string_view::npos ? std::string_view::npos : pos - start)));
		if (pos == std::string_view::npos) {
			return out;
		}
		start = pos + 1;
	}
}

bool IsDigit(char c) {
	return c >= '0' && c <= '9';
}

bool IsLatinLetter(char c) {
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

// An optional '-' and at least one digit, nothing else: no '+', no spaces, no 0x, no exponent.
bool IsIntegerText(std::string_view s) {
	if (!s.empty() && s.front() == '-') {
		s.remove_prefix(1);
	}
	if (s.empty()) {
		return false;
	}
	for (const char c : s) {
		if (!IsDigit(c)) {
			return false;
		}
	}
	return true;
}

// An optional '-', digits with an optional fractional part (or a bare fraction like ".5"), and an
// optional exponent. Rejects what strtod would also take: "nan", "inf", hex floats, '+', ','.
bool IsDecimalText(std::string_view s) {
	std::size_t i = 0;
	if (i < s.size() && s[i] == '-') {
		++i;
	}
	std::size_t digits = 0;
	while (i < s.size() && IsDigit(s[i])) {
		++i;
		++digits;
	}
	if (i < s.size() && s[i] == '.') {
		++i;
		while (i < s.size() && IsDigit(s[i])) {
			++i;
			++digits;
		}
	}
	if (digits == 0) {
		return false;
	}
	if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
		++i;
		if (i < s.size() && (s[i] == '-' || s[i] == '+')) {
			++i;
		}
		std::size_t exp_digits = 0;
		while (i < s.size() && IsDigit(s[i])) {
			++i;
			++exp_digits;
		}
		if (exp_digits == 0) {
			return false;
		}
	}
	return i == s.size();
}

// A Latin letter, then Latin letters, digits and '_': the shape of every text id in the configs
// (kBegin, Bryansk, AdditionalPotions, bone_dog).
bool IsIdText(std::string_view s) {
	if (s.empty() || s.size() > kMaxIdLength || !IsLatinLetter(s.front())) {
		return false;
	}
	for (const char c : s) {
		if (!IsLatinLetter(c) && !IsDigit(c) && c != '_') {
			return false;
		}
	}
	return true;
}

std::string RangeError(const AttrDef &ad) {
	if (ad.min && ad.max) {
		return fmt::format("must be from {} to {}", *ad.min, *ad.max);
	}
	if (ad.min) {
		return fmt::format("must be at least {}", *ad.min);
	}
	return fmt::format("must be at most {}", *ad.max);
}

bool OutOfRange(const AttrDef &ad, double v) {
	return (ad.min && v < static_cast<double>(*ad.min)) || (ad.max && v > static_cast<double>(*ad.max));
}

CheckedValue Refuse(std::string error) {
	return {std::string(), std::move(error)};
}

CheckedValue Accept(std::string value) {
	return {std::move(value), std::string()};
}

// One whole number: digits only, inside int and the scheme range. Normalized ("007" -> "7").
CheckedValue CheckInt(const AttrDef &ad, std::string_view s) {
	if (!IsIntegerText(s)) {
		return Refuse(fmt::format("'{}' is not a whole number", s));
	}
	long long n = 0;
	const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
	if (ec != std::errc() || end != s.data() + s.size() || n < INT_MIN || n > INT_MAX) {
		return Refuse(fmt::format("'{}' is too large", s));
	}
	if (OutOfRange(ad, static_cast<double>(n))) {
		return Refuse(RangeError(ad));
	}
	return Accept(std::to_string(n));
}

CheckedValue CheckDouble(const AttrDef &ad, std::string_view s) {
	if (!IsDecimalText(s)) {
		return Refuse(fmt::format("'{}' is not a number (use a dot: 0.15)", s));
	}
	double v = 0.0;
	const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
	if (ec != std::errc() || end != s.data() + s.size() || !std::isfinite(v)) {
		return Refuse(fmt::format("'{}' is out of range", s));
	}
	if (OutOfRange(ad, v)) {
		return Refuse(RangeError(ad));
	}
	if (v == 0.0) {
		v = 0.0;   // "-0" is stored as "0"
	}
	return Accept(fmt::format("{}", v));   // shortest form that reads back as the same number
}

// The tokens of a '|'-separated value, each checked by `check_token`, which refuses it or gives the
// token as it is stored ("007" -> "7"); repeats are dropped. An empty token is refused: "a||b" or a
// trailing '|' is a typo.
template<typename CheckToken>
CheckedValue CheckTokens(std::string_view s, CheckToken check_token) {
	std::string joined;
	std::set<std::string> seen;
	for (const auto token : SplitPipe(s)) {
		if (token.empty()) {
			return Refuse("empty item in the list (two '|' in a row, or one at the end)");
		}
		const CheckedValue checked = check_token(token);
		if (!checked.Ok()) {
			return checked;
		}
		if (seen.insert(checked.value).second) {
			joined += (joined.empty() ? "" : "|") + checked.value;
		}
	}
	return Accept(joined);
}

}  // namespace

CheckedValue CheckValue(const AttrDef *ad, std::string_view raw) {
	if (!utf8::is_valid(raw)) {
		return Refuse("the text is not valid UTF-8");
	}
	if (utf8::remove_unsafe(raw).size() != raw.size()) {
		return Refuse("the text contains control or invisible characters");
	}
	// Text is kept as is: a message in a file may start with spaces on purpose, and a lone space is
	// how some message files spell "say nothing". (At the editor's prompt the game input has already
	// dropped the leading spaces.) Every other type is a token, and spaces around it mean nothing.
	if (ad == nullptr || ad->type == FieldType::kString || ad->type == FieldType::kMultiline) {
		if (raw.empty()) {
			return Refuse("the value is empty");
		}
		return Accept(std::string(raw));
	}
	const std::string_view s = Trim(raw);
	if (s.empty()) {
		return Refuse("the value is empty");
	}
	const auto &reg = EnumRegistry::Instance();
	const auto list_known = [&reg, ad]() { return !ad->enum_type.empty() && reg.Known(ad->enum_type); };
	const std::string unknown_list = fmt::format(
		"the list of values for this field ({}) is not available, so it cannot be edited",
		ad->enum_type.empty() ? "none named in the scheme" : ad->enum_type);
	switch (ad->type) {
		case FieldType::kInt:
			return CheckInt(*ad, s);
		case FieldType::kDouble:
			return CheckDouble(*ad, s);
		case FieldType::kBool: {
			static const std::set<std::string, std::less<>> ok = {"true", "false", "Y", "N", "y", "n", "1", "0"};
			if (ok.find(s) == ok.end()) {
				return Refuse("expected true / false (or Y / N)");
			}
			return Accept(std::string(s));
		}
		case FieldType::kEnum: {
			if (!list_known()) {
				return Refuse(unknown_list);
			}
			if (!reg.ValueOf(ad->enum_type, std::string(s)).has_value()) {
				return Refuse(fmt::format("'{}' is not a {} value", s, ad->enum_type));
			}
			return Accept(std::string(s));
		}
		case FieldType::kFlagset:
		case FieldType::kList: {
			if (!list_known()) {
				return Refuse(unknown_list);
			}
			const bool wildcard = ad->type == FieldType::kList;
			// "*" means every eligible one, so it stands alone: the game reads "*|kCurse" as "*".
			const auto tokens = SplitPipe(s);
			if (wildcard && tokens.size() > 1 && std::find(tokens.begin(), tokens.end(), "*") != tokens.end()) {
				return Refuse("'*' stands alone: it already means every one");
			}
			return CheckTokens(s, [&reg, ad, wildcard](std::string_view token) -> CheckedValue {
				if (wildcard && token == "*") {
					return Accept("*");   // the "any eligible" wildcard
				}
				if (!reg.ValueOf(ad->enum_type, std::string(token)).has_value()) {
					return Refuse(fmt::format("'{}' is not a {} value", token, ad->enum_type));
				}
				return Accept(std::string(token));
			});
		}
		case FieldType::kIntList:
			return CheckTokens(s, [ad](std::string_view token) -> CheckedValue {
				return CheckInt(*ad, token);
			});
		case FieldType::kId:
			if (!IsIdText(s)) {
				return Refuse(fmt::format("'{}' is not an id: Latin letters, digits and '_', "
					"starting with a letter, at most {} characters", s, kMaxIdLength));
			}
			return Accept(std::string(s));
		case FieldType::kIdList:
			return CheckTokens(s, [](std::string_view token) -> CheckedValue {
				if (!IsIdText(token)) {
					return Refuse(fmt::format("'{}' is not an id: Latin letters, digits and '_', "
						"starting with a letter, at most {} characters", token, kMaxIdLength));
				}
				return Accept(std::string(token));
			});
		case FieldType::kString:
		case FieldType::kMultiline:
			break;   // handled above
	}
	return Accept(std::string(s));
}

} // namespace vedun

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
