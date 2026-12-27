/**
 \file vedun_help.cpp - a part of the Bylins engine.
 \brief Vedun editor: descriptions of the values in its pick-lists.
*/

#include "vedun_help.h"

#include "engine/db/global_objects.h"
#include "engine/olc/vedun/enum_registry.h"

#include <fmt/format.h>

#include <algorithm>
#include <set>

namespace vedun {

void HelpTexts::Load(parser_wrapper::DataNode root) {
	lists_.clear();
	for (auto &list_node : root.Children("list")) {
		const std::string list_id = list_node.GetValue("id");
		if (list_id.empty()) {
			continue;
		}
		auto &list = lists_[list_id];
		list.desc = list_node.GetValue("val");
		for (auto &item : list_node.Children("item")) {
			const std::string id = item.GetValue("id");
			const std::string text = item.GetValue("val");
			if (!id.empty() && !text.empty()) {
				list.items[id] = text;
			}
		}
	}
	schemes_.clear();
	for (auto &scheme_node : root.Children("scheme")) {
		auto &tags = schemes_[scheme_node.GetValue("id")];
		for (auto &tag_node : scheme_node.Children("tag")) {
			auto &tag = tags[{tag_node.GetValue("id"), tag_node.GetValue("parent")}];
			tag.desc = tag_node.GetValue("val");
			for (auto &attr : tag_node.Children("attr")) {
				const std::string text = attr.GetValue("val");
				if (!text.empty()) {
					tag.attrs[attr.GetValue("id")] = text;
				}
			}
		}
	}
}

std::vector<const HelpTexts::Tag *> HelpTexts::TagChain(const std::string &scheme, const std::string &tag,
														const std::string &parent) const {
	std::vector<const Tag *> chain;
	for (const std::string &section : {scheme, std::string("*")}) {
		const auto tags = schemes_.find(section);
		if (tags == schemes_.end()) {
			continue;
		}
		for (const std::string &scope : {parent, std::string()}) {
			if (const auto it = tags->second.find({tag, scope}); it != tags->second.end()) {
				chain.push_back(&it->second);
			}
			if (scope.empty()) {
				break;   // parent was "" already: don't look it up twice
			}
		}
	}
	return chain;
}

const std::string *HelpTexts::TagText(const std::string &scheme, const std::string &tag,
									  const std::string &parent) const {
	for (const Tag *t : TagChain(scheme, tag, parent)) {
		if (!t->desc.empty()) {
			return &t->desc;
		}
	}
	return nullptr;
}

const std::string *HelpTexts::AttrText(const std::string &scheme, const std::string &tag,
									   const std::string &parent, const std::string &attr) const {
	for (const Tag *t : TagChain(scheme, tag, parent)) {
		if (const auto it = t->attrs.find(attr); it != t->attrs.end()) {
			return &it->second;
		}
	}
	return nullptr;
}

const std::string *HelpTexts::Find(const std::string &list, const std::string &member) const {
	const auto it = lists_.find(list);
	if (it == lists_.end()) {
		return nullptr;
	}
	const auto item = it->second.items.find(member);
	return item == it->second.items.end() ? nullptr : &item->second;
}

const std::string *HelpTexts::ListDesc(const std::string &list) const {
	const auto it = lists_.find(list);
	return (it == lists_.end() || it->second.desc.empty()) ? nullptr : &it->second.desc;
}

HelpTexts &Help() {
	static HelpTexts help;
	return help;
}

SchemeSet EditorSchemes() {
	SchemeSet out;
	for (const auto &entry : MUD::CfgManager().EditableEntries()) {
		Scheme scheme = LoadScheme(SchemePathFor(entry.file));
		if (!scheme.Empty()) {
			out[entry.file.stem().string()].push_back(std::move(scheme));
		}
	}
	return out;
}

namespace {

// The tag defs a <tag id parent> entry of section `section` may describe. In a scheme's own section
// the parent must match the def's scope exactly; in "*" any def of that name in any scheme counts
// (and the parent, when given, must be its scope).
std::vector<const TagDef *> DefsFor(const SchemeSet &schemes, const std::string &section,
									const std::string &tag, const std::string &parent) {
	std::vector<const TagDef *> defs;
	for (const auto &[stem, list] : schemes) {
		if (section != "*" && section != stem) {
			continue;
		}
		for (const auto &scheme : list) {
			for (const auto &[key, def] : scheme.Tags()) {
				(void) key;
				if (def.name == tag && (def.parent == parent || (section == "*" && parent.empty()))) {
					defs.push_back(&def);
				}
			}
		}
	}
	return defs;
}

void CheckSchemeSection(parser_wrapper::DataNode section_node, const SchemeSet &schemes,
						std::vector<std::string> &problems) {
	const std::string section = section_node.GetValue("id");
	if (section != "*" && schemes.find(section) == schemes.end()) {
		problems.push_back(fmt::format("<scheme id=\"{}\">: the editor has no such scheme", section));
		return;
	}
	std::set<std::pair<std::string, std::string>> tags_seen;
	for (auto &tag_node : section_node.Children("tag")) {
		const std::string tag = tag_node.GetValue("id");
		const std::string parent = tag_node.GetValue("parent");
		const std::string where = parent.empty()
			? fmt::format("{}: <{}>", section, tag) : fmt::format("{}: <{}> in <{}>", section, tag, parent);
		const auto defs = DefsFor(schemes, section, tag, parent);
		if (defs.empty()) {
			problems.push_back(where + ": the scheme defines no such tag");
			continue;
		}
		if (!tags_seen.insert({tag, parent}).second) {
			problems.push_back(where + ": described twice");
		}
		std::set<std::string> attrs_seen;
		for (auto &attr_node : tag_node.Children("attr")) {
			const std::string attr = attr_node.GetValue("id");
			const bool defined = std::any_of(defs.begin(), defs.end(),
				[&attr](const TagDef *def) { return def->FindAttr(attr) != nullptr; });
			if (!defined) {
				problems.push_back(fmt::format("{}: attribute '{}' is not in the scheme", where, attr));
			} else if (!attrs_seen.insert(attr).second) {
				problems.push_back(fmt::format("{}: attribute '{}' is described twice", where, attr));
			}
			if (std::string(attr_node.GetValue("val")).empty()) {
				problems.push_back(fmt::format("{}: attribute '{}' has no text", where, attr));
			}
		}
	}
}

}  // namespace

std::vector<std::string> CheckHelp(parser_wrapper::DataNode root, const SchemeSet &schemes) {
	RegisterEditorEnums();
	const auto &reg = EnumRegistry::Instance();
	std::vector<std::string> problems;
	std::set<std::string> lists_seen;
	for (auto &list_node : root.Children("list")) {
		const std::string list_id = list_node.GetValue("id");
		if (!reg.Known(list_id)) {
			problems.push_back(fmt::format("<list id=\"{}\">: no such list in the editor", list_id));
			continue;
		}
		if (!lists_seen.insert(list_id).second) {
			problems.push_back(fmt::format("<list id=\"{}\">: the list appears twice", list_id));
		}
		std::set<std::string> items_seen;
		for (auto &item : list_node.Children("item")) {
			const std::string id = item.GetValue("id");
			if (!reg.ValueOf(list_id, id).has_value()) {
				problems.push_back(fmt::format("{}: '{}' is not a member of the list", list_id, id));
			} else if (!items_seen.insert(id).second) {
				problems.push_back(fmt::format("{}: '{}' is described twice", list_id, id));
			}
			if (std::string(item.GetValue("val")).empty()) {
				problems.push_back(fmt::format("{}: '{}' has no text", list_id, id));
			}
		}
	}
	std::set<std::string> sections_seen;
	for (auto &section_node : root.Children("scheme")) {
		if (!sections_seen.insert(section_node.GetValue("id")).second) {
			problems.push_back(fmt::format("<scheme id=\"{}\">: the section appears twice",
				section_node.GetValue("id")));
		}
		CheckSchemeSection(section_node, schemes, problems);
	}
	return problems;
}

void VedunHelpLoader::Load(parser_wrapper::DataNode data) {
	Help().Load(data);
}

void VedunHelpLoader::Reload(parser_wrapper::DataNode data) {
	Help().Load(data);
}

std::string VedunHelpLoader::EditableWhat() const {
	return "vedunhelp";
}

std::vector<cfg_manager::EditableElement> VedunHelpLoader::ListElements() const {
	std::vector<cfg_manager::EditableElement> out;
	for (const auto &[id, list] : Help().Lists()) {
		out.push_back({id, fmt::format("{} values described", list.items.size())});
	}
	for (const auto &[id, tags] : Help().Schemes()) {
		out.push_back({id, fmt::format("{} tags of {} described", tags.size(), id == "*" ? "every scheme" : id)});
	}
	return out;
}

cfg_manager::ValidationResult VedunHelpLoader::Validate(parser_wrapper::DataNode &doc) const {
	const auto problems = CheckHelp(doc, EditorSchemes());
	if (problems.empty()) {
		return {true, ""};
	}
	std::string error = problems.front();
	if (problems.size() > 1) {
		error += fmt::format(" (and {} more)", problems.size() - 1);
	}
	return {false, error};
}

std::string VedunHelpLoader::CanonicalElementId(const std::string &id) const {
	RegisterEditorEnums();
	if (EnumRegistry::Instance().Known(id)) {
		return id;
	}
	const auto schemes = EditorSchemes();
	return (id == "*" || schemes.find(id) != schemes.end()) ? id : "";
}

parser_wrapper::DataNode VedunHelpLoader::CreateElementNode(parser_wrapper::DataNode root,
															const std::string &id) const {
	RegisterEditorEnums();
	auto node = root.AddChild(EnumRegistry::Instance().Known(id) ? "list" : "scheme");
	node.SetValue("id", id);
	return node;
}

} // namespace vedun

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
