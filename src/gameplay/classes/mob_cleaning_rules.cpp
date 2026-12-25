#include "gameplay/classes/mob_cleaning_rules.h"

#include "engine/entities/char_data.h"
#include "gameplay/mechanics/dungeons.h"
#include "utils/logger.h"
#include "utils/utils_parse.h"
#include "utils/utils_string.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace mob_classes {

namespace {

CleaningRules g_cleaning_rules;

// Читает список "kA|kB" в out. Неизвестное имя -- false: правило с опечаткой в условии иначе
// срабатывало бы без условия, а с опечаткой в действии -- молча ничего не делало бы.
template<typename T>
bool ParseList(const parser_wrapper::DataNode &rule, const char *attr, std::vector<T> &out,
			   std::vector<std::string> &problems) {
	const std::string value = parse::AttrStr(rule, attr);
	if (value.empty()) {
		return true;
	}
	for (const auto &name : utils::Split(value, '|')) {
		try {
			out.push_back(parse::ReadAsConstant<T>(name.c_str()));
		} catch (const std::exception &) {
			problems.push_back("cleaning rule: unknown name '" + name + "' in " + attr + ", rule skipped.");
			return false;
		}
	}
	return true;
}

bool ParseRule(const parser_wrapper::DataNode &node, CleaningRule &rule, std::vector<std::string> &problems) {
	if (!ParseList(node, "if_skill", rule.if_skills, problems)
		|| !ParseList(node, "if_spell", rule.if_spells, problems)
		|| !ParseList(node, "remove_skills", rule.remove_skills, problems)
		|| !ParseList(node, "remove_spells", rule.remove_spells, problems)
		|| !ParseList(node, "cap_skills", rule.cap_skills, problems)) {
		return false;
	}
	if (!rule.cap_skills.empty()) {
		rule.cap_value = parse::AttrInt(node, "val", -1);
		if (rule.cap_value < 0) {
			problems.emplace_back("cleaning rule: cap_skills without a valid val, rule skipped.");
			return false;
		}
	}
	if (rule.remove_skills.empty() && rule.remove_spells.empty() && rule.cap_skills.empty()) {
		problems.emplace_back("cleaning rule without remove_skills, remove_spells or cap_skills, rule skipped.");
		return false;
	}
	return true;
}

std::vector<CleaningRule> ParseSection(parser_wrapper::DataNode section, std::vector<std::string> &problems) {
	std::vector<CleaningRule> rules;
	for (auto &node : section.Children("rule")) {
		CleaningRule rule;
		if (ParseRule(node, rule, problems)) {
			rules.push_back(std::move(rule));
		}
	}
	return rules;
}

bool HasAnySkill(const CharData *ch, const std::vector<ESkill> &skills) {
	return std::any_of(skills.begin(), skills.end(),
					   [ch](ESkill id) { return GetTrainedSkill(ch, id) > 0; });
}

bool HasAnySpell(CharData *ch, const std::vector<ESpell> &spells) {
	return std::any_of(spells.begin(), spells.end(),
					   [ch](ESpell id) { return GET_SPELL_MEM(ch, id) > 0; });
}

bool Matches(CharData *ch, const CleaningRule &rule) {
	return (rule.if_skills.empty() || HasAnySkill(ch, rule.if_skills))
		&& (rule.if_spells.empty() || HasAnySpell(ch, rule.if_spells));
}

void Apply(CharData *ch, const std::vector<CleaningRule> &rules) {
	for (const auto &rule : rules) {
		if (!Matches(ch, rule)) {
			continue;
		}
		for (const auto id : rule.remove_skills) {
			SetSkill(ch, id, 0);
		}
		for (const auto id : rule.remove_spells) {
			SET_SPELL_MEM(ch, id, 0);
		}
		for (const auto id : rule.cap_skills) {
			if (GetTrainedSkill(ch, id) > rule.cap_value) {
				SetSkill(ch, id, rule.cap_value);
			}
		}
	}
}

} // namespace

CleaningRules ParseCleaningRules(parser_wrapper::DataNode data, std::vector<std::string> &problems) {
	CleaningRules rules;
	if (data.GoToChild("cleaning_rules")) {
		for (auto &section : data.Children()) {
			const char *name = section.GetName();
			if (std::strcmp(name, "everywhere") == 0) {
				rules.everywhere = ParseSection(section, problems);
			} else if (std::strcmp(name, "dungeon") == 0) {
				rules.dungeon = ParseSection(section, problems);
			} else if (std::strcmp(name, "regular_zone") == 0) {
				rules.regular_zone = ParseSection(section, problems);
			} else {
				problems.push_back(std::string("unknown section <") + name + "> in <cleaning_rules>, skipped.");
			}
		}
	}
	return rules;
}

void SetCleaningRules(CleaningRules rules) {
	g_cleaning_rules = std::move(rules);
}

const CleaningRules &GetCleaningRules() {
	return g_cleaning_rules;
}

void ApplyCleaningRules(CharData *ch, ZoneVnum zone_vnum) {
	Apply(ch, g_cleaning_rules.everywhere);
	if (zone_vnum >= dungeons::kZoneStartDungeons) {
		Apply(ch, g_cleaning_rules.dungeon);
	} else {
		Apply(ch, g_cleaning_rules.regular_zone);
	}
}

} // namespace mob_classes

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
