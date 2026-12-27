/**
 \file vedun_help.h - a part of the Bylins engine.
 \brief Vedun editor: descriptions of the values in its pick-lists.
 \details The editor offers lists of engine tokens (kAfBattledec, kTarFightVict, kIgnoreArmor...)
          whose names say little to a builder. cfg/messages/ru/vedun_help.xml explains them:

            <vedun_help>
              <list id="EAffFlag" val="What the list is for (optional)">
                <item id="kAfBattledec" val="What the token does"/>
              </list>
              <scheme id="spells">
                <tag id="action" val="What the tag is for">
                  <attr id="target" val="What the attribute does"/>
                </tag>
                <tag id="element" parent="retaliation" val="..."/>
              </scheme>
            </vedun_help>

          A list id is a list name from the editor's EnumRegistry, an item id is one of its members.
          A scheme id is the stem of a .scheme file (= of the data file it describes), or "*" for
          texts shared by every scheme; a <tag> names a tag def of that scheme (with its parent when
          the def is scoped to one) and its <attr>s the def's attributes.
          The texts describe what the engine does, so they must change together with that code (see
          CLAUDE.md). Another language gets its own copy of the file under its messages/<lang>
          directory.
*/

#ifndef BYLINS_SRC_ENGINE_OLC_VEDUN_VEDUN_HELP_H_
#define BYLINS_SRC_ENGINE_OLC_VEDUN_VEDUN_HELP_H_

#include "engine/boot/cfg_manager.h"
#include "engine/olc/vedun/scheme.h"
#include "utils/parser_wrapper.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace vedun {

class HelpTexts {
 public:
	struct List {
		std::string desc;                          // what the list is for; may be empty
		std::map<std::string, std::string> items;  // member -> description
	};

	struct Tag {
		std::string desc;                          // what the tag is for; may be empty
		std::map<std::string, std::string> attrs;  // attribute -> description
	};
	using TagKey = std::pair<std::string, std::string>;   // (tag, parent); parent "" = any parent

	// Replace the contents with what `root` (<vedun_help>) holds.
	void Load(parser_wrapper::DataNode root);
	// The description of `member` of list `list`, or nullptr.
	[[nodiscard]] const std::string *Find(const std::string &list, const std::string &member) const;
	// The description of list `list` itself, or nullptr when it has none.
	[[nodiscard]] const std::string *ListDesc(const std::string &list) const;
	[[nodiscard]] const std::map<std::string, List> &Lists() const { return lists_; }
	[[nodiscard]] const std::map<std::string, std::map<TagKey, Tag>> &Schemes() const { return schemes_; }
	// What tag `tag` under `parent` is for in scheme `scheme`, or nullptr. Looks for a text scoped to
	// that parent, then an unscoped one, first in the scheme's own section and then in "*".
	[[nodiscard]] const std::string *TagText(const std::string &scheme, const std::string &tag,
											 const std::string &parent) const;
	// What attribute `attr` of that tag does, or nullptr; same search order.
	[[nodiscard]] const std::string *AttrText(const std::string &scheme, const std::string &tag,
											  const std::string &parent, const std::string &attr) const;

 private:
	[[nodiscard]] std::vector<const Tag *> TagChain(const std::string &scheme, const std::string &tag,
													const std::string &parent) const;

	std::map<std::string, List> lists_;
	std::map<std::string, std::map<TagKey, Tag>> schemes_;   // scheme stem ("*" = any) -> tags
};

// The texts the editor shows.
HelpTexts &Help();

// The schemes the texts may describe: scheme stem -> the schemes with that stem (one file can have a
// copy in lib/cfg and in lib.template).
using SchemeSet = std::map<std::string, std::vector<Scheme>>;

// The schemes of everything the editor can open.
[[nodiscard]] SchemeSet EditorSchemes();

// Problems of a <vedun_help> document: an unknown list or scheme, an item that is not a member of its
// list, a tag or attribute the scheme does not define, an empty text, a repeated id.
// Empty = consistent.
[[nodiscard]] std::vector<std::string> CheckHelp(parser_wrapper::DataNode root, const SchemeSet &schemes);

// Loads cfg/messages/ru/vedun_help.xml; editable as `vedun vedunhelp`, one element per list.
class VedunHelpLoader : virtual public cfg_manager::IEditableCfgLoader {
 public:
	void Load(parser_wrapper::DataNode data) final;
	void Reload(parser_wrapper::DataNode data) final;
	[[nodiscard]] std::string EditableWhat() const final;
	[[nodiscard]] std::vector<cfg_manager::EditableElement> ListElements() const final;
	[[nodiscard]] cfg_manager::ValidationResult Validate(parser_wrapper::DataNode &doc) const final;
	[[nodiscard]] std::string CanonicalElementId(const std::string &id) const final;
	[[nodiscard]] parser_wrapper::DataNode CreateElementNode(parser_wrapper::DataNode root,
															 const std::string &id) const final;
};

} // namespace vedun

#endif // BYLINS_SRC_ENGINE_OLC_VEDUN_VEDUN_HELP_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
