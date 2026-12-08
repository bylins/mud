//
// Created by Sventovit on 11.06.2026.
//

#include "gameplay/core/remort.h"
#include "gameplay/core/experience.h"
#include "gameplay/core/genchar.h"           // G_STR..G_CHA start-stat slots
#include "administration/privilege.h"

#include "administration/karma.h"
#include "engine/entities/char_data.h"
#include "gameplay/fight/fight.h"
#include "gameplay/mechanics/follow.h"
#include "gameplay/mechanics/player_races.h"
#include "gameplay/mechanics/glory_misc.h"
#include "engine/core/char_equip_flags.h"
#include "engine/core/char_handler.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/inventory.h"
#include "engine/db/global_objects.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/classes/pc_classes.h"
#include "gameplay/skills/skills.h"
#include "gameplay/skills/skills_info.h"
#include "gameplay/economics/currencies.h"
#include "engine/db/db.h"                  // world[] for ROOM_FLAGGED

#include "utils/utils_parse.h"               // parse::AttrInt / parse::ReadAsBool
#include "engine/entities/char_player.h"      // START_STATS_TOTAL

#include <fmt/format.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

extern RoomRnum r_frozen_start_room;

namespace remort {

// --- issue.remort-system: cfg/remort.xml ------------------------------------------------------------
namespace {
// Defaults match the legacy hardcoded constants, so behaviour is identical until the file overrides
// them (and stays sane if the file/tag is missing).
struct PriceEntry {
	int remort;           // result remort number this applies to (a 0->1 remort is number 1)
	std::string currency; // currency text-id as written in remort.xml (resolved when charged)
	long amount;          // sacrifice amount, >= 0 (0 == free, no sacrifice message)
};
struct RemortCfg {
	bool points_buy = false;
	int abil_reset_stop = 9;
	int abil_reset_period = 3;
	int skill_cap_start = 80;
	int skill_cap_increment = 5;
	int hp = 10;
	int moves = 82;
	// <prices>: cost to perform each remort. Empty table or disabled="Y" => every remort is free.
	bool prices_disabled = false;
	int price_increment_percent = 0;
	std::vector<PriceEntry> prices;  // ascending by remort; gaps filled from the nearest lower entry.
};
RemortCfg g_cfg;

// issue.remort-system: resolved sacrifice for performing a given remort number.
struct ResolvedPrice {
	bool free;            // true => charge nothing and show no sacrifice message
	std::string currency; // currency text-id (empty when free)
	long amount;          // amount to charge (0 when free)
};

// Cost of performing the `target_remort`-th remort. Exact <price> entries are used verbatim; a target
// that falls in a gap (or past the last entry) inherits the nearest PRECEDING entry's currency, with
// the amount raised by price_increment_percent for every step of distance:
//   amount = round(base.amount * (1 + increment_percent/100 * (target - base.remort))).
// A target below the first entry, an empty table, disabled="Y", or a computed/explicit 0 => free.
ResolvedPrice ResolveRemortPrice(int target_remort) {
	if (g_cfg.prices_disabled || g_cfg.prices.empty()) {
		return {true, "", 0};
	}
	const PriceEntry *exact = nullptr;
	const PriceEntry *base = nullptr;  // nearest defined entry with remort < target
	for (const auto &e : g_cfg.prices) {  // ascending
		if (e.remort == target_remort) { exact = &e; break; }
		if (e.remort < target_remort) { base = &e; } else { break; }
	}
	std::string currency;
	long amount = 0;
	if (exact) {
		currency = exact->currency;
		amount = exact->amount;
	} else if (base) {
		const int gap = target_remort - base->remort;  // >= 1
		const double mult = 1.0 + (g_cfg.price_increment_percent / 100.0) * gap;
		currency = base->currency;
		amount = std::lround(static_cast<double>(base->amount) * mult);
	} else {
		return {true, "", 0};  // below the first defined entry
	}
	if (amount <= 0) {
		return {true, "", 0};  // zero cost
	}
	return {false, currency, amount};
}
} // namespace

bool IsPointsBuy() { return g_cfg.points_buy; }
int SkillCapStart() { return g_cfg.skill_cap_start; }
int SkillCapIncrement() { return g_cfg.skill_cap_increment; }
int CalcSkillCap(int remort_count) { return g_cfg.skill_cap_start + remort_count * g_cfg.skill_cap_increment; }
int RemortHp() { return g_cfg.hp; }
int RemortMoves() { return g_cfg.moves; }

bool IsObligatoryResetDue(int remort_count) {
	return g_cfg.abil_reset_period > 0
		&& remort_count >= g_cfg.abil_reset_stop
		&& remort_count % g_cfg.abil_reset_period == 0;
}

namespace {
// EBaseStat and the start-stat slots (G_STR..G_CHA) order the stats differently.
int StartStatSlot(EBaseStat stat) {
	switch (stat) {
		case EBaseStat::kStr: return G_STR;
		case EBaseStat::kDex: return G_DEX;
		case EBaseStat::kCon: return G_CON;
		case EBaseStat::kWis: return G_WIS;
		case EBaseStat::kInt: return G_INT;
		case EBaseStat::kCha: return G_CHA;
	}
	return G_STR;
}
} // namespace

int ExpectedBaseStat(const CharData *ch, EBaseStat stat) {
	const auto &ch_class = MUD::Class(ch->GetClass());
	const int slot = StartStatSlot(stat);
	int start[START_STATS_TOTAL];
	int out[START_STATS_TOTAL];
	for (int i = 0; i < START_STATS_TOTAL; ++i) {
		start[i] = ch->get_start_stat(i);
	}
	start[slot] = ch_class.GetBaseStatGenMax(stat);
	ApplyRemortStatGains(start, out, GetRealRemort(ch));
	return std::min(out[slot], ch_class.GetBaseStatCap(stat));
}

void ApplyRemortStatGains(const int *start, int *out, int remort_count) {
	if (!g_cfg.points_buy) {
		// legacy: +1 to every base stat per remort.
		for (int i = 0; i < START_STATS_TOTAL; ++i) {
			out[i] = start[i] + remort_count;
		}
		return;
	}
	// proportional: the highest start stat gains +1/remort; the rest scale to keep their original
	// ratio to it: out[i] = floor((max_start + remort) * start[i] / max_start).
	int max_start = 0;
	for (int i = 0; i < START_STATS_TOTAL; ++i) {
		max_start = std::max(max_start, start[i]);
	}
	if (max_start <= 0) {  // degenerate (shouldn't happen for valid chars) -- fall back to legacy.
		for (int i = 0; i < START_STATS_TOTAL; ++i) {
			out[i] = start[i] + remort_count;
		}
		return;
	}
	for (int i = 0; i < START_STATS_TOTAL; ++i) {
		out[i] = static_cast<int>(
			static_cast<long long>(max_start + remort_count) * start[i] / max_start);
	}
}

namespace {
// The file's sections, in file order: the Vedun elements, keyed by their tag names.
const std::vector<cfg_manager::EditableElement> kSections = {
	{"system", "система роста параметров"},
	{"abilities_reset", "обязательный сброс умений"},
	{"skill_cap", "предел умений"},
	{"hp", "жизнь после перевоплощения"},
	{"moves", "бодрость после перевоплощения"},
	{"prices", "цена перевоплощения"},
};

// An int attribute within [min_val, max_val]. Absent or empty keeps `def` silently; a non-number or
// an out-of-range value keeps `def` and records an error naming the tag and the attribute.
int ReadIntAttr(const parser_wrapper::DataNode &node, const char *key, int def, int min_val, int max_val,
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

// A Y/N (true/false) attribute. Absent or empty -> false.
bool ReadBoolAttr(const parser_wrapper::DataNode &node, const char *key) {
	const char *raw = node.GetValue(key);
	return raw && *raw && parse::ReadAsBool(raw);
}

// Parses remort.xml over the legacy defaults: a missing tag or attribute keeps its default, and so
// does a value that fails its check (the failure goes to `errors`). The price currencies are checked
// against the loaded currencies only when the table is enabled: a disabled table is a draft and
// charges nothing.
RemortCfg ParseRemortCfg(const parser_wrapper::DataNode &data, std::vector<std::string> &errors) {
	RemortCfg cfg;
	{
		auto n = data;
		if (n.GoToChild("system")) {
			cfg.points_buy = ReadBoolAttr(n, "points_buy");
		}
	}
	{
		auto n = data;
		if (n.GoToChild("abilities_reset")) {
			cfg.abil_reset_stop = ReadIntAttr(n, "stop_obligatory_reset", cfg.abil_reset_stop, 0, kMaxRemort, errors);
			cfg.abil_reset_period = ReadIntAttr(n, "period", cfg.abil_reset_period, 0, kMaxRemort, errors);
		}
	}
	{
		auto n = data;
		if (n.GoToChild("skill_cap")) {
			cfg.skill_cap_start = ReadIntAttr(n, "start_cap", cfg.skill_cap_start, 1, 1000, errors);
			cfg.skill_cap_increment = ReadIntAttr(n, "increment", cfg.skill_cap_increment, 0, 100, errors);
		}
	}
	{
		auto n = data;
		if (n.GoToChild("hp")) {
			cfg.hp = ReadIntAttr(n, "val", cfg.hp, 1, 1000000, errors);
		}
	}
	{
		auto n = data;
		if (n.GoToChild("moves")) {
			cfg.moves = ReadIntAttr(n, "val", cfg.moves, 1, 1000000, errors);
		}
	}
	{
		auto n = data;
		if (n.GoToChild("prices")) {
			cfg.price_increment_percent = ReadIntAttr(n, "increment_percent", 0, 0, 10000, errors);
			cfg.prices_disabled = ReadBoolAttr(n, "disabled");
			for (auto &pr : n.Children("price")) {
				PriceEntry e;
				e.remort = ReadIntAttr(pr, "remort", -1, 1, kMaxRemort, errors);
				const char *cur = pr.GetValue("currency");
				e.currency = cur ? cur : "";
				e.amount = ReadIntAttr(pr, "amount", 0, 0, std::numeric_limits<int>::max(), errors);
				if (e.remort < 1) {
					if (!pr.GetValue("remort") || !*pr.GetValue("remort")) {
						errors.emplace_back("<price>: remort is required");
					}
					continue;
				}
				const bool duplicate = std::any_of(cfg.prices.begin(), cfg.prices.end(),
					[&e](const PriceEntry &other) { return other.remort == e.remort; });
				if (duplicate) {
					errors.push_back(fmt::format("<price remort=\"{}\">: listed twice", e.remort));
					continue;
				}
				if (e.amount > 0 && e.currency.empty()) {
					errors.push_back(fmt::format("<price remort=\"{}\">: amount without a currency", e.remort));
				} else if (e.amount > 0 && !cfg.prices_disabled
						&& currencies::FindByTextIdNoCase(e.currency).GetId() < 0) {
					errors.push_back(fmt::format("<price remort=\"{}\">: unknown currency '{}'", e.remort, e.currency));
				}
				cfg.prices.push_back(e);
			}
			std::sort(cfg.prices.begin(), cfg.prices.end(),
				[](const PriceEntry &a, const PriceEntry &b) { return a.remort < b.remort; });
		}
	}
	return cfg;
}
} // namespace

void RemortLoader::Load(parser_wrapper::DataNode data) {
	std::vector<std::string> errors;
	g_cfg = ParseRemortCfg(data, errors);
	for (const auto &error : errors) {
		err_log("remort.xml: %s", error.c_str());
	}
}

void RemortLoader::Reload(parser_wrapper::DataNode data) {
	Load(std::move(data));
}

std::string RemortLoader::EditableWhat() const {
	return "remort";
}

std::vector<cfg_manager::EditableElement> RemortLoader::ListElements() const {
	return kSections;
}

cfg_manager::ValidationResult RemortLoader::Validate(parser_wrapper::DataNode &doc) const {
	std::vector<std::string> errors;
	ParseRemortCfg(doc, errors);
	if (!errors.empty()) {
		return {false, fmt::format("remort: {}", errors.front())};
	}
	return {true, ""};
}

parser_wrapper::DataNode RemortLoader::FindElementNode(parser_wrapper::DataNode root, const std::string &id) const {
	// The sections are keyed by their tag name, not by an id attribute.
	for (auto &child : root.Children()) {
		if (id == child.GetName()) {
			return child;
		}
	}
	return parser_wrapper::DataNode{};
}

std::string RemortLoader::CanonicalElementId(const std::string &id) const {
	for (const auto &section : kSections) {
		if (id == section.id) {
			return section.id;
		}
	}
	return "";
}

parser_wrapper::DataNode RemortLoader::CreateElementNode(parser_wrapper::DataNode root, const std::string &id) const {
	// A missing section is recreated empty: its values stay at the defaults until set.
	return root.AddChild(id.c_str());
}
// --- end issue.remort-system config ----------------------------------------------------------------

const char *remort_msg =
	"  Если вы так настойчивы в желании начать все заново -\r\n" "наберите <перевоплотиться> полностью.\r\n";

void ProcessRemort(CharData *ch, char *argument, int subcmd) {
	int i;
	const char *remort_msg2 = "$n вспыхнул$g ослепительным пламенем и пропал$g!\r\n";

	if (ch->IsNpc() || privilege::IsImmortal(ch)) {
		SendMsgToChar("Вам это, похоже, совсем ни к чему.\r\n", ch);
		return;
	}
	if (ch->get_exp() < experience::GetExpUntilNextLvl(ch, kLvlImmortal) - 1) {
		SendMsgToChar("ЧАВО???\r\n", ch);
		return;
	}
	if (ch->get_remort() >= kMaxRemort) {
		SendMsgToChar("Достигнуто максимальное количество перевоплощений.\r\n", ch);
		return;
	}
	if (NORENTABLE(ch)) {
		SendMsgToChar("Вы не можете перевоплотиться в связи с боевыми действиями.\r\n", ch);
		return;
	}
	if (!subcmd) {
		SendMsgToChar(remort_msg, ch);
		return;
	}

	char region_arg[kMaxInputLength];
	one_argument(argument, region_arg);
	int place_of_destination;
	if (!*region_arg) {
		const auto msg = fmt::format("Укажите, где вы хотите заново начать свой путь:\r\n{}",
									 player_races::FormatStartRegionsMenu(GET_RACE(ch)));
		SendMsgToChar(msg, ch);
		return;
	} else {
		const int region = player_races::StartRegionByMenuChoice(GET_RACE(ch), region_arg);
		place_of_destination = player_races::StartRoomForRaceRegion(GET_RACE(ch), region);
		if (region == player_races::kRaceUndefined || place_of_destination == kNowhere) {
			SendMsgToChar("Багдад далече, выберите себе местечко среди родных осин.\r\n", ch);
			return;
		}
	}

	// issue.remort-system: a remort is a sacrifice -- it must be performed in a shrine of one's own
	// faith and paid in the configured currency. Immortals returned far above, so no faith check is
	// needed here. Both gates run after every other precondition (and the chosen destination) is
	// validated and before anything is mutated, so a failure leaves the character untouched.
	{
		const bool in_shrine = (GET_RELIGION(ch) == kReligionMono)
			? ROOM_FLAGGED(ch->in_room, ERoomFlag::kForMono)
			: ROOM_FLAGGED(ch->in_room, ERoomFlag::kForPoly);
		if (!in_shrine) {
			SendMsgToChar("Подобное таинство свершается лишь в святилище вашей веры.\r\n", ch);
			return;
		}
	}
	{
		const ResolvedPrice price = ResolveRemortPrice(ch->get_remort() + 1);
		if (!price.free) {
			const auto &cur = currencies::FindByTextIdNoCase(price.currency);
			if (cur.GetId() < 0) {
				SendMsgToChar("Вы не можете понять, какую жертву для этого требуется принести...\r\n", ch);
				err_log("remort system: invalid currency identifier '%s' for remort %d",
						price.currency.c_str(), ch->get_remort() + 1);
				return;
			}
			if (currencies::GetTotal(*ch, cur.GetTextId()) < price.amount) {
				SendMsgToChar(fmt::format("Вам следует сперва принести достойную жертву - {} {}.\r\n",
						price.amount, cur.GetNameWithAmount(price.amount, grammar::ECase::kAcc)), ch);
				return;
			}
			currencies::RemoveTotal(*ch, cur.GetTextId(), price.amount);
			SendMsgToChar(fmt::format("Вы принесли {} {} в жертву.\r\n",
					price.amount, cur.GetNameWithAmount(price.amount, grammar::ECase::kAcc)), ch);
		}
	}
	log("Remort %s", GET_NAME(ch));
	ch->remort();
	act(remort_msg2, false, ch, nullptr, nullptr, kToRoom);
	ch->set_remort(ch->get_remort() + 1);
	REMOVE_BIT(ch->player_specials->saved.GodsLike, EGf::kRemort);
	// issue.remort-system: rebuild base stats from the start (creation) stats under the active
	// system (legacy +1-each or proportional) plus glory -- the SAME path the login parameter
	// check uses, so a remort and a re-login agree. Replaces the old hardcoded +1 to every stat.
	GloryMisc::recalculate_stats(ch);
	if (ch->GetEnemy()) {
		stop_fighting(ch, true);
	}
	follow::DieFollower(ch);
	ch->affected.clear();
// Снимаем весь стафф
	for (i = 0; i < EEquipPos::kNumEquipPos; i++) {
		if (GET_EQ(ch, i)) {
			PlaceObjToInventory(UnequipChar(ch, i, CharEquipFlags()), ch);
		}
	}

	ch->timed_skill.clear();
	ch->timed_feat.clear();
	for (const auto &feat : MUD::Feats()) {
		ch->UnsetFeat(feat.GetId());
	}

	if (IsObligatoryResetDue(ch->get_remort())) {
		ClearSkillsOnRemort(ch);
		for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
			GET_SPELL_TYPE(ch, spell_id) = (IS_MANA_CASTER(ch) ? ESpellType::kRunes : 0);
		}
	} else {
		SetSkillAfterRemort(ch);
		for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
			if (IS_MANA_CASTER(ch)) {
				GET_SPELL_TYPE(ch, spell_id) = ESpellType::kRunes;
			} else if (MUD::Class(ch->GetClass()).spells[spell_id].GetCircle() >= 8) {
				GET_SPELL_TYPE(ch, spell_id) = ESpellType::kUnknowm;
			}
		}
	}
	// Заученные заклинания сбрасываются при ЛЮБОМ перевоплощении: уровень уходит в 0, круги
	// открываются заново, слотов под заученное нет. Обнулялись они только у восьмого круга и выше
	// (и при обязательном сбросе способностей), поэтому заученное на тридцатом уровне персонаж
	// уносил в новую жизнь и кастовал с первого.
	for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
		GET_SPELL_MEM(ch, spell_id) = 0;
	}

	ch->set_max_hit(RemortHp());
	ch->set_hit(RemortHp());
	ch->set_max_move(RemortMoves());
	ch->set_move(RemortMoves());
	// Очередь заучивания: мало обнулить счётчики -- надо освободить сами узлы очереди, иначе
	// персонаж после перевоплощения продолжает доучивать старую. Clear() заодно обнуляет
	// stored/total, так что отдельного присваивания не нужно.
	ch->mem_queue.Clear();
	ch->set_level(0);
	GET_WIMP_LEV(ch) = 0;
	GET_AC(ch) = 100;
	GET_LOADROOM(ch) = place_of_destination;
	ch->UnsetFlag(EPrf::KSummonable);
	ch->UnsetFlag(EPrf::kAwake);
	ch->UnsetFlag(EPrf::kPunctual);
	ch->UnsetFlag(EPrf::kPerformPowerAttack);
	ch->UnsetFlag(EPrf::kPerformGreatPowerAttack);
	ch->UnsetFlag(EPrf::kAwake);
	ch->UnsetFlag(EPrf::kIronWind);
	ch->UnsetFlag(EPrf::kDoubleThrow);
	ch->UnsetFlag(EPrf::kTripleThrow);
	ch->UnsetFlag(EPrf::kShadowThrow);
	DeleteIrrelevantRunestones(ch);
	if (ch->get_protecting()) {
		ch->remove_protecting();
	}

	ch->ClearThisRemortStatistics();

	// забываем всех чармисов
	std::map<int, MERCDATA> *m;
	m = ch->getMercList();
	if (!m->empty()) {
		auto it = m->begin();
		for (; it != m->end(); ++it) {
			it->second.currRemortAvail = 0;
		}
	}
	DoPcInit(ch, false);
	ch->save_char();
	RoomRnum load_room;
	if (ch->IsFlagged(EPlrFlag::kHelled))
		load_room = r_helled_start_room;
	else if (ch->IsFlagged(EPlrFlag::kNameDenied))
		load_room = r_named_start_room;
	else if (ch->IsFlagged(EPlrFlag::kFrozen))
		load_room = r_frozen_start_room;
	else {
		if ((load_room = GET_LOADROOM(ch)) == kNowhere)
			load_room = calc_loadroom(ch);
		load_room = GetRoomRnum(load_room);
	}
	if (load_room == kNowhere) {
		if (GetRealLevel(ch) >= kLvlImmortal)
			load_room = r_immort_start_room;
		else
			load_room = r_mortal_start_room;
	}
	RemoveCharFromRoom(ch);
	PlaceCharToRoom(ch, load_room);
	sight::look_at_room(ch, 0);
	ch->SetFlag(EPlrFlag::kNoDelete);
	room_affects::RemoveSingleAffectFromWorld(ch, room_affects::ERoomAffect::kRuneLabel);

	// сброс всего, связанного с гривнами (замакс сохраняем)
	ch->UnsetFlag(EPrf::kCanRemort);

	AddKarma(ch, fmt::format("remort from {} to {}", ch->get_remort() - 1, ch->get_remort()).c_str(),
			 fmt::format("dest={}", place_of_destination).c_str());

	act("$n вступил$g в игру.", true, ch, nullptr, nullptr, kToRoom);
	act("Вы перевоплотились! Желаем удачи!", false, ch, nullptr, nullptr, kToChar);
	affect_total(ch);
}

int GetRealRemort(const CharData *ch) {
	return std::clamp(ch->get_remort() + ch->get_remort_add(), 0, kMaxRemort);
}

int GetRealRemort(const std::shared_ptr<CharData> &ch) {
	return GetRealRemort(ch.get());
}

// The obligatory reset wipes every skill but those flagged kKeepOnRemort (piety), which keep their
// trained value.
void ClearSkillsOnRemort(CharData *ch) {
	std::vector<std::pair<ESkill, int>> kept;
	for (const auto &it : ch->GetCharSkills()) {
		if (MUD::Skill(it.first).IsFlagged(ESkillFlag::kKeepOnRemort)) {
			kept.emplace_back(it.first, GetTrainedSkill(ch, it.first));
		}
	}
	ch->clear_skills();
	for (const auto &[skill_id, value] : kept) {
		SetSkill(ch, skill_id, value);
	}
}

void SetSkillAfterRemort(CharData *ch) {
	for (const auto &it : ch->GetCharSkills()) {
		const int max_skill_level = CalcSkillHardCap(ch, it.first);
		if (GetSkillBonus(ch, it.first) > max_skill_level) {
			SetSkill(ch, it.first, max_skill_level);
		}
	}
}

} // namespace remort

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
