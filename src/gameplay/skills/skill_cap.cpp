/**
 \file skill_cap.cpp - a part of the Bylins engine.
 \brief The skill cap parameters: the <skill_cap> block of cfg/skills.xml.
*/

#include "gameplay/skills/skill_cap.h"

#include "engine/structs/structs.h"   // kLvlImmortal
#include "gameplay/core/remort.h"     // kMaxRemort
#include "utils/logger.h"
#include "utils/utils_parse.h"

#include <fmt/format.h>

#include <algorithm>

namespace skill_cap {

namespace {

SkillCapCfg g_cfg;

int ReadInt(const parser_wrapper::DataNode &node, const char *key, int def, int min_val, int max_val,
			std::vector<std::string> &errors) {
	const char *raw = node.GetValue(key);
	if (!raw || !*raw) {
		return def;
	}
	int value;
	try {
		value = parse::ReadAsInt(raw);
	} catch (const std::exception &) {
		errors.push_back(fmt::format("<{} {}=\"{}\">: not a number", node.GetName(), key, raw));
		return def;
	}
	if (value < min_val || value > max_val) {
		errors.push_back(fmt::format("<{} {}=\"{}\">: must be {}..{}", node.GetName(), key, raw, min_val, max_val));
		return def;
	}
	return value;
}

double ReadDouble(const parser_wrapper::DataNode &node, const char *key, double def, double min_val,
				  double max_val, std::vector<std::string> &errors) {
	const char *raw = node.GetValue(key);
	if (!raw || !*raw) {
		return def;
	}
	double value;
	try {
		std::size_t used = 0;
		value = std::stod(raw, &used);
		if (raw[used] != '\0') {
			throw std::invalid_argument(raw);
		}
	} catch (const std::exception &) {
		errors.push_back(fmt::format("<{} {}=\"{}\">: not a number", node.GetName(), key, raw));
		return def;
	}
	if (value < min_val || value > max_val) {
		errors.push_back(fmt::format("<{} {}=\"{}\">: must be {}..{}", node.GetName(), key, raw, min_val, max_val));
		return def;
	}
	return value;
}

EBonusLimit ReadBonusLimit(const parser_wrapper::DataNode &node, EBonusLimit def,
						   std::vector<std::string> &errors) {
	const char *raw = node.GetValue("bonus_limit");
	if (!raw || !*raw) {
		return def;
	}
	const std::string value{raw};
	if (value == "kRemortCap") {
		return EBonusLimit::kRemortCap;
	}
	if (value == "kLevelCap") {
		return EBonusLimit::kLevelCap;
	}
	errors.push_back(fmt::format("<{} bonus_limit=\"{}\">: must be kRemortCap or kLevelCap", node.GetName(), raw));
	return def;
}

} // namespace

SkillCapCfg Parse(const parser_wrapper::DataNode &skills_root, std::vector<std::string> &errors) {
	SkillCapCfg cfg;
	auto cap = skills_root;
	if (!cap.GoToChild("skill_cap")) {
		return cfg;
	}
	cfg.start = ReadInt(cap, "start", cfg.start, 1, 1000, errors);
	cfg.remort_increment = ReadInt(cap, "remort_increment", cfg.remort_increment, 0, 100, errors);
	cfg.full_level = ReadInt(cap, "full_level", cfg.full_level, 1, kLvlImmortal - 1, errors);

	auto wisdom = cap;
	if (wisdom.GoToChild("wisdom")) {
		cfg.penalty_percent = ReadDouble(wisdom, "penalty_percent", cfg.penalty_percent, 0.0, 100.0, errors);
		cfg.bonus_percent_per_level =
			ReadDouble(wisdom, "bonus_percent_per_level", cfg.bonus_percent_per_level, 0.0, 100.0, errors);
		cfg.bonus_max_percent = ReadDouble(wisdom, "bonus_max_percent", cfg.bonus_max_percent, 0.0, 1000.0, errors);
		cfg.bonus_limit = ReadBonusLimit(wisdom, cfg.bonus_limit, errors);

		auto legacy = wisdom;
		if (legacy.GoToChild("legacy_requirement")) {
			cfg.legacy_base = ReadInt(legacy, "base", cfg.legacy_base, 0, 1000, errors);
			cfg.legacy_step = ReadInt(legacy, "step", cfg.legacy_step, 0, 1000, errors);
			cfg.legacy_period = ReadInt(legacy, "period", cfg.legacy_period, 1, kMaxRemort, errors);
		}
	}
	return cfg;
}

void Load(const parser_wrapper::DataNode &skills_root) {
	std::vector<std::string> errors;
	g_cfg = Parse(skills_root, errors);
	for (const auto &error : errors) {
		err_log("skills.xml: skill_cap: %s", error.c_str());
	}
}

const SkillCapCfg &Cfg() {
	return g_cfg;
}

int RemortCap(int remort_count) {
	return g_cfg.start + remort_count * g_cfg.remort_increment;
}

int LevelCap(int remort_count, int level) {
	return RemortCap(remort_count) * std::clamp(level, 0, g_cfg.full_level) / g_cfg.full_level;
}

} // namespace skill_cap

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
