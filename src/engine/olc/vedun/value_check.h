/**
 \file value_check.h - a part of the Bylins engine.
 \brief Vedun editor: checking a typed value before it is written into the data file.
 \details What a person types at a Vedun value prompt reaches the document only through CheckValue:
          the value must match the attribute's scheme type (a whole number in range, a number, a
          member of the named list, an identifier...), and it comes back in the form it is stored
          in. An attribute the scheme does not describe is plain text.
*/

#ifndef BYLINS_SRC_ENGINE_OLC_VEDUN_VALUE_CHECK_H_
#define BYLINS_SRC_ENGINE_OLC_VEDUN_VALUE_CHECK_H_

#include "engine/olc/vedun/scheme.h"

#include <string>
#include <string_view>

namespace vedun {

// The outcome of CheckValue: either the value to store (normalized: trimmed, "007" -> "7",
// "1.50" -> "1.5", list members de-duplicated) or the reason it was refused.
struct CheckedValue {
	std::string value;
	std::string error;   // empty = accepted
	[[nodiscard]] bool Ok() const { return error.empty(); }
};

// Longest identifier accepted by an "id"/"idlist" field.
constexpr std::size_t kMaxIdLength = 64;

// Check `raw` against the attribute definition `ad` (nullptr = an undeclared attribute, checked as
// plain text). Unsafe characters (utf8::is_unsafe) are refused, not stripped: the caller strips
// them first and tells the person, so nothing is changed silently. Enum-like fields need their list
// registered in EnumRegistry; a field naming an unknown list is refused rather than left open.
[[nodiscard]] CheckedValue CheckValue(const AttrDef *ad, std::string_view raw);

} // namespace vedun

#endif // BYLINS_SRC_ENGINE_OLC_VEDUN_VALUE_CHECK_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
