//
// Created by Sventovit on 07.09.2024.
//

#include "do_affects.h"
#include "gameplay/core/constants.h"
#include "gameplay/mechanics/sight.h"
#include <fmt/format.h>
#include "engine/entities/char_data.h"
#include "gameplay/affects/affect_messages.h"
#include "administration/privilege.h"
#include "utils/grammar/declensions.h"
#include "engine/db/global_objects.h"
#include "gameplay/mechanics/weather.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/affects/affect_data.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

std::array<EAffect, 3> hiding = {EAffect::kSneak, EAffect::kHide, EAffect::kDisguise};

namespace {

// issue.affects-squash: a permanent (duration -1) or pulse-decayed affect is bucketed into a
// remaining-time label. Factored out so the squashed (mortal) and full (immortal / "аффекты все")
// renderers agree on the arithmetic.
int AffectDisplayMod(const Affect<EApply>::shared_ptr &aff) {
	// У одного аффекта могут быть и другие флаги. Постоянный срок оставляем без пересчёта.
	if (aff->duration >= 0 && aff->battleflag.get(kAfPulsedec)) {
		return aff->duration / 51;
	}
	return aff->duration;
}

// Ноль означает «менее часа». До следующего видимого часа точный остаток не показываем.
int VisibleHours(int mod)
{
	if (mod < 0)
	{
		return -1;
	}
	const int hours = static_cast<int>((static_cast<long long>(mod) + 1) / kSecsPerMudHour);
	return hours > 0 ? hours + 1 : 0;
}

std::string FormatAffectDuration(int hours)
{
	if (hours < 0)
	{
		return "(постоянно)";
	}
	if (hours > 0)
	{
		return fmt::format("({} {})", hours, grammar::GetDeclensionInNumber(hours, grammar::EWhat::kHour));
	}
	return "(менее часа)";
}

// У некоторых аффектов в modifier хранятся флаги или служебные числа.
const std::map<EApply, std::string> kVisibleStats = {
	{EApply::kStr, "STR"}, {EApply::kDex, "DEX"}, {EApply::kInt, "INT"},
	{EApply::kWis, "WIS"}, {EApply::kCon, "CON"}, {EApply::kCha, "CHA"},
	{EApply::kHp, "MAX_HIT"}, {EApply::kMove, "MAX_MOVE"}, {EApply::kManaRegen, "MANA_REGEN"},
	{EApply::kHpRegen, "HIT_REGEN"}, {EApply::kMoveRegen, "MOVE_REGEN"},
	{EApply::kAc, "AC"}, {EApply::kArmour, "ARMOUR"}, {EApply::kHitroll, "HITROLL"},
	{EApply::kDamroll, "DAMROLL"}, {EApply::kCastSuccess, "CAST_SUCCESS"},
	{EApply::kLuck, "LUCK"}, {EApply::kInitiative, "INITIATIVE"}, {EApply::kAbsorbe, "ABSORB"},
	{EApply::kSavingWill, "SAVE_WILL"}, {EApply::kSavingCritical, "SAVE_CRITICAL"},
	{EApply::kSavingStability, "SAVE_STABILITY"}, {EApply::kSavingReflex, "SAVE_REFLEX"},
	{EApply::kResistFire, "RESIST_FIRE"}, {EApply::kResistAir, "RESIST_AIR"},
	{EApply::kResistWater, "RESIST_WATER"}, {EApply::kResistEarth, "RESIST_EARTH"},
	{EApply::kResistDark, "RESIST_DARK"}, {EApply::kResistVitality, "RESIST_VITALITY"},
	{EApply::kResistMind, "RESIST_MIND"}, {EApply::kResistImmunity, "RESIST_IMMUNITY"},
	{EApply::kMagicResist, "MAGIC_RESIST"}, {EApply::kAffectResist, "AFFECT_RESIST"},
	{EApply::kPhysicResist, "PHYSICAL_RESIST"}, {EApply::kHealEfficiency, "HEAL_EFFICIENCY"},
	{EApply::kPhysicDamagePercent, "PHYSICAL_DAMAGE_PERCENT"},
	{EApply::kMagicDamagePercent, "MAGIC_DAMAGE_PERCENT"}, {EApply::kExpPercent, "EXP_PERCENT"}
};

// issue.affects-squash: one displayed row, aggregating every affect that renders under the same name.
struct SquashRow {
	std::string name;      // affect short-desc (identity as the player sees it)
	int count = 0;         // number of sources (stack-equivalents) collapsed into this row
	int best_mod = 0;      // longest remaining time among timed sources
	bool has_timed = false;
	bool permanent = false;
};

// У аффекта с вещи caster_id принадлежит вещи. Такой же номер может быть у игрока.
void DescribeAffectSource(CharData* ch, const Affect<EApply>& affect, VisibleAffect& row)
{
	if (affect.caster_id == 0)
	{
		return;
	}
	if (!affect.battleflag.get(kAfFromEquipment))
	{
		if (affect.caster_id == ch->get_uid())
		{
			row.source = "вы";
		}
		return;
	}

	for (int slot = EEquipPos::kFirstEquipPos; slot < EEquipPos::kNumEquipPos; ++slot)
	{
		const auto* item = GET_EQ(ch, slot);
		if (!item || item->get_uid() != affect.caster_id || !sight::CanSeeObj(ch, item))
		{
			continue;
		}
		if (affect.battleflag.get(kAfFromSet))
		{
			row.source = "комплект";
			return;
		}
		row.source = item->get_short_description();
		row.slot = where[slot];
		utils::Trim(row.slot);
		return;
	}
}

}  // namespace

VisibleAffect DescribeAffect(CharData* ch, const Affect<EApply>::shared_ptr& affect)
{
	VisibleAffect row;
	row.name = affects::AffectMsg(affect->affect_type, affects::EAffectMsgType::kShortDesc);
	row.hours = VisibleHours(AffectDisplayMod(affect));
	row.stacks = std::max(1, affect->stacks);
	if (affect->affect_type == EAffect::kUndefined)
	{
		return row;
	}
	const auto stat = kVisibleStats.find(affect->location);
	if (stat != kVisibleStats.end() && affect->modifier != 0)
	{
		row.stat = stat->second;
		row.delta = affect->modifier;
	}
	DescribeAffectSource(ch, *affect, row);
	return row;
}

void do_affects(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {

	if (*argument && utils::IsAbbr(argument, "краткий")) {
		if (!ch->get_master()) {
			group::print_one_line(ch, ch, true, 0);
		} else {
			group::print_one_line(ch, ch, false, 0);
		}
		return;
	}

	// issue.affects-squash: "аффекты все" forces the full, un-collapsed per-source list. Mortals
	// otherwise get one row per distinct effect (duplicate sources collapsed, longest duration shown);
	// immortals always see every slot (with modifier/potency detail).
	const bool show_all = (*argument && utils::IsAbbr(argument, "все"));
	const bool squash = !privilege::IsImmortal(ch) && !show_all;

	// Show the bitset without "hiding" etc.
	auto aff_copy = ch->char_specials.saved.affected_by;
	for (auto j : hiding) {
		aff_copy.unset(j);
	}

	std::vector<std::string> out_str = utils::Split(affects::DescribeActive(aff_copy, ", "), ',');
	// "Аффекты: " передаём префиксом: учитывается в ширине строки, но не
	// склеивается через ", " (иначе после метки была бы лишняя запятая).
	SendMsgToChar(fmt::format("&y{}&w\r\n",
							  utils::OutWordsList(out_str, LineWrapWidth(ch), ", ", "Аффекты: ")),
				  ch);

	if (ch->affected.empty()) {
		return;
	}

	// --- Squashed view (mortals): one row per distinct effect, longest remaining duration, [xN]. ---
	if (squash) {
		std::vector<SquashRow> rows;
		for (const auto &aff : ch->affected) {
			std::string name = affects::AffectMsg(aff->affect_type, affects::EAffectMsgType::kShortDesc).c_str();
			const int mod = AffectDisplayMod(aff);
			auto it = std::find_if(rows.begin(), rows.end(),
								   [&name](const SquashRow &r) { return r.name == name; });
			if (it == rows.end()) {
				rows.push_back(SquashRow{name, 0, 0, false, false});
				it = std::prev(rows.end());
			}
			// Count stack-equivalents so a single multi-stack affect still reads [xN] as before,
			// and several items granting the same effect collapse into one [xN] row.
			it->count += (aff->stacks > 1 ? aff->stacks : 1);
			if (mod < 0) {
				it->permanent = true;
			} else if (!it->has_timed || mod > it->best_mod) {
				it->best_mod = mod;
				it->has_timed = true;
			}
		}
		for (const auto &r : rows) {
			// A permanent source wins the label; otherwise show the longest remaining time.
			// Ширина колонок -- в символах: fmt для корректного UTF-8 меряет её в кодовых
			// точках, printf мерил бы в байтах (issue #3681).
			std::string line = fmt::format("{}&C{:<21} {:<12}&w",
										   (!r.name.empty() && r.name[0] == '!') ? "Состояние  : " : "Заклинание : ",
										   r.name,
										   FormatAffectDuration(VisibleHours(r.permanent ? -1 : r.best_mod)));
			if (r.count > 1) {
				line += fmt::format(" [x{}]", r.count);
			}
			// issue #3739: a permanent source used to swallow the timed cast collapsed into the same
			// row, so "(постоянно) [x2]" told the player neither whether the spell was cast at all,
			// nor how long it had left. Show the timed remainder next to the permanent label.
			if (r.permanent && r.has_timed) {
				line += fmt::format(" временный {}", FormatAffectDuration(VisibleHours(r.best_mod)));
			}
			line += "\r\n";
			SendMsgToChar(line.c_str(), ch);
		}
		return;
	}

	// --- Full view (immortals, or "аффекты все"): one line per affect slot, no collapsing. ---
	const bool immortal = privilege::IsImmortal(ch);
	for (auto affect_i = ch->affected.begin(); affect_i != ch->affected.end(); ++affect_i) {
		const auto aff = *affect_i;

		const auto row = DescribeAffect(ch, aff);
		const auto& sp_name = row.name;
		const auto duration = FormatAffectDuration(row.hours);
		// Ширина колонок -- в символах: fmt для корректного UTF-8 меряет её в кодовых
		// точках, printf мерил бы в байтах (issue #3681).
		std::string line = fmt::format("{}&C{:<21} {:<12}&w ",
									   !sp_name.empty() && sp_name[0] == '!' ? "Состояние  : " : "Заклинание : ",
									   sp_name, duration);
		if (immortal) {
			bool has_modifier = false;
			if (aff->modifier) {
				line += fmt::format("{:<3} к параметру: {}", aff->modifier, apply_types[(int) aff->location]);
				has_modifier = true;
			}
			// Show the affect's short-desc; an anonymous affect (kDefault/kUndefined) resolves
			// via the shared kDefault sheaf fallback to "странное ощущение".
			if (!sp_name.empty()) {
				line += has_modifier ? ", устанавливает " : "устанавливает ";
				line += fmt::format("&R{}&w", sp_name);
			}
		}
		if (!immortal && !row.stat.empty())
		{
			line += fmt::format("{} {:+d}", apply_types[aff->location], row.delta);
		}
		if (!row.source.empty())
		{
			line += fmt::format(" [источник {}{}]", row.slot.empty() ? "" : row.slot + " ", row.source);
		}
		if (row.stacks > 1)
		{
			line += fmt::format(" [x{}]", row.stacks);
		}
		// Potency for immortals / testers: the cast-roll strength (dice+skill+stat)
		// recorded on the affect at impose time; drives the dispel comparison in
		// CastUnaffects::DispelSucceeds. 0 means "not recorded" (charms, name-tied
		// affects, etc.).
		if (immortal || ch->IsFlagged(EPrf::kTester)) {
			line += fmt::format(" [p: {:.1f}]", aff->potency);
		}
		line += "\r\n";
		SendMsgToChar(line, ch);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
