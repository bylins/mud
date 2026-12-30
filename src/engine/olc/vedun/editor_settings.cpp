/**
 \file editor_settings.cpp - a part of the Bylins engine.
 \brief Vedun editor settings: cfg/vedun_editor.xml.
*/

#include "editor_settings.h"

#include "utils/logger.h"
#include "utils/utils_parse.h"
#include "utils/utils_string.h"

#include <fmt/format.h>

namespace vedun {

namespace {

EditorSettings &MutableSettings() {
	static EditorSettings settings;
	return settings;
}

// "200|500|1000" -> {200, 500, 1000}; an unreadable or non-positive number empties the result.
std::vector<int> ReadNumbers(const std::string &text) {
	std::vector<int> out;
	for (const auto &token : utils::Split(text, '|')) {
		try {
			const int v = parse::ReadAsInt(token.c_str());
			if (v <= 0) {
				return {};
			}
			out.push_back(v);
		} catch (const std::exception &) {
			return {};
		}
	}
	return out;
}

void ReadNumbersInto(parser_wrapper::DataNode node, const char *key, std::vector<int> &into) {
	const std::string text = parse::AttrStr(node, key);
	if (text.empty()) {
		return;
	}
	auto numbers = ReadNumbers(text);
	if (numbers.empty()) {
		err_log("vedun_editor.xml: <%s %s=\"%s\"> is not a '|'-separated list of positive numbers, ignored.",
			node.GetName(), key, text.c_str());
		return;
	}
	into = std::move(numbers);
}

EditorSettings Parse(parser_wrapper::DataNode root) {
	EditorSettings s;
	if (auto lists = root; lists.GoToChild("lists")) {
		s.inline_enum_limit = static_cast<std::size_t>(std::max(1, parse::AttrInt(lists, "inline_limit", 100)));
	}
	auto est = root;
	if (!est.GoToChild("estimate")) {
		return s;
	}
	if (const std::string spread = parse::AttrStr(est, "spread"); !spread.empty()) {
		try {
			s.spread = std::max(0.0, parse::ReadAsDouble(spread.c_str()));
		} catch (const std::exception &) {
			err_log("vedun_editor.xml: <estimate spread=\"%s\"> is not a number, ignored.", spread.c_str());
		}
	}
	std::vector<EstimateProfile> profiles;
	for (auto &p : est.Children("profile")) {
		profiles.push_back({std::max(0, parse::AttrInt(p, "stat")), std::max(0, parse::AttrInt(p, "skill"))});
	}
	if (!profiles.empty()) {
		s.profiles = std::move(profiles);
	}
	if (auto chain = est; chain.GoToChild("chain")) {
		ReadNumbersInto(chain, "amounts", s.chain_amounts);
		ReadNumbersInto(chain, "affects", s.chain_affects);
	}
	if (auto roll = est; roll.GoToChild("affect_roll")) {
		try {
			s.affect_roll = talents_actions::Roll(roll);
		} catch (const std::exception &e) {
			err_log("vedun_editor.xml: <affect_roll> is broken (%s), ignored.", e.what());
		}
	}
	return s;
}

}  // namespace

std::string EstimateProfile::Name() const {
	return fmt::format("{}/{}", stat, skill);
}

const EditorSettings &Settings() {
	return MutableSettings();
}

void EditorSettingsLoader::Load(parser_wrapper::DataNode data) {
	MutableSettings() = Parse(data);
}

void EditorSettingsLoader::Reload(parser_wrapper::DataNode data) {
	MutableSettings() = Parse(data);
}

} // namespace vedun

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
