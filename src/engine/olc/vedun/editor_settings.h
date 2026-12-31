/**
 \file editor_settings.h - a part of the Bylins engine.
 \brief Vedun editor settings: cfg/vedun_editor.xml.
 \details Everything about how the editor behaves that a builder may want to tune without a rebuild:
          how long a value list may be before it stops being shown inline, and the inputs of the
          action estimate (the caster profiles, the assumed inputs of chained actions, the roll of
          affects that have no spell of their own). A missing or broken file leaves the defaults.
*/

#ifndef BYLINS_SRC_ENGINE_OLC_VEDUN_EDITOR_SETTINGS_H_
#define BYLINS_SRC_ENGINE_OLC_VEDUN_EDITOR_SETTINGS_H_

#include "engine/boot/cfg_manager.h"
#include "gameplay/abilities/talents_actions.h"

#include <cstddef>
#include <string>
#include <vector>

namespace vedun {

// One caster the estimate is computed for.
struct EstimateProfile {
	int stat{0};    // the spell's key stat
	int skill{0};   // the spell's key skill
	[[nodiscard]] std::string Name() const;   // "25/80"
};

struct EditorSettings {
	// A value list longer than this is not shown inline at a prompt (only "?" pages it).
	std::size_t inline_enum_limit{100};
	std::vector<EstimateProfile> profiles{{25, 80}, {50, 200}, {75, 400}};
	// The noise shown as the typical range: mean -/+ spread standard deviations.
	double spread{1.0};
	// Inputs assumed for an action whose formula starts from an earlier action's result:
	// base="damage"/"points"/"tag" -- these amounts; base="affects"/"dispelled" -- this many affects,
	// each as strong as one cast by the column's profile.
	std::vector<int> chain_amounts{200, 500, 1000};
	std::vector<int> chain_affects{1, 3, 5};
	// The potency roll of an affect that has no spell of the same name (its strength comes from
	// whatever imposes it). Zero weights until the file sets them.
	talents_actions::Roll affect_roll;
};

const EditorSettings &Settings();

class EditorSettingsLoader : public cfg_manager::ICfgLoader {
 public:
	void Load(parser_wrapper::DataNode data) final;
	void Reload(parser_wrapper::DataNode data) final;
};

} // namespace vedun

#endif // BYLINS_SRC_ENGINE_OLC_VEDUN_EDITOR_SETTINGS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
