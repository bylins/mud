/**
 \file skill_cap.h - a part of the Bylins engine.
 \brief The skill cap parameters: the <skill_cap> block of cfg/skills.xml.
 \details The cap a character can train a skill to has two parts: the remort cap
		  (start + remort_increment * remorts) and its cut by level and wisdom (CalcSkillWisdomCap,
		  skills.cpp). Every free number of both lives here; the formulas stay in code. A missing
		  block or attribute keeps the default, which equals the values once hardcoded; a wrong value
		  keeps its default too and goes to the error log.
*/

#ifndef BYLINS_SRC_GAMEPLAY_SKILLS_SKILL_CAP_H_
#define BYLINS_SRC_GAMEPLAY_SKILLS_SKILL_CAP_H_

#include "utils/parser_wrapper.h"

#include <string>
#include <vector>

namespace skill_cap {

// How high the bonus for extra wisdom may lift the cap.
enum class EBonusLimit {
	kRemortCap,   // up to the remort cap, past the level share (the legacy behaviour)
	kLevelCap,    // no higher than the level share of the remort cap
};

struct SkillCapCfg {
	int start = 80;                 // remort cap at remort 0
	int remort_increment = 5;       // remort cap gain per remort
	int full_level = 30;            // the level share is cap * level / full_level
	// <wisdom>
	double penalty_percent = 5.0;            // cap lost per missing point of wisdom, percent
	double bonus_percent_per_level = 0.2;    // bonus per extra point of wisdom: min(max, this * level)
	double bonus_max_percent = 5.0;
	EBonusLimit bonus_limit = EBonusLimit::kRemortCap;
	// <legacy_requirement>: wisdom due under the legacy stat growth, base + step * (remorts / period)
	int legacy_base = 10;
	int legacy_step = 9;
	int legacy_period = 10;
};

// Parses the <skill_cap> child of `skills_root` (the <skills> node) over the defaults. Each failed
// check keeps that value's default and adds a line to `errors`.
SkillCapCfg Parse(const parser_wrapper::DataNode &skills_root, std::vector<std::string> &errors);

// Loads the parsed block as the live parameters and logs the errors. Called by SkillsLoader.
void Load(const parser_wrapper::DataNode &skills_root);

[[nodiscard]] const SkillCapCfg &Cfg();

// The remort cap: start + remort_increment * remort_count.
[[nodiscard]] int RemortCap(int remort_count);

// The level share of the remort cap without the wisdom part: RemortCap * level / full_level, the
// level taken no higher than full_level. Mob skills are trained to a share of it (mob_classes.xml).
[[nodiscard]] int LevelCap(int remort_count, int level);

} // namespace skill_cap

#endif // BYLINS_SRC_GAMEPLAY_SKILLS_SKILL_CAP_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
