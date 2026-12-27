/**
 \file vedun_help.cpp - a part of the Bylins engine.
 \brief Vedun editor: descriptions of the values in its pick-lists.
*/

#include "vedun_help.h"

#include "engine/olc/vedun/enum_registry.h"

#include <fmt/format.h>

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

std::vector<std::string> CheckHelp(parser_wrapper::DataNode root) {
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
	return out;
}

cfg_manager::ValidationResult VedunHelpLoader::Validate(parser_wrapper::DataNode &doc) const {
	const auto problems = CheckHelp(doc);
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
	return EnumRegistry::Instance().Known(id) ? id : "";
}

parser_wrapper::DataNode VedunHelpLoader::CreateElementNode(parser_wrapper::DataNode root,
															const std::string &id) const {
	auto node = root.AddChild("list");
	node.SetValue("id", id);
	return node;
}

} // namespace vedun

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
