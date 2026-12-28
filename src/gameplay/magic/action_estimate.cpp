/**
 \file action_estimate.cpp - a part of the Bylins engine.
 \brief What a spell's or an affect's actions would do, for a few typical casters.
*/

#include "action_estimate.h"

#include "engine/db/global_objects.h"
#include "gameplay/abilities/ability_resources.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/affects/affect_messages.h"
#include "gameplay/mechanics/saving.h"
#include "magic.h"
#include "magic_utils.h"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <functional>

namespace action_estimate {

namespace {

using talents_actions::Action;
using talents_actions::EAction;
using talents_actions::EActionBase;
using talents_actions::Roll;

constexpr std::size_t kLabelWidth = 34;
constexpr std::size_t kCellWidth = 20;

// One column of the table: what the formulas get for one caster.
struct Column {
	std::string label;
	double competence{0.0};
	int skill{0};
	int stat{0};
};

double Competence(const Roll &roll, const Caster &c) {
	return roll.CalcSkillCoeffForValue(c.skill) + roll.CalcBaseStatCoeffForValue(c.stat);
}

std::string Row(const std::string &label, const std::vector<std::string> &cells) {
	std::string out = fmt::format("  &c{:<{}}&n", label, kLabelWidth);
	for (const auto &cell : cells) {
		out += fmt::format("{:<{}}", cell, kCellWidth);
	}
	return out + "\r\n";
}

// "mean (low..high)" over the cast noise: `at` gets the realized deviation (RollResult::noise_dev,
// the roll's sigma times its z) for z = -spread, 0, +spread, z limited to the roll's truncation.
std::string Spread(const std::function<int(double)> &at, const Roll &roll, double spread) {
	const double z = std::min(spread, roll.GetNoiseTrunc());
	const double dev = roll.GetNoiseSigma() * z;
	const int mid = at(0.0);
	const int a = at(-dev);
	const int b = at(dev);
	const int lo = std::min(a, b);
	const int hi = std::max(a, b);
	return (lo == hi) ? std::to_string(mid) : fmt::format("{} ({}..{})", mid, lo, hi);
}

template<class F>
std::vector<std::string> Cells(const std::vector<Column> &cols, F &&cell) {
	std::vector<std::string> out;
	for (const auto &c : cols) {
		out.push_back(cell(c));
	}
	return out;
}

std::string Percent(int p) {
	return fmt::format("{}%", p);
}

// The columns of one action: the casters themselves, or -- for an action that starts from an
// earlier action's result -- the assumed inputs, each paired with a caster for skill-driven parts.
std::vector<Column> ActionColumns(const Action &action, bool entry, const std::vector<Column> &casters,
								  const Inputs &in) {
	const EActionBase base = action.GetBase();
	if (entry || base == EActionBase::kCompetence || casters.empty()) {
		return casters;
	}
	std::vector<Column> cols;
	const bool by_amount = base == EActionBase::kDamage || base == EActionBase::kPoints || base == EActionBase::kTag;
	const auto &values = by_amount ? in.chain_amounts : in.chain_affects;
	for (std::size_t i = 0; i < values.size(); ++i) {
		Column c = casters[std::min(i, casters.size() - 1)];
		if (by_amount) {
			c.label = fmt::format("in {}", values[i]);
			c.competence = values[i];
		} else {
			c.label = fmt::format("{} x {}", values[i], c.label);
			c.competence = values[i] * c.competence;
		}
		cols.push_back(c);
	}
	return cols;
}

void DamageRows(std::string &out, const Action &action, const Roll &roll, const std::vector<Column> &cols,
				const Inputs &in) {
	const auto &dmg = action.GetDmg();
	if (dmg.GetSource() == talents_actions::EDamageSource::kPoison) {
		out += Row("damage", Cells(cols, [](const Column &) { return std::string("victim's poison"); }));
		return;
	}
	out += Row(fmt::format("damage per hit (save {})", NAME_BY_ITEM<ESaving>(dmg.GetSaving())),
		Cells(cols, [&](const Column &c) {
			return Spread([&](double dev) { return DamageAmount(dmg, c.competence, dev); }, roll, in.spread);
		}));
	if (dmg.GetProb() < 100) {
		out += Row("damage fires", Cells(cols, [&](const Column &) { return Percent(dmg.GetProb()); }));
	}
	if (dmg.HasHits()) {
		out += Row("hits", Cells(cols, [&](const Column &c) {
			const int extra = MaxExtraHits(roll.GetBaseSkill(), c.skill, dmg.GetHitsSkillDivisor(), dmg.GetHitsMax());
			if (extra <= 0) {
				return std::string("1");
			}
			if (dmg.GetHitsProb() >= 100) {
				return std::to_string(1 + extra);
			}
			if (dmg.GetHitsProb() == 0) {
				return fmt::format("1..{}", 1 + extra);
			}
			return fmt::format("{} in {}%, else 1", 1 + extra, dmg.GetHitsProb());
		}));
	}
}

void AreaRows(std::string &out, const Action &action, const Roll &roll, const std::vector<Column> &cols) {
	const auto &area = action.GetArea();
	out += Row("targets", Cells(cols, [&](const Column &c) {
		if (area.max_targets <= 0) {
			return std::string("all");
		}
		const double stat_coeff = roll.CalcBaseStatCoeffForValue(c.stat);
		const int dice = area.DiceCount(c.skill);
		const int lo = area.TargetsForDice((dice > 0 && area.dice_size > 0) ? dice : 0, stat_coeff);
		const int hi = area.TargetsForDice(dice * std::max(0, area.dice_size), stat_coeff);
		return lo == hi ? std::to_string(lo) : fmt::format("{}..{}", lo, hi);
	}));
}

void PointsRows(std::string &out, const Action &action, const Roll &roll, const std::vector<Column> &cols,
				const Inputs &in) {
	const auto &points = action.GetPoints();
	auto amount_row = [&](std::string label, const talents_actions::Points::Amount &a) {
		if (!a.present) {
			return;
		}
		if (a.cap > 0) {
			label += fmt::format(" (<={}% max)", a.cap);
		}
		out += Row(label, Cells(cols, [&](const Column &c) {
			return Spread([&](double dev) { return PointsAmount(a, c.competence, dev); }, roll, in.spread);
		}));
	};
	amount_row(points.GetExtraPercent() > 0 ? fmt::format("heal (overheal +{}%)", points.GetExtraPercent())
											: std::string("heal"), points.GetHeal());
	amount_row("moves", points.GetMoves());
	amount_row("thirst", points.GetThirst());
	amount_row("hunger", points.GetFull());
	for (const auto &r : points.GetResources()) {
		amount_row(NAME_BY_ITEM<EResource>(r.id), r.amount);
	}
	if (points.GetHeal().present && points.GetHeal().npc_coeff != 0.0) {
		out += fmt::format("  (an NPC target gets x{:.2f} of the heal)\r\n", 1.0 + points.GetHeal().npc_coeff);
	}
	if (points.GetProb() < 100) {
		out += Row("points fire", Cells(cols, [&](const Column &) { return Percent(points.GetProb()); }));
	}
}

// The applies a cast imposes, as the affect stage picks them: an affect's own applies from
// affects.xml, else the spell's applies for that affect.
template<class ApplyT>
void ApplyRow(std::string &out, const std::string &label, const ApplyT &apply, const Roll &roll,
			  const std::vector<Column> &cols, const Inputs &in) {
	out += Row(label + (apply.random ? " (random pick)" : ""), Cells(cols, [&](const Column &c) {
		return Spread([&](double dev) {
			RollResult r;
			r.noise_dev = dev;
			return ComputeApplyModifier(apply, c.competence, r);
		}, roll, in.spread);
	}));
}

void AffectRows(std::string &out, const Action &action, const Roll &roll, const std::vector<Column> &cols,
				const Inputs &in) {
	const auto &talent = action.GetAffect();
	if (talent.GetProb() < 100) {
		out += Row("affect fires", Cells(cols, [&](const Column &) { return Percent(talent.GetProb()); }));
	}
	if (talent.GetRoomAffect() != room_affects::ERoomAffect::kUndefined) {
		out += "  room affect: its duration and strength follow the room-affect rules, not estimated\r\n";
		return;
	}
	ESkill duration_skill = talent.GetDurationSkill();
	if (duration_skill == ESkill::kUndefined) {
		duration_skill = roll.GetBaseSkill();
	}
	const bool raw = talent.GetBattleflags().get(EAffFlag::kAfBattledec);
	out += Row("duration", Cells(cols, [&](const Column &c) {
		const int d = CalcDurationForSkill(duration_skill, c.skill, talent.GetDurationBase(),
			talent.GetDurationSkillDivisor(), talent.GetDurationMin(), talent.GetDurationMax());
		return raw ? fmt::format("{} raw", d) : fmt::format("{} h", d);
	}));
	out += Row("stored potency", Cells(cols, [&](const Column &c) {
		return fmt::format("{:.1f}", c.competence * talent.GetPotencyWeight());
	}));
	std::vector<EAffect> ids;
	for (const auto &a : talent.GetApplies()) {
		if (a.id != EAffect::kUndefined && std::find(ids.begin(), ids.end(), a.id) == ids.end()) {
			ids.push_back(a.id);
		}
	}
	for (const EAffect id : ids) {
		const std::string name = NAME_BY_ITEM<EAffect>(id);
		const auto &own = affects::AffectApplies(id);
		bool any = false;
		if (!own.empty()) {
			for (const auto &ap : own) {
				ApplyRow(out, name + " " + NAME_BY_ITEM<EApply>(ap.location), ap, roll, cols, in);
				any = true;
			}
		} else {
			for (const auto &ap : talent.GetApplies()) {
				if (ap.id == id && ap.location != EApply::kNone) {
					ApplyRow(out, name + " " + NAME_BY_ITEM<EApply>(ap.location), ap, roll, cols, in);
					any = true;
				}
			}
		}
		if (!any) {
			out += fmt::format("  {}: a flag, no stat change\r\n", name);
		}
	}
}

void UnaffectRows(std::string &out, const Action &action, const std::vector<Column> &cols,
				  const std::vector<Column> &casters, const Inputs &in) {
	const auto &unaffect = action.GetUnaffect();
	std::string against;
	std::vector<double> potencies;
	for (const auto &c : casters) {
		against += (against.empty() ? "" : "|") + c.label;
		potencies.push_back(in.fallback_roll ? Competence(*in.fallback_roll, {c.stat, c.skill}) : c.competence);
	}
	out += Row(fmt::format("dispel vs {}", against), Cells(cols, [&](const Column &c) {
		std::string cell;
		for (const double p : potencies) {
			cell += (cell.empty() ? "" : "/") + std::to_string(DispelThreshold(c.competence, p, unaffect.GetDispelBonus()));
		}
		return cell + "%";
	}));
	if (unaffect.GetProb() < 100) {
		out += Row("dispel fires", Cells(cols, [&](const Column &) { return Percent(unaffect.GetProb()); }));
	}
}

void ActionRows(std::string &out, const Action &action, std::size_t index, const Roll &roll,
				const std::vector<Column> &casters, const Inputs &in) {
	std::string head = fmt::format("&WAction {}&n", index + 1);
	if (!action.GetId().empty()) {
		head += " " + action.GetId();
	}
	if (!action.GetChoices().empty()) {
		head += fmt::format(" (choice '{}')", action.GetChoices().front());
	}
	if (index > 0) {
		head += fmt::format(", target {}", talents_actions::ActionTargetName(action.GetTarget()));
	}
	const auto cols = ActionColumns(action, index == 0, casters, in);
	if (index > 0 && action.GetBase() != EActionBase::kCompetence) {
		head += fmt::format(", starts from {} (assumed)", talents_actions::ActionBaseName(action.GetBase()));
	}
	out += head + "\r\n";
	if (cols.size() != casters.size() || (index > 0 && action.GetBase() != EActionBase::kCompetence)) {
		out += Row("input", Cells(cols, [](const Column &c) { return c.label; }));
	}
	bool any = false;
	if (action.Contains(EAction::kDamage)) {
		DamageRows(out, action, roll, cols, in);
		any = true;
	}
	if (action.Contains(EAction::kArea)) {
		AreaRows(out, action, roll, cols);
		any = true;
	}
	if (action.Contains(EAction::kPoints)) {
		PointsRows(out, action, roll, cols, in);
		any = true;
	}
	if (action.Contains(EAction::kAffect)) {
		AffectRows(out, action, roll, cols, in);
		any = true;
	}
	if (action.Contains(EAction::kUnaffect)) {
		UnaffectRows(out, action, cols, casters, in);
		any = true;
	}
	std::vector<std::string> in_code;
	if (action.Contains(EAction::kSummon)) in_code.emplace_back("summon");
	if (action.Contains(EAction::kCreation)) in_code.emplace_back("item creation");
	if (action.Contains(EAction::kAlterObj)) in_code.emplace_back("item change");
	if (action.Contains(EAction::kResourceAbsorb)) in_code.emplace_back("resource absorb");
	if (!action.GetManualHandler().empty()) in_code.push_back("handler " + action.GetManualHandler());
	if (!in_code.empty()) {
		std::string list;
		for (const auto &s : in_code) {
			list += (list.empty() ? "" : ", ") + s;
		}
		out += fmt::format("  {}: done in code, not estimated\r\n", list);
		any = true;
	}
	if (!action.GetSideSpells().empty()) {
		std::string list;
		for (const auto id : action.GetSideSpells()) {
			list += (list.empty() ? "" : ", ") + NAME_BY_ITEM<ESpell>(id);
		}
		out += fmt::format("  casts {}: see that spell's estimate\r\n", list);
		any = true;
	}
	if (!any) {
		out += "  no amounts to estimate (wards, conditions, messages)\r\n";
	}
}

// The roll a spell element declares, or -- for an affect -- the roll of the spell of the same name,
// else the editor's default. `source` tells which one it is.
Roll ElementRoll(parser_wrapper::DataNode element, const Inputs &in, std::string &source) {
	if (auto node = element; node.GoToChild("potency_roll")) {
		source = "<potency_roll>";
		return Roll(node);
	}
	if (std::string(element.GetName()) == "spell") {
		source = "none (the spell has no <potency_roll>)";
		return Roll();
	}
	const std::string id = element.GetValue("id");
	try {
		const ESpell spell = ITEM_BY_NAME<ESpell>(id);
		source = "spell " + id;
		return MUD::Spell(spell).GetPotencyRoll();
	} catch (const std::exception &) {
	}
	source = "editor default (vedun_editor.xml)";
	return in.fallback_roll ? *in.fallback_roll : Roll();
}

}  // namespace

bool HasEstimate(parser_wrapper::DataNode element) {
	for (const char *child : {"talent_actions", "actions", "apply"}) {
		if (auto node = element; node.GoToChild(child)) {
			return true;
		}
	}
	return false;
}

std::string Estimate(parser_wrapper::DataNode element, const Inputs &in) {
	std::string out = fmt::format("&WEstimate of {}&n: before the target's saves, resistances and wards, and the "
		"caster's gear.\r\n", element.GetValue("id"));
	std::string source;
	Roll roll;
	try {
		roll = ElementRoll(element, in, source);
	} catch (const std::exception &e) {
		return out + fmt::format("&RThe potency roll does not load: {}.&n\r\n", e.what());
	}
	out += fmt::format("Potency roll: {}", source);
	if (roll.GetBaseSkill() != ESkill::kUndefined) {
		out += fmt::format(", skill {}", NAME_BY_ITEM<ESkill>(roll.GetBaseSkill()));
	}
	out += ".\r\n";
	std::vector<Column> casters;
	for (const auto &c : in.casters) {
		casters.push_back({fmt::format("{}/{}", c.stat, c.skill), Competence(roll, c), c.skill, c.stat});
	}
	out += Row("caster stat/skill", Cells(casters, [](const Column &c) { return c.label; }));
	out += Row("competence", Cells(casters, [](const Column &c) { return fmt::format("{:.1f}", c.competence); }));

	// An affect's own stat applies (affects.xml <apply>), as the impose path reads them.
	bool first_apply = true;
	for (auto &node : element.Children("apply")) {
		if (first_apply) {
			out += "&WApplies&n\r\n";
			first_apply = false;
		}
		try {
			const auto apply = affects::ParseAffectApply(node);
			ApplyRow(out, NAME_BY_ITEM<EApply>(apply.location), apply, roll, casters, in);
		} catch (const std::exception &e) {
			out += fmt::format("  &R<apply> does not load: {}&n\r\n", e.what());
		}
	}

	for (const char *list_tag : {"talent_actions", "actions"}) {
		auto node = element;
		if (!node.GoToChild(list_tag)) {
			continue;
		}
		talents_actions::Actions actions;
		if (const std::string error = actions.TryBuild(node); !error.empty()) {
			out += fmt::format("&RThe actions do not load ({}): the game drops every action of this element.&n\r\n",
				error);
			continue;
		}
		const auto &list = actions.list();
		for (std::size_t i = 0; i < list.size(); ++i) {
			ActionRows(out, list[i], i, roll, casters, in);
		}
	}
	out += "h = game hours: on a player 1 h is 1 minute out of combat (1 combat round if the affect has "
		"kAfBattledec); raw = not converted from hours (battleflag kAfBattledec on the spell): on a player "
		"it ends in one combat round, or 2 s per point out of combat.\r\n";
	return out;
}

} // namespace action_estimate

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
