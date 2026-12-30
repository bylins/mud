/**
 \file scheme.h - a part of the Bylins engine.
 \brief Vedun editor: the optional .scheme sidecar (issue.vedun-editor Phase 2).
 \details A data file (e.g. lib/cfg/spells.xml) may have a same-name `.scheme` sidecar describing its
          per-tag grammar: each tag's attribute TYPES (so the editor can show enum pick-lists, ranges,
          help) and which child tags it may contain, plus a list of elements that must not be edited.
          The scheme is XML (parsed via DataNode). It is OPTIONAL: with no scheme every field is a
          plain string box (still validated on save by the loader); the scheme only adds affordances.

          Format:
            <scheme>
              <prohibited><element id="kUndefined"/> ...</prohibited>
              <tag name="spell" desc="...">
                <attr name="id" type="enum" enum="ESpell" readonly="Y" desc="..."/>
                <attr name="danger" type="int" min="0" max="100" desc="..."/>
                <child tag="misc"/> ...
              </tag>
              ...
            </scheme>
*/

#ifndef BYLINS_SRC_ENGINE_OLC_VEDUN_SCHEME_H_
#define BYLINS_SRC_ENGINE_OLC_VEDUN_SCHEME_H_

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace vedun {

enum class FieldType {
	kString,     // free text (the default for un-declared fields)
	kInt,
	kDouble,
	kBool,
	kEnum,       // a single enum token; enum_type names the enum (e.g. "EElement")
	kFlagset,    // pipe-separated enum tokens (e.g. "kMagDamage|kMagAffects")
	kList,       // a list of enum tokens (ordered) -- reserved for later phases
	kIntList,    // a pipe-separated list of integers (e.g. object vnums)
	kMultiline,  // multi-line text
	kId,         // a text id defined by the data itself (kBegin, Bryansk): Latin letters, digits, '_'
	kIdList,     // a pipe-separated list of such ids (e.g. spell tags)
};

// The type named in a scheme's type="..."; nullopt for a name that is not a type.
[[nodiscard]] std::optional<FieldType> ParseFieldType(const std::string &name);
[[nodiscard]] const char *FieldTypeName(FieldType type);

struct AttrDef {
	std::string name;
	FieldType type{FieldType::kString};
	std::string enum_type;          // for kEnum/kFlagset/kList: the enum name resolved via EnumRegistry
	bool readonly{false};
	std::optional<long> min;        // numeric bounds (kInt/kDouble), optional
	std::optional<long> max;
	std::string desc;
};

// An allowed child of a tag. `multiple` lets it appear more than once (default: at most one, so the
// editor refuses adding a second).
struct ChildDef {
	std::string tag;
	bool multiple{false};
};

struct TagDef {
	std::string name;
	std::string parent;   // optional: scopes this def to a parent tag (tag names repeat across contexts)
	std::string desc;
	std::vector<AttrDef> attrs;
	std::vector<ChildDef> children;   // allowed child tags (+ cardinality)
	[[nodiscard]] const AttrDef *FindAttr(const std::string &attr) const;
	[[nodiscard]] const ChildDef *FindChild(const std::string &tag) const;
};

class Scheme {
 public:
	[[nodiscard]] bool Empty() const { return tags_.empty() && prohibited_.empty(); }
	[[nodiscard]] const TagDef *FindTag(const std::string &tag) const;
	// Context-aware lookup: prefers a def scoped to `parent`, else the global def.
	[[nodiscard]] const TagDef *FindTag(const std::string &tag, const std::string &parent) const;
	[[nodiscard]] bool IsProhibited(const std::string &element_id) const;
	[[nodiscard]] const std::map<std::string, TagDef> &Tags() const { return tags_; }

	void AddTag(TagDef tag);
	void AddProhibited(const std::string &element_id) { prohibited_.insert(element_id); }

 private:
	std::map<std::string, TagDef> tags_;
	std::set<std::string> prohibited_;
};

// Load a .scheme XML file. An absent/unreadable file yields an empty Scheme (the editor still works,
// untyped). A malformed scheme logs and yields whatever parsed.
[[nodiscard]] Scheme LoadScheme(const std::filesystem::path &file);

// The scheme path for a data file: same directory + same stem + ".scheme".
[[nodiscard]] std::filesystem::path SchemePathFor(const std::filesystem::path &data_file);

} // namespace vedun

#endif // BYLINS_SRC_ENGINE_OLC_VEDUN_SCHEME_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
