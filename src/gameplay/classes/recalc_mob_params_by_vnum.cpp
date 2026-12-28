/**
 * \file recalc_mob_params_by_vnum.cpp - a part of the Bylins engine.
 * \authors Created by Svetodar.
 * \date 10.11.2025.
 * \brief Пересчёт параметров мобов по зонам/ролям.
 **/

#include "gameplay/classes/recalc_mob_params_by_vnum.h"
#include "gameplay/classes/mob_classes_info.h"
#include "gameplay/classes/mob_cleaning_rules.h"
#include "gameplay/mechanics/minions.h"
#include "engine/entities/char_data.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/magic.h"
#include "utils/utils.h"
#include "gameplay/mechanics/dungeons.h"
#include "engine/entities/mob_limits.h"
#include "engine/db/db.h"
#include "utils/utils_string.h"
#include "gameplay/skills/skill_cap.h"
#include "gameplay/classes/mob_autobalance.h"
#include "gameplay/mechanics/follow.h"
#include "gameplay/mechanics/heal_efficiency.h"
#include "engine/core/char_handler.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <sstream>
#include <optional>
#include <set>
#include <string>
#include <vector>

static constexpr double kBreathDiceFactor = 0.8;

using mob_classes::EGroupMode;
using mob_classes::EParamGroup;

// Где пересчитывается моб. В данже -- всё и ровно по таблице, с жёстко зашитыми правками; в обычной
// зоне (автобаланс) -- только группы из <regular_zone_groups>, в их режиме, и ничего сверх файла.
enum class ERecalcPlace {
	kDungeon,
	kRegularZone,
};

static ERecalcPlace PlaceOf(ZoneVnum zone_vnum) {
	return zone_vnum >= dungeons::kZoneStartDungeons ? ERecalcPlace::kDungeon : ERecalcPlace::kRegularZone;
}

// Режим группы: в данже -- всегда по таблице, в обычной зоне -- из файла; nullopt -- группу не трогаем.
static std::optional<EGroupMode> GroupMode(EParamGroup group, ERecalcPlace place) {
	if (place == ERecalcPlace::kDungeon) {
		return EGroupMode::kExact;
	}
	return mob_classes::GetRegularZoneGroupMode(group);
}

// ------------------------ Роли и уровень -------------------------------------

// Проверяет есть ли конкретная роль у моба
inline bool HasRole(const CharData* ch, EMobClass role) {
	if (!ch) {
		return false;
	}
	if (role <= EMobClass::kUndefined || role >= EMobClass::kTotal) {
		return false;
	}
	return ch->get_role(RoleBit(role));
}

// Проверяет есть ли моба вообще какая-либо роль
static bool HasAnyMobRole(const CharData *ch) {
	for (int u = (int)EMobClass::kBoss; u < (int)EMobClass::kTotal; ++u) {
		if (HasRole(ch, (EMobClass)u)) {
			return true;
		}
	}
	return false;
}

// Проставляет роль треша, если у моба вообще нет никакой роли
static void EnsureTrashRole(CharData *ch) {
	if (HasAnyMobRole(ch)) {
		return;
	}

	ch->set_role(RoleBit(EMobClass::kTrash), true);
}

// =====================================
//      ПРИМЕНЕНИЕ ПАРАМЕТРОВ
// =====================================

// --- Отклонение ---
static int ApplyDeviation(const mob_classes::MobClassInfo::ParametersData *param, int base_value) {
	if (!param) {
		return base_value;
	}

	int value = base_value;

	if (param->deviation != 0.f) {
		if (param->deviation_type == 0) {
			const int dev = (int)param->deviation;
			value += number(-dev, dev);
		} else {
			const int dev_percent = (int)param->deviation;
			const int percent = number(-dev_percent, dev_percent);
			int scale = 100 + percent;
			if (scale < 1) {
				scale = 1;
			}
			value = value * scale / 100;
		}
	}

	return value;
}

// Значение параметра класса: формула, отклонение и предел max класса (если задан).
static int RollParam(const mob_classes::MobClassInfo::ParametersData &data, int level, int remorts) {
	const int value = ApplyDeviation(&data, data.Calc(level, remorts));
	return data.max ? std::min(value, *data.max) : value;
}

// Доля предела умения по классу с отклонением, в процентах.
static double RollSkillPercent(const mob_classes::MobClassInfo::SkillData &data) {
	const int deviation = data.deviation == 0 ? 0 : number(-data.deviation, data.deviation);
	return std::max(0.0, data.cap_percent + deviation);
}

// Умение моба: доля предела на его уровне и перевоплощениях (без мудрости), не выше предела умения.
// Половина округляется вверх, как написана (70% от 75 -- 53).
static int CalcMobSkill(ESkill id, int level, int remorts, double cap_percent) {
	const double value = skill_cap::LevelCap(remorts, level) * cap_percent / 100.0;
	return std::min(MUD::Skill(id).cap, static_cast<int>(std::lround(value + 1e-6)));
}

// Находит описание класса моба
static const mob_classes::MobClassInfo *FindMobClassInfoPlain(EMobClass id) {
	for (const auto & info : MUD::MobClasses()) {
			if (info.GetId() == id && info.IsAvailable()) {
			return &info;
		}
	}
	return nullptr;
}

// Класс, по которому считается роль: её собственный, а если его нет или он выключен -- запасной
// класс kUndefined. Нет и запасного -- nullptr, роль не считается.
static const mob_classes::MobClassInfo *FindMobClassForRole(EMobClass role) {
	if (const auto *info = FindMobClassInfoPlain(role)) {
		return info;
	}
	return FindMobClassInfoPlain(EMobClass::kUndefined);
}

// Роли, с которыми моб будет пересчитан: его собственные, в данже ещё разбойник при стабе, треш при
// пустом списке. Ничего не меняет -- в данже ApplyMobParams проставляет эти роли сам, уже после проверки,
// что есть по чему считать; в обычной зоне роли моба не трогаются.
static std::vector<EMobClass> RolesToApply(const CharData *ch, ERecalcPlace place) {
	std::vector<EMobClass> roles;
	const bool backstab_rogue = place == ERecalcPlace::kDungeon && GetSkill(ch, ESkill::kBackstab) > 0;
	for (int role_index = (int)EMobClass::kBoss; role_index < (int)EMobClass::kTotal; ++role_index) {
		const auto role = (EMobClass)role_index;
		if (HasRole(ch, role) || (role == EMobClass::kRogue && backstab_rogue)) {
			roles.push_back(role);
		}
	}
	if (roles.empty()) {
		roles.push_back(EMobClass::kTrash);
	}
	return roles;
}

// Есть ли хоть у одной роли моба доступный класс. Без него пересчитывать моба не по чему.
static bool HasClassToApply(const CharData *ch, ERecalcPlace place) {
	for (const auto role : RolesToApply(ch, place)) {
		if (FindMobClassForRole(role)) {
			return true;
		}
	}
	return false;
}

// Мобы зоны, которых пересчёт пропустил: ни у одной их роли нет доступного класса, и запасного
// класса kUndefined тоже нет. Копит их по зоне,
// чтобы написать в лог одну строку на зону, а не по строке на моба.
class SkippedMobsLog {
 public:
	void Add(const CharData *ch, ERecalcPlace place) {
		++count_;
		if (vnums_.size() < kMaxVnums) {
			vnums_.push_back(ch->get_rnum() >= 0 ? GET_MOB_VNUM(ch) : -1);
		}
		for (const auto role : RolesToApply(ch, place)) {
			roles_.insert(role);
		}
	}

	void Write(int zone_vnum) const {
		if (count_ == 0) {
			return;
		}
		std::string roles;
		for (const auto role : roles_) {
			if (!roles.empty()) {
				roles += ", ";
			}
			roles += NAME_BY_ITEM(role);
		}
		std::string vnums;
		for (const auto vnum : vnums_) {
			if (!vnums.empty()) {
				vnums += ", ";
			}
			vnums += std::to_string(vnum);
		}
		if (count_ > vnums_.size()) {
			vnums += ", ...";
		}
		err_log("Mob class recalc: zone %d, %zu mob(s) left unchanged, no available mob class for roles %s (mobs %s).",
				zone_vnum, count_, roles.c_str(), vnums.c_str());
	}

 private:
	static constexpr std::size_t kMaxVnums = 10;
	std::size_t count_{0};
	std::vector<int> vnums_;
	std::set<EMobClass> roles_;
};

// Ставит модификатор так, чтобы полный спасбросок моба стал равен desired. Сначала обнуляем
// модификатор: CalcSaving учитывает его, а нам нужна база без него.
static void ApplyDesiredSaving(CharData *ch, ESaving saving, int desired) {
	SetSave(ch, saving, 0);
	const int basic_saving = CalcSaving(ch, ch, saving, false);
	SetSave(ch, saving, mob_limits::kSaving.Clamp(desired - basic_saving));
}

// Лучшее значение параметра по всем ролям моба. Пока ни одна роль параметр не задала, значения нет.
class BestValue {
 public:
	void Offer(int value) {
		if (!value_ || value > *value_) {
			value_ = value;
		}
	}
	[[nodiscard]] bool IsSet() const { return value_.has_value(); }
	[[nodiscard]] int Get() const { return *value_; }

 private:
	std::optional<int> value_;
};

// Ставит мобу лучшее значение, если его задала хоть одна роль. Иначе у моба остаётся своё. Все такие
// параметры лучше, когда больше. kExact -- ровно таблица, kFloor -- таблица, если своё значение моба хуже.
template<typename T>
static void ApplyBest(const BestValue &best, T &field, EGroupMode mode) {
	if (best.IsSet() && (mode == EGroupMode::kExact || best.Get() > static_cast<int>(field))) {
		field = static_cast<T>(best.Get());
	}
}

// Лучшие по всем ролям значения параметров. Сначала обходим все роли и выбираем, потом ставим
// мобу. Старое значение моба в выборе по ролям не участвует: в режиме kExact автор зоны иначе мог бы
// незаметно поднять параметр выше того, что класс даёт на этом уровне. С ним сравнивает только kFloor.
struct BestParams {
	std::map<EResist, BestValue> resists;
	BestValue magic_resist;
	BestValue physical_resist;
	BestValue affect_resist;
	BestValue armour;
	BestValue absorb;
	BestValue dam_n_dice;
	BestValue dam_s_dice;
	BestValue hitroll;
	BestValue damroll;
	BestValue luck;
	BestValue initiative;
	BestValue cast_success;
	BestValue hit_points;
	BestValue size;
	BestValue exp;
	BestValue likes_work;
	BestValue phys_damage;
	BestValue spell_power;
	BestValue heal_efficiency;
};

// Предел, у которого нижняя граница не меньше единицы: кубиков и жизни у моба меньше одной не бывает.
static constexpr mob_limits::Range AtLeastOne(const mob_limits::Range &range) {
	return {std::max(1, range.min), range.max};
}

// Дышащий моб бьёт ещё и дыханием, поэтому кубики его удара в руку урезаются. Меньше одного кубика
// и одной грани не бывает: 1 * 0.8 давало 0, то есть моб совсем без урона в руку.
static int CutBreathDice(int dice) {
	return std::max(1, static_cast<int>(dice * kBreathDiceFactor));
}

// Кубики дышащего моба, урезанные один раз, когда лучшие по всем ролям уже выбраны.
static BestValue CutDiceIf(const BestValue &dice, bool is_breathing) {
	BestValue result;
	if (dice.IsSet()) {
		result.Offer(is_breathing ? CutBreathDice(dice.Get()) : dice.Get());
	}
	return result;
}

static bool HasAnySpellCharges(CharData *ch) {
	for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
		if (GET_SPELL_MEM(ch, spell_id) > 0) {
			return true;
		}
	}
	return false;
}

static void RemoveAllMobSpells(CharData *ch) {

	ch->mob_specials.have_spell = false;

	for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
		if (MUD::Spells().IsValid(spell_id)) {
			SET_SPELL_MEM(ch, spell_id, 0);
		}
	}
}

// ------------------------ Хелперы для базовых статов ------------------------
static void ApplyBaseStatToChar(CharData *ch, EBaseStat stat, int value) {

	value = mob_limits::kBaseStat.Clamp(value);

	switch (stat) {
	case EBaseStat::kStr:
		ch->set_str(value);
		break;
	case EBaseStat::kDex:
		ch->set_dex(value);
		break;
	case EBaseStat::kCon:
		ch->set_con(value);
		break;
	case EBaseStat::kWis:
		ch->set_wis(value);
		break;
	case EBaseStat::kInt:
		ch->set_int(value);
		break;
	case EBaseStat::kCha:
		ch->set_cha(value);
		break;
	default:
		break;
	}
}

static int GetInbornStat(const CharData *ch, EBaseStat stat) {
	switch (stat) {
	case EBaseStat::kStr: return ch->GetInbornStr();
	case EBaseStat::kDex: return ch->GetInbornDex();
	case EBaseStat::kCon: return ch->GetInbornCon();
	case EBaseStat::kWis: return ch->GetInbornWis();
	case EBaseStat::kInt: return ch->GetInbornInt();
	case EBaseStat::kCha: return ch->GetInbornCha();
	default: return 0;
	}
}

// Правки, которые пересчёт делает только в данже: одна атака, большой замакс, без щитов и защитных
// флагов, броня, поглощение и инициатива с нуля (их даст класс), разбойник при стабе, треш без ролей.
static void ApplyDungeonOnlyChanges(CharData *ch) {
	ch->mob_specials.extra_attack = 1;
	ch->mob_specials.MaxFactor = 100;

	AFF_FLAGS(ch).unset(EAffect::kFireShield);
	AFF_FLAGS(ch).unset(EAffect::kIceShield);
	AFF_FLAGS(ch).unset(EAffect::kAirShield);
	AFF_FLAGS(ch).unset(EAffect::kMagicGlass);
	AFF_FLAGS(ch).unset(EAffect::kGodsShield);
	ch->UnsetFlag(EMobFlag::kNotKillPunctual);
	ch->UnsetFlag(EMobFlag::kNoBash);
	ch->UnsetFlag(EMobFlag::kNoBattleExp);
	ch->UnsetFlag(EMobFlag::kNoBlind);
	ch->UnsetFlag(EMobFlag::kNoFight);
	ch->UnsetFlag(EMobFlag::kNoHammer);
	ch->UnsetFlag(EMobFlag::kNoHold);
	ch->UnsetFlag(EMobFlag::kNoOverwhelm);
	ch->UnsetFlag(EMobFlag::kNoSilence);
	ch->UnsetFlag(EMobFlag::kNoUndercut);
	ch->UnsetFlag(EMobFlag::kAware);
	ch->UnsetFlag(EMobFlag::kProtect);

	GET_ABSORBE(ch) = 0;
	GET_ARMOUR(ch) = 0;
	GET_INITIATIVE(ch) = 0;

	// Если есть стаб - проставляем роль разбойника
	if (GetSkill(ch, ESkill::kBackstab) > 0) {
		ch->set_role(RoleBit(EMobClass::kRogue), true);
	}

	// Если ролей нет - реально проставляем kTrash
	EnsureTrashRole(ch);
}

// ------------------------ Основное применение к одному мобу ------------------
//
// Возвращает true, если моб пересчитан (есть класс хоть для одной его роли).
//
bool ApplyMobParams(CharData* ch, ZoneVnum zone_vnum, int level, int remorts, int difficulty) {
	if (!ch || !ch->IsNpc() || IsCharmice(ch)) {
		return false;
	}

	// Ни одного класса для ролей моба (файла нет, класс выключен): пересчёт снял бы флаги, стёр
	// умения и заклинания и выставил худшие спасброски, ничего не дав взамен. Моба не трогаем.
	// В лог пишет RecalcMobParamsInZone, одной строкой на зону.
	const ERecalcPlace place = PlaceOf(zone_vnum);
	if (!HasClassToApply(ch, place)) {
		return false;
	}

	const bool in_dungeon = place == ERecalcPlace::kDungeon;

	// Уровень игрока для расчёта опыта (НЕ зависит от минимального уровня моба)
	const int player_level_for_exp = std::max(1, level);

	// Минимальный уровень моба в данже: ниже 15 быть не может. В обычной зоне моб с автобалансом
	// остаётся на уровне, который дал ему автор.
	level = std::max(level, in_dungeon ? 15 : 1);

	// Сложность есть только у данжа: в обычной зоне её нет, даже если её передали. Каждая ступень
	// сложности -- перевоплощения, а не уровни; отрицательная сложность их убавляет, но не ниже нуля.
	const int dungeon_difficulty = in_dungeon ? difficulty : 0;
	const int difficulty_remorts = remorts + dungeon_difficulty * mob_classes::GetRemortsPerDungeonDifficulty();

	// Опыт считается по уровню и перевоплощениям игрока со сложностью, без добавки босса.
	const int exp_remorts = mob_limits::kRemort.Clamp(difficulty_remorts);

	// Босс получает ещё перевоплощений.
	int mob_remorts = difficulty_remorts;
	if (HasRole(ch, EMobClass::kBoss)) {
		mob_remorts += mob_classes::GetBossAddRemorts();
	}
	mob_remorts = mob_limits::kRemort.Clamp(mob_remorts);

	ch->set_level(level);
	ch->set_remort(mob_remorts);

	// По эффективному уровню моб получает способности.
	const int effective_level = mob_classes::CalcEffectiveLevel(level, mob_remorts);

	// Жёстко зашитые правки -- только в данже. В обычной зоне моб остаётся таким, каким его написал
	// автор, и меняется только тем, что задаёт mob_classes.xml.
	if (place == ERecalcPlace::kDungeon) {
		ApplyDungeonOnlyChanges(ch);
	}

	// Проверяем бризит ли моб
	const bool is_breathing = ch->IsFlagged(EMobFlag::kFireBreath)
		|| ch->IsFlagged(EMobFlag::kGasBreath)
		|| ch->IsFlagged(EMobFlag::kFrostBreath)
		|| ch->IsFlagged(EMobFlag::kAcidBreath)
		|| ch->IsFlagged(EMobFlag::kLightingBreath);

	// Умения и заклинания моба до пересчёта: те, которых класс не задаёт, получают долю other_cap_percent
	// (умения) и заряды other_spells (заклинания).
	std::vector<ESkill> old_skills;
	old_skills.reserve(ch->get_skills_count());
	for (auto id = ESkill::kFirst; id <= ESkill::kLast; ++id) {
		if (id == ESkill::kUndefined) {
			continue;
		}
		if (GetSkill(ch, id) > 0) {
			old_skills.push_back(id);
		}
	}

	std::vector<ESpell> old_spells;
	for (auto id = ESpell::kFirst; id <= ESpell::kLast; ++id) {
		if (id == ESpell::kUndefined) {
			continue;
		}
		if (GET_SPELL_MEM(ch, id) > 0) {
			old_spells.push_back(id);
		}
	}

	// desired = ИТОГОВЫЕ ("полные") сейвы из конфига. Спасбросок, который не задал ни один класс,
	// остаётся мобу как есть.
	std::map<ESaving, int> desired_savings;

	std::map<EBaseStat, int> best_base;

	// --- План финальных навыков/заклинаний: выбираем лучшие (максимальные) из всех ролей ---
	// Умения -- доля предела в процентах, заклинания -- заряды.
	std::map<ESkill, double> planned_skills;
	std::map<ESpell, int> planned_spells;
	std::set<EFeat> planned_feats;
	std::set<EFeat> configured_feats;

	std::optional<double> best_default_skill;
	std::optional<double> best_own_min_skill;
	int best_default_spell = 0;

	BestParams best;

	// Значение параметра по классу роли, обрезанное пределами моба.
	auto calc_param = [level, mob_remorts](const mob_classes::MobClassInfo::ParametersData &data,
											 const mob_limits::Range &range) {
		return range.Clamp(RollParam(data, level, mob_remorts));
	};
	// Предлагает значение роли, если её класс параметр задаёт.
	auto offer = [&calc_param](bool configured,
								const mob_classes::MobClassInfo::ParametersData &data,
								const mob_limits::Range &range,
								BestValue &best_value) {
		if (configured) {
			best_value.Offer(calc_param(data, range));
		}
	};

	// Обходим роли
	for (const EMobClass role : RolesToApply(ch, place)) {
		const mob_classes::MobClassInfo *info = FindMobClassForRole(role);
		if (!info) {
			continue;
		}

		// -------- Базовые статы --------
		for (const auto &[id, data] : info->base_stats_map) {
			const int value = std::max(0, RollParam(data, level, mob_remorts));
			const auto it = best_base.find(id);
			if (it == best_base.end() || value > it->second) {
				best_base[id] = value;
			}
		}

		// -------- Сависы: лучший -- меньший --------
		for (const auto &[id, data] : info->savings_map) {
			const int value = RollParam(data, level, mob_remorts);
			const auto it = desired_savings.find(id);
			if (it == desired_savings.end() || value < it->second) {
				desired_savings[id] = value;
			}
		}

		// -------- Резисты --------
		for (const auto &it : info->resists_map) {
			best.resists[it.first].Offer(calc_param(it.second, mob_limits::kResistance));
		}

		// -------- Резисты мобов (MR / PR / AR) --------
		offer(info->has_magic_resist, info->magic_resist, mob_limits::kSpecialResist, best.magic_resist);
		offer(info->has_physical_resist, info->physical_resist, mob_limits::kSpecialResist, best.physical_resist);
		offer(info->has_affect_resist, info->affect_resist, mob_limits::kSpecialResist, best.affect_resist);

		// -------- Боевые параметры --------
		offer(info->has_armour, info->armour, mob_limits::kArmour, best.armour);
		offer(info->has_absorb, info->absorb, mob_limits::kAbsorb, best.absorb);
		offer(info->has_dam_n_dice, info->dam_n_dice, AtLeastOne(mob_limits::kDamDiceCount), best.dam_n_dice);
		offer(info->has_dam_s_dice, info->dam_s_dice, AtLeastOne(mob_limits::kDamDiceSize), best.dam_s_dice);
		offer(info->has_hitroll, info->hitroll, mob_limits::kHitroll, best.hitroll);
		offer(info->has_damroll, info->damroll, mob_limits::kDamroll, best.damroll);
		offer(info->has_luck, info->luck, mob_limits::kLuck, best.luck);
		offer(info->has_initiative, info->initiative, mob_limits::kInitiative, best.initiative);
		offer(info->has_cast_success, info->cast_success, mob_limits::kCastSuccess, best.cast_success);
		offer(info->has_hit_points, info->hit_points, AtLeastOne(mob_limits::kHpBonus), best.hit_points);
		offer(info->has_size, info->size, mob_limits::kSize, best.size);
		if (info->has_exp) {
			// Опыт считается по уровню игрока, а не моба.
			best.exp.Offer(std::max(0, RollParam(info->exp, player_level_for_exp, exp_remorts)));
		}
		offer(info->has_likes_work, info->likes_work, mob_limits::kLikeWork, best.likes_work);
		offer(info->has_phys_damage, info->phys_damage, mob_limits::kDamagePercent, best.phys_damage);
		offer(info->has_spell_power, info->spell_power, mob_limits::kDamagePercent, best.spell_power);
		offer(info->has_heal_efficiency, info->heal_efficiency, mob_limits::kHealEfficiency, best.heal_efficiency);

		// -------- Умения (планируемые) --------
		// Доля для умений моба, которых класс не задаёт
		if (info->other_skills) {
			best_default_skill = std::max(best_default_skill.value_or(0.0), RollSkillPercent(*info->other_skills));
		}
		if (info->own_min_percent) {
			best_own_min_skill = std::max(best_own_min_skill.value_or(0.0), *info->own_min_percent);
		}
		for (const auto &[id, skill_data] : info->mob_skills_map) {
			const double percent = RollSkillPercent(skill_data);
			auto pit = planned_skills.find(id);
			if (pit == planned_skills.end() || percent > pit->second) {
				planned_skills[id] = percent; // берём лучший по ролям
			}
		}

		// ------- Заклинания (планируемые) --------
		// Заряды для заклинаний моба, которых класс не задаёт
		if (info->other_spells) {
			const auto &data = *info->other_spells;
			best_default_spell = std::max(best_default_spell,
				mob_limits::kSpellCharges.Clamp(RollParam(data, level, mob_remorts)));
		}
		for (const auto &[spell_id, data] : info->mob_spells_map) {
			const int charges = mob_limits::kSpellCharges.Clamp(RollParam(data, level, mob_remorts));
			if (charges > 0) {
				auto pit = planned_spells.find(spell_id);
				if (pit == planned_spells.end() || charges > pit->second) {
					planned_spells[spell_id] = charges; // берём лучший по ролям
				}
			}
		}

		for (const auto &[feat_id, min_level] : info->mob_feats_map) {
			configured_feats.insert(feat_id);
			if (effective_level >= min_level) {
				planned_feats.insert(feat_id);
			}
		}
	}

	// --- Проставляем по группам ---
	// Базовые статы
	if (const auto mode = GroupMode(EParamGroup::kBaseStats, place)) {
		for (const auto &[id, value] : best_base) {
			if (*mode == EGroupMode::kExact || value > GetInbornStat(ch, id)) {
				ApplyBaseStatToChar(ch, id, value);
			}
		}
	}

	// Резисты
	if (const auto mode = GroupMode(EParamGroup::kResistances, place)) {
		for (const auto &[id, value] : best.resists) {
			ApplyBest(value, GET_RESIST(ch, id), *mode);
		}
	}

	// Резисты мобов
	if (const auto mode = GroupMode(EParamGroup::kNpcResistances, place)) {
		ApplyBest(best.magic_resist, GET_MR(ch), *mode);
		ApplyBest(best.physical_resist, GET_PR(ch), *mode);
		ApplyBest(best.affect_resist, GET_AR(ch), *mode);
	}

	// Боевые параметры
	if (const auto mode = GroupMode(EParamGroup::kCombatStats, place)) {
		ApplyBest(best.armour, GET_ARMOUR(ch), *mode);
		ApplyBest(best.absorb, GET_ABSORBE(ch), *mode);
		// Дышащему мобу кубики урезаем один раз, когда лучшие по всем ролям уже выбраны.
		ApplyBest(CutDiceIf(best.dam_n_dice, is_breathing), GET_NDD(ch), *mode);
		ApplyBest(CutDiceIf(best.dam_s_dice, is_breathing), GET_SDD(ch), *mode);
		ApplyBest(best.hitroll, GET_HR(ch), *mode);
		ApplyBest(best.damroll, GET_DR(ch), *mode);
		ApplyBest(best.luck, GET_LUCK(ch), *mode);
		ApplyBest(best.initiative, GET_INITIATIVE(ch), *mode);
		ApplyBest(best.cast_success, GET_CAST_SUCCESS(ch), *mode);
		if (best.hit_points.IsSet() && (*mode == EGroupMode::kExact || best.hit_points.Get() > ch->get_hit())) {
			ch->set_hit(best.hit_points.Get());
		}
		ApplyBest(best.size, GET_SIZE(ch), *mode);
		// Опыт за моба по классу (kExp) -- только в данже. Опыт -- отдельная величина, не боевой параметр:
		// в обычной зоне его задаёт автор зоны, и пересчёт по классам его не трогает.
		if (best.exp.IsSet() && place == ERecalcPlace::kDungeon) {
			ch->set_exp(best.exp.Get());
		}
		ApplyBest(best.likes_work, GET_LIKES(ch), *mode);
		ApplyBest(best.phys_damage, ch->add_abils.percent_physdam_add, *mode);
		ApplyBest(best.spell_power, ch->add_abils.percent_spellpower_add, *mode);
	}

	// Эффективность входящего исцеления (issue #4486). Класс задаёт её целиком, в процентах, а мобу она
	// ложится прибавкой сверх базовых 100%: в ту же прибавку складываются аффекты (порезы).
	if (const auto mode = GroupMode(EParamGroup::kHealEfficiency, place); mode && best.heal_efficiency.IsSet()) {
		const int add = best.heal_efficiency.Get() - heal_efficiency::kBasePercent;
		if (*mode == EGroupMode::kExact || add > ch->add_abils.heal_efficiency_add) {
			ch->add_abils.heal_efficiency_add = add;
		}
	}

	// --- Проставляем умения и заклинания ---
	// В данже сначала затираем: моб получает ровно то, что даёт класс, и то, что было у него и получило
	// долю для прочих умений или заряды other_spells. В обычной зоне ничего не убирается -- убирают только правила
	// чистки.
	if (place == ERecalcPlace::kDungeon) {
		ch->clear_skills();
		RemoveAllMobSpells(ch);
	}

	if (const auto mode = GroupMode(EParamGroup::kSkills, place)) {
		auto set_skill = [ch, level, mob_remorts, mode](ESkill id, double percent) {
			const int value = CalcMobSkill(id, level, mob_remorts, percent);
			if (value > 0 && (*mode == EGroupMode::kExact || value > GetTrainedSkill(ch, id))) {
				SetSkill(ch, id, value);
			}
		};
		// Умения из конфига класса
		for (const auto &[id, percent] : planned_skills) {
			set_skill(id, percent);
		}
		// Умения, которые есть у моба, но не прописаны в классе, получают долю other_cap_percent
		if (best_default_skill) {
			for (ESkill id : old_skills) {
				if (planned_skills.find(id) == planned_skills.end()) {
					set_skill(id, *best_default_skill);
				}
			}
		}
		// Умения, что были у моба до пересчёта и которых класс не перечисляет, поднимаются до own_min_percent,
		// если ниже. Только вверх -- и в режиме exact: это нижняя граница, а не значение. Умения из таблицы
		// класса граница не трогает: их доля -- cap_percent (#4428).
		if (best_own_min_skill) {
			for (ESkill id : old_skills) {
				if (planned_skills.find(id) != planned_skills.end()) {
					continue;
				}
				const int value = CalcMobSkill(id, level, mob_remorts, *best_own_min_skill);
				if (value > GetTrainedSkill(ch, id)) {
					SetSkill(ch, id, value);
				}
			}
		}
	}

	if (const auto mode = GroupMode(EParamGroup::kSpells, place)) {
		auto set_spell = [ch, mode](ESpell id, int charges) {
			if (charges > 0 && (*mode == EGroupMode::kExact || charges > GET_SPELL_MEM(ch, id))) {
				SET_SPELL_MEM(ch, id, charges);
			}
		};
		// Заклинания из конфига класса
		for (const auto &[id, charges] : planned_spells) {
			set_spell(id, charges);
		}
		// Заклинания, которые есть у моба, но не прописаны в классе, получают заряды other_spells
		for (ESpell id : old_spells) {
			if (planned_spells.find(id) == planned_spells.end()) {
				set_spell(id, best_default_spell);
			}
		}
	}

	// Правила чистки из <cleaning_rules>: когда все умения и заклинания уже проставлены, чтобы они
	// действовали на всех пересчитанных мобов, а не только на тех, у кого были заклинания вне класса.
	mob_classes::ApplyCleaningRules(ch, zone_vnum);
	// Флаг "есть заклинания" считаем по зарядам, когда чистка уже прошла: она может убрать все.
	ch->mob_specials.have_spell = HasAnySpellCharges(ch);

	// --- Сависы (только заданные классами) ---
	if (const auto mode = GroupMode(EParamGroup::kSavings, place)) {
		for (const auto &[id, desired] : desired_savings) {
			if (*mode == EGroupMode::kExact || desired < CalcSaving(ch, ch, id, false)) {
				ApplyDesiredSaving(ch, id, desired);
			}
		}
	}

	// --- Способности. Убирает их только данж: в обычной зоне моб не теряет того, что дал ему автор. ---
	if (GroupMode(EParamGroup::kFeats, place)) {
		for (const EFeat feat_id : configured_feats) {
			if (planned_feats.count(feat_id)) {
				ch->SetFeat(feat_id);
			} else if (place == ERecalcPlace::kDungeon) {
				ch->UnsetFeat(feat_id);
			}
		}
	}

	return true;
}

// --------------------- Пересчёт в зоне ---------------------------------------

void RecalcMobParamsInZone(int zone_vnum, int remorts, int level, int difficulty) {
	ZoneRnum zrn = GetZoneRnum(zone_vnum);
	MobRnum mrn_first = zone_table[zrn].RnumMobsLocation.first;
	MobRnum mrn_last = zone_table[zrn].RnumMobsLocation.second;

	SkippedMobsLog skipped;
	for (MobRnum mrn = mrn_first; mrn <= mrn_last; ++mrn) {
		CharData *mob = &mob_proto[mrn];
		if (!HasClassToApply(mob, PlaceOf(zone_vnum))) {
			skipped.Add(mob, PlaceOf(zone_vnum));
			continue;
		}
		ApplyMobParams(mob, zone_vnum, level, remorts, difficulty);
	}
	skipped.Write(zone_vnum);
}

// --------------------- Проставить уровни мобам ---------------------------
void SetLevelsForInstancesInZone(int zone_vnum, int set_level) {
	ZoneRnum zrn = GetZoneRnum(zone_vnum);
	MobRnum mrn_first = zone_table[zrn].RnumMobsLocation.first;
	MobRnum mrn_last = zone_table[zrn].RnumMobsLocation.second;

	for (MobRnum mrn = mrn_first; mrn <= mrn_last; ++mrn) {
		mob_proto[mrn].set_level(set_level);
	}
}

// --------------------- Комбинированный пересчёт ------------------------------
bool RecalcMobParamsInZoneWithLevel(int zone_vnum, int remorts, int set_level, int difficulty) {
	SetLevelsForInstancesInZone(zone_vnum, set_level);
	RecalcMobParamsInZone(zone_vnum, remorts, set_level, difficulty);
	return true;
}
// --------------------- Пересчёт с перезагрузкой зоны -------------------------

namespace {

// Целое число без мусора: "abc", "5x" и пустая строка -- не числа (atoi давал бы 0 или 5).
std::optional<int> ParseWholeInt(std::string text) {
	utils::Trim(text);
	int value = 0;
	const auto *first = text.data();
	const auto *last = text.data() + text.size();
	const auto [ptr, ec] = std::from_chars(first, last, value);
	if (text.empty() || ec != std::errc() || ptr != last) {
		return std::nullopt;
	}
	return value;
}

} // namespace

std::optional<RecalcZoneArgs> ParseRecalcZoneArgs(const std::vector<std::string> &args, std::string &error) {
	if (args.size() != 4) {
		error = "нужно 4 параметра: <зона> <перевоплощения> <уровень> <сложность>";
		return std::nullopt;
	}
	static const char *const kNames[] = {"зона", "перевоплощения", "уровень", "сложность"};
	int values[4];
	for (std::size_t i = 0; i < 4; ++i) {
		const auto value = ParseWholeInt(args[i]);
		if (!value) {
			error = fmt::format("параметр \"{}\" -- не число: \"{}\"", kNames[i], args[i]);
			return std::nullopt;
		}
		values[i] = *value;
	}
	RecalcZoneArgs result{values[0], values[1], values[2], values[3]};
	if (!CheckRecalcZoneArgs(result, error)) {
		return std::nullopt;
	}
	return result;
}

bool CheckRecalcZoneArgs(const RecalcZoneArgs &args, std::string &error) {
	if (!mob_limits::kRemort.Contains(args.remorts)) {
		error = fmt::format("перевоплощений должно быть от {} до {}", mob_limits::kRemort.min, mob_limits::kRemort.max);
		return false;
	}
	if (args.player_level < 1 || args.player_level > mob_limits::kLevel.max) {
		error = fmt::format("уровень должен быть от 1 до {}", mob_limits::kLevel.max);
		return false;
	}
	return true;
}

bool RecalcAndResetZone(const RecalcZoneArgs &args, std::string &error) {
	if (!CheckRecalcZoneArgs(args, error)) {
		return false;
	}
	if (args.zone_vnum < dungeons::kZoneStartDungeons) {
		error = fmt::format("пересчёт разрешён только для зон данжей, с номера {}", dungeons::kZoneStartDungeons);
		return false;
	}
	const ZoneRnum zrn = GetZoneRnum(args.zone_vnum);
	if (zrn <= 0) {
		error = fmt::format("нет зоны {}", args.zone_vnum);
		return false;
	}

	RecalcMobParamsInZoneWithLevel(args.zone_vnum, args.remorts, args.player_level, args.difficulty);

	// Мобы, которые уже стоят в зоне, остались бы со старыми параметрами до следующего сброса:
	// чистим комнаты зоны (и её виртуальную комнату) и сбрасываем зону.
	UniqueList<ZoneRnum> zone_repop_list;
	for (auto rrn = zone_table[zrn].RnumRoomsLocation.first; rrn <= zone_table[zrn].RnumRoomsLocation.second; rrn++) {
		dungeons::ClearRoom(world[rrn]);
	}
	dungeons::ClearRoom(world[zone_table[zrn].RnumRoomsLocation.second + 1]);
	zone_repop_list.push_back(zrn);
	DecayObjectsOnRepop(zone_repop_list);
	ResetZone(zrn);
	return true;
}

// --------------------- Перебалансировка обычной зоны -------------------------------

namespace {

// Моб зоны, которого можно убрать: прототип из этой зоны, и он не служит игроку (чармис, последователь).
bool IsRemovableZoneMob(const CharData *ch, ZoneRnum zrn) {
	if (!ch->IsNpc() || ch->purged() || ch->get_rnum() < 0 || mob_index[ch->get_rnum()].zone != zrn) {
		return false;
	}
	const CharData *master = ch->get_master();
	return master == nullptr || master->IsNpc();
}

} // namespace

std::optional<int> RebalanceZone(ZoneVnum zone_vnum, std::string &error) {
	if (zone_vnum >= dungeons::kZoneStartDungeons) {
		error = fmt::format("зона {} -- данж, для данжа есть пересчитатьзону", zone_vnum);
		return std::nullopt;
	}
	const ZoneRnum zrn = GetZoneRnum(zone_vnum);
	if (zrn < 0) {
		error = fmt::format("нет зоны {}", zone_vnum);
		return std::nullopt;
	}

	// Мобы зоны, где бы они ни были: ушедший из зоны остался бы со старыми параметрами и занял бы место
	// в лимите загрузки. Игроки и их чармисы остаются на месте.
	int removed = 0;
	character_list.foreach_on_copy([zrn, &removed](const CharData::shared_ptr &ch) {
		if (!IsRemovableZoneMob(ch.get(), zrn)) {
			return;
		}
		if (!ch->followers.empty() || ch->has_master()) {
			follow::DieFollower(ch.get());
		}
		if (!ch->purged()) {
			ExtractCharFromWorld(ch.get(), false);
			++removed;
		}
	});

	// Сбалансированные копии -- по нынешней таблице классов (и с новым броском отклонения).
	mob_autobalance::RebuildZone(zrn);

	UniqueList<ZoneRnum> zone_repop_list;
	zone_repop_list.push_back(zrn);
	DecayObjectsOnRepop(zone_repop_list);
	ResetZone(zrn);
	return removed;
}

void do_rebalance_zone(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/) {
	std::istringstream in(argument ? argument : "");
	std::string word;
	in >> word;
	std::string extra;
	const auto zone_vnum = word.empty() ? std::nullopt : ParseWholeInt(word);
	if (!zone_vnum || (in >> extra)) {
		SendMsgToChar("Формат: перебалансировать <зона>\r\n", ch);
		return;
	}
	std::string error;
	const auto removed = RebalanceZone(*zone_vnum, error);
	if (!removed) {
		SendMsgToChar(ch, "Зона не перебалансирована: %s.\r\n", error.c_str());
		return;
	}
	const auto &zone = zone_table[GetZoneRnum(*zone_vnum)];
	log("%s перебалансировал зону %d: убрано мобов %d.", GET_NAME(ch), *zone_vnum, *removed);
	SendMsgToChar(ch, "Зона %d перебалансирована: убрано мобов %d. %s\r\n", *zone_vnum, *removed,
		zone.autobalance
			? fmt::format("Автобаланс: перевоплощения {}..{}.", zone.autobalance_remort_min, zone.autobalance_remort_max).c_str()
			: "Автобаланс выключен: мобы загружены как в прототипах.");
}

// --------------------- Команда пересчитатьзону -------------------------------

void do_recalc_zone(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/) {
	std::vector<std::string> args;
	std::istringstream in(argument ? argument : "");
	for (std::string word; in >> word;) {
		args.push_back(word);
	}

	std::string error;
	const auto parsed = ParseRecalcZoneArgs(args, error);
	if (!parsed) {
		SendMsgToChar(ch, "Ошибка: %s.\r\nФормат: пересчитатьзону <зона> <перевоплощения> <уровень> <сложность>\r\n",
					  error.c_str());
		return;
	}
	if (!RecalcAndResetZone(*parsed, error)) {
		SendMsgToChar(ch, "Зона не пересчитана: %s.\r\n", error.c_str());
		return;
	}
	log("%s пересчитал зону %d: перевоплощения %d, уровень %d, сложность %d.", GET_NAME(ch),
		parsed->zone_vnum, parsed->remorts, parsed->player_level, parsed->difficulty);
	SendMsgToChar(ch, "Зона %d пересчитана и перезагружена.\r\n", parsed->zone_vnum);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :