/**
 \file vedun_help.h - a part of the Bylins engine.
 \brief Vedun editor: descriptions of the values in its pick-lists.
 \details The editor offers lists of engine tokens (kAfBattledec, kTarFightVict, kIgnoreArmor...)
          whose names say little to a builder. cfg/messages/ru/vedun_help.xml explains them:

            <vedun_help>
              <list id="EAffFlag" val="What the list is for (optional)">
                <item id="kAfBattledec" val="What the token does"/>
              </list>
            </vedun_help>

          A list id is a list name from the editor's EnumRegistry, an item id is one of its members.
          The texts describe what the engine does with a token, so they must change together with
          that code (see CLAUDE.md). Another language gets its own copy of the file under its
          messages/<lang> directory.
*/

#ifndef BYLINS_SRC_ENGINE_OLC_VEDUN_VEDUN_HELP_H_
#define BYLINS_SRC_ENGINE_OLC_VEDUN_VEDUN_HELP_H_

#include "engine/boot/cfg_manager.h"
#include "utils/parser_wrapper.h"

#include <map>
#include <string>
#include <vector>

namespace vedun {

class HelpTexts {
 public:
	struct List {
		std::string desc;                          // what the list is for; may be empty
		std::map<std::string, std::string> items;  // member -> description
	};

	// Replace the contents with what `root` (<vedun_help>) holds.
	void Load(parser_wrapper::DataNode root);
	// The description of `member` of list `list`, or nullptr.
	[[nodiscard]] const std::string *Find(const std::string &list, const std::string &member) const;
	// The description of list `list` itself, or nullptr when it has none.
	[[nodiscard]] const std::string *ListDesc(const std::string &list) const;
	[[nodiscard]] const std::map<std::string, List> &Lists() const { return lists_; }

 private:
	std::map<std::string, List> lists_;
};

// The texts the editor shows.
HelpTexts &Help();

// Problems of a <vedun_help> document against the registered lists: an unknown list, an item that is
// not a member of its list, an empty text, a repeated id. Empty = consistent.
[[nodiscard]] std::vector<std::string> CheckHelp(parser_wrapper::DataNode root);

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
