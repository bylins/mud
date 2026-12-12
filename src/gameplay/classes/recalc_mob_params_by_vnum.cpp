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

#include <charconv>
#include <map>
#include <sstream>
#include <optional>
#include <set>
#include <string>
#include <vector>

static constexpr int kWorstPossibleSaving = 300;
static constexpr double kBreathDiceFactor = 0.8;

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

// Заполняет массив ролей, возвращает количество в *count
static void EnumRoles(const CharData* ch, EMobClass* roles, int* count) {
	*count = 0;

	for (int role_index = (int)EMobClass::kBoss; role_index < (int)EMobClass::kTotal; ++role_index) {
		auto role = (EMobClass)role_index;
		if (HasRole(ch, role)) {
			roles[*count] = role;
			(*count)++;
			if (*count >= MOB_ROLE_COUNT) {
				break;
			}
		}
	}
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

// Расчёт базового значения проставляемого параметра
static int CalcBaseValue(const mob_classes::MobClassInfo::ParametersData *param_data, int level, int remorts) {
	if (level < 1) level = 1;

	int threshold = param_data->threshold_mort;
	if (threshold < 0) threshold = 0;

	const int low_morts  = std::min(remorts, threshold);
	const int high_morts = std::max(0, remorts - threshold);

	const double inc_sum =
		(double)param_data->low_increment * (double)low_morts +
		(double)param_data->increment      * (double)high_morts;

	const double scale = (double)level / 30.0;

	const double raw =
		((double)param_data->base + inc_sum) * scale;

	return (int)std::lround(raw);
}

// Опыт считается как обычный параметр (как CalcBaseValue),
// но по уровню игрока, а не по уровню моба.
// difficulty двигает "уровень опыта" на столько же уровней за шаг, на сколько и уровень моба
// (lvl_per_dungeon_difficulty из mob_classes.xml): иначе опыт перестаёт соответствовать силе моба.
// Вне данжа сложности нет: туда передаётся 0.
// Если "уровень опыта" уехал ниже 1 -- делим итоговый опыт на (1 + underflow_steps).
//
static int CalcExpValue(const mob_classes::MobClassInfo::ParametersData *param_data,
						int player_level,
						int difficulty,
						int remorts) {
	if (!param_data) {
		return 0;
	}

	if (player_level < 1) player_level = 1;
	if (remorts < 0) remorts = 0;

	const int lvl_per_difficulty = mob_classes::GetLvlPerDungeonDifficulty();
	const int raw_exp_level = player_level + difficulty * lvl_per_difficulty;

	int underflow_levels = 0;
	int exp_level = raw_exp_level;

	if (exp_level < 1) {
		underflow_levels = 1 - exp_level;
		exp_level = 1;
	}

	// ВАЖНО: опыт считаем ровно как CalcBaseValue, но по exp_level
	int exp_value = CalcBaseValue(param_data, exp_level, remorts);

	// Если "уровень опыта" ушёл ниже 1 -- штраф делением. Ниже 1 он уходит только при
	// lvl_per_difficulty > 0, так что делить на ноль здесь не придётся.
	if (underflow_levels > 0) {
		const int underflow_steps = (underflow_levels + (lvl_per_difficulty - 1)) / lvl_per_difficulty;
		const int divisor = 1 + underflow_steps;

		exp_value = exp_value / divisor;
	}

	return exp_value;
}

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

// Роли, с которыми моб будет пересчитан: его собственные, разбойник при стабе, треш при пустом списке.
// Ничего не меняет -- ApplyMobParams проставляет эти роли сам, уже после проверки, что есть по чему считать.
static std::vector<EMobClass> RolesToApply(const CharData *ch) {
	std::vector<EMobClass> roles;
	for (int role_index = (int)EMobClass::kBoss; role_index < (int)EMobClass::kTotal; ++role_index) {
		const auto role = (EMobClass)role_index;
		if (HasRole(ch, role) || (role == EMobClass::kRogue && GetSkill(ch, ESkill::kBackstab) > 0)) {
			roles.push_back(role);
		}
	}
	if (roles.empty()) {
		roles.push_back(EMobClass::kTrash);
	}
	return roles;
}

// Есть ли хоть у одной роли моба доступный класс. Без него пересчитывать моба не по чему.
static bool HasClassToApply(const CharData *ch) {
	for (const auto role : RolesToApply(ch)) {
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
	void Add(const CharData *ch) {
		++count_;
		if (vnums_.size() < kMaxVnums) {
			vnums_.push_back(ch->get_rnum() >= 0 ? GET_MOB_VNUM(ch) : -1);
		}
		for (const auto role : RolesToApply(ch)) {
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

// Ставит мобу лучшее значение, если его задала хоть одна роль. Иначе у моба остаётся своё.
template<typename T>
static void ApplyBest(const BestValue &best, T &field) {
	if (best.IsSet()) {
		field = static_cast<T>(best.Get());
	}
}

// Лучшие по всем ролям значения параметров. Сначала обходим все роли и выбираем, потом ставим
// мобу. Старое значение моба в выборе не участвует: иначе автор зоны мог бы незаметно поднять
// параметр выше того, что класс даёт на этом уровне.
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
	BestValue morale;
	BestValue initiative;
	BestValue cast_success;
	BestValue hit_points;
	BestValue size;
	BestValue exp;
	BestValue likes_work;
	BestValue phys_damage;
	BestValue spell_power;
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

static int BaseStatIndex(EBaseStat stat) {
	switch (stat) {
	case EBaseStat::kStr: return 0;
	case EBaseStat::kDex: return 1;
	case EBaseStat::kCon: return 2;
	case EBaseStat::kWis: return 3;
	case EBaseStat::kInt: return 4;
	case EBaseStat::kCha: return 5;
	default: return -1;
	}
}

static EBaseStat BaseStatByIndex(int idx) {
	static constexpr EBaseStat kOrder[6] = {
		EBaseStat::kStr, EBaseStat::kDex, EBaseStat::kCon,
		EBaseStat::kWis, EBaseStat::kInt, EBaseStat::kCha
	};
	if (idx < 0 || idx >= 6) {
		return EBaseStat::kStr; // не должно случаться
	}
	return kOrder[idx];
}


// ------------------------ Основное применение к одному мобу ------------------
//
// Возвращает true, если хоть что-то было применено.
//
bool ApplyMobParams(CharData* ch, ZoneVnum zone_vnum, int level, int remorts, int difficulty) {
	if (!ch || !ch->IsNpc() || IsCharmice(ch)) {
		return false;
	}

	// Ни одного класса для ролей моба (файла нет, класс выключен): пересчёт снял бы флаги, стёр
	// умения и заклинания и выставил худшие спасброски, ничего не дав взамен. Моба не трогаем.
	// В лог пишет RecalcMobParamsInZone, одной строкой на зону.
	if (!HasClassToApply(ch)) {
		return false;
	}

	// Уровень игрока для расчёта опыта (НЕ зависит от минимального уровня моба)
	int player_level_for_exp = level;
	if (player_level_for_exp < 1) {
		player_level_for_exp = 1;
	}

	const bool in_dungeon = zone_vnum >= dungeons::kZoneStartDungeons;

	// Минимальный уровень моба в данже: ниже 15 быть не может. В обычной зоне моб с автобалансом
	// остаётся на уровне, который дал ему автор.
	if (in_dungeon && level < 15) {
		level = 15;
	}

	int effective_remorts = remorts;
	if (effective_remorts < 0) {
		effective_remorts = 0;
	}

	// Сложность есть только у данжа: в обычной зоне её нет, даже если её передали.
	const int dungeon_difficulty = in_dungeon ? difficulty : 0;

	// Уровень моба растёт от перевоплощений и от сложности данжа.
	const int boss_add_lvl = mob_classes::GetBossAddLvl();
	int effective_level = level
		+ effective_remorts * mob_classes::GetRemortWeightInLevels()
		+ dungeon_difficulty * mob_classes::GetLvlPerDungeonDifficulty();

	// Если моб - босс, добавляем бонусные уровни
	if (HasRole(ch, EMobClass::kBoss)) {
		effective_level += boss_add_lvl;
	}

	// Минимальный реальный/расчётный уровень в данже: 15. Вне данжа -- хотя бы 1.
	effective_level = std::max(effective_level, in_dungeon ? 15 : 1);

	ch->set_level(effective_level);

	// Количество дополнительных атак
	ch->mob_specials.extra_attack = 1;

	// Замакс делаем большой
	ch->mob_specials.MaxFactor = 100;

	// Проверяем бризит ли моб
	bool is_breathing = false;
	if (ch->IsFlagged(EMobFlag::kFireBreath) ||
		ch->IsFlagged(EMobFlag::kGasBreath) ||
		ch->IsFlagged(EMobFlag::kFrostBreath) ||
		ch->IsFlagged(EMobFlag::kAcidBreath) ||
		ch->IsFlagged(EMobFlag::kLightingBreath)) {
		is_breathing = true;
	}

	// --- Сохранить текущие идентификаторы навыков/заклинаний (чтобы мы могли их сохранить и применить значения по умолчанию, если они не указаны в конфиге). ---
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

	// Очищаем ненужные флаги и аффекты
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

	const int calc = effective_level;      // расчётный уровень с учётом перевоплощений, сложности данжа и бонуса босса

	GET_ABSORBE(ch) = 0;
	GET_ARMOUR(ch) = 0;
	GET_INITIATIVE(ch) = 0;

	// Если есть стаб - проставляем роль разбойника
	if (GetSkill(ch, ESkill::kBackstab) > 0) {
		ch->set_role(RoleBit(EMobClass::kRogue), true);
	}

	// Если ролей нет - реально проставляем kTrash
	EnsureTrashRole(ch);

	// Собираем роли в статический массив
	EMobClass roles[MOB_ROLE_COUNT];
	int role_count = 0;
	EnumRoles(ch, roles, &role_count);

	if (role_count == 0) {
		return false;
	}

	int applied_any = 0;

	// desired = ИТОГОВЫЕ ("полные") сейвы из конфига. Спасбросок, который не задал ни один класс,
	// остаётся мобу как есть: без этого он получал бы kWorstPossibleSaving.
	int desired_will = kWorstPossibleSaving;
	int desired_crit = kWorstPossibleSaving;
	int desired_stab = kWorstPossibleSaving;
	int desired_refl = kWorstPossibleSaving;
	bool has_will = false;
	bool has_crit = false;
	bool has_stab = false;
	bool has_refl = false;

	int best_base[6];
	int has_base[6];
	for (int i = 0; i < 6; ++i) {
		best_base[i] = 0;
		has_base[i] = 0;
	}

	// --- План финальных навыков/заклинаний: выбираем лучшие (максимальные) из всех ролей ---
	std::map<ESkill, int> planned_skills;
	std::map<ESpell, int> planned_spells;
	std::unordered_map<EFeat, bool> planned_feats;
	std::unordered_map<EFeat, bool> configured_feats;

	int best_default_skill = 0;
	int best_default_spell = 0;

	BestParams best;

	// Значение параметра по классу роли, обрезанное пределами моба.
	auto calc_param = [calc, effective_remorts](const mob_classes::MobClassInfo::ParametersData &data,
												 const mob_limits::Range &range) {
		return range.Clamp(ApplyDeviation(&data, CalcBaseValue(&data, calc, effective_remorts)));
	};
	// Предлагает значение роли, если её класс параметр задаёт.
	auto offer = [&calc_param, &applied_any](bool configured,
											   const mob_classes::MobClassInfo::ParametersData &data,
											   const mob_limits::Range &range,
											   BestValue &best_value) {
		if (configured) {
			best_value.Offer(calc_param(data, range));
			applied_any = 1;
		}
	};

	// Обходим роли
	for (int r = 0; r < role_count; ++r) {
		EMobClass role = roles[r];
		const mob_classes::MobClassInfo *info = FindMobClassForRole(role);
		if (!info) {
			continue;
		}

		const mob_classes::MobClassInfo::ParametersData *p_data;

		// -------- Базовые статы --------
		for (const auto & it : info->base_stats_map) {
			EBaseStat id = it.first;
			p_data = &it.second;

			int v = CalcBaseValue(p_data, calc, effective_remorts);
			v = ApplyDeviation(p_data, v);
			v = std::max(0, v);

			int idx = BaseStatIndex(id);
			if (idx >= 0) {
				if (!has_base[idx] || v > best_base[idx]) {
					best_base[idx] = v;
					has_base[idx] = 1;
				}
				applied_any = 1;
			}
		}


		// -------- Сависы --------
		for (const auto & it : info->savings_map) {
			ESaving id = it.first;
			p_data = &it.second;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);

			// берём лучший, то есть минимальный
			switch (id) {
			case ESaving::kWill:
				if (base_value < desired_will) { desired_will = base_value; }
				has_will = true;
				applied_any = 1;
				break;
			case ESaving::kCritical:
				if (base_value < desired_crit) { desired_crit = base_value; }
				has_crit = true;
				applied_any = 1;
				break;
			case ESaving::kStability:
				if (base_value < desired_stab) { desired_stab = base_value; }
				has_stab = true;
				applied_any = 1;
				break;
			case ESaving::kReflex:
				if (base_value < desired_refl) { desired_refl = base_value; }
				has_refl = true;
				applied_any = 1;
				break;
			default:
				break;
			}
		}

		// -------- Резисты --------
		for (const auto &it : info->resists_map) {
			best.resists[it.first].Offer(calc_param(it.second, mob_limits::kResistance));
			applied_any = 1;
		}

		// -------- Иные резисты (MR / PR / AR), броня, поглощение --------
		offer(info->has_magic_resist, info->magic_resist, mob_limits::kSpecialResist, best.magic_resist);
		offer(info->has_physical_resist, info->physical_resist, mob_limits::kSpecialResist, best.physical_resist);
		offer(info->has_affect_resist, info->affect_resist, mob_limits::kSpecialResist, best.affect_resist);
		offer(info->has_armour, info->armour, mob_limits::kArmour, best.armour);
		offer(info->has_absorb, info->absorb, mob_limits::kAbsorb, best.absorb);

		// -------- Кубики дамага --------
		offer(info->has_dam_n_dice, info->dam_n_dice, AtLeastOne(mob_limits::kDamDiceCount), best.dam_n_dice);
		offer(info->has_dam_s_dice, info->dam_s_dice, AtLeastOne(mob_limits::kDamDiceSize), best.dam_s_dice);

		// -------- Хитролы/удача/каст --------
		offer(info->has_hitroll, info->hitroll, mob_limits::kHitroll, best.hitroll);
		offer(info->has_damroll, info->damroll, mob_limits::kDamroll, best.damroll);
		offer(info->has_morale, info->morale, mob_limits::kMorale, best.morale);
		offer(info->has_initiative, info->initiative, mob_limits::kInitiative, best.initiative);
		offer(info->has_cast_success, info->cast_success, mob_limits::kCastSuccess, best.cast_success);

		// -------- HP / размер / exp / шанс применения умений --------
		offer(info->has_hit_points, info->hit_points, AtLeastOne(mob_limits::kHpBonus), best.hit_points);
		offer(info->has_size, info->size, mob_limits::kSize, best.size);
		if (info->has_exp) {
			// Опыт считается по уровню игрока, а не моба.
			const int exp_value = CalcExpValue(&info->exp, player_level_for_exp, dungeon_difficulty, effective_remorts);
			best.exp.Offer(std::max(0, ApplyDeviation(&info->exp, exp_value)));
			applied_any = 1;
		}
		offer(info->has_likes_work, info->likes_work, mob_limits::kLikeWork, best.likes_work);

		// -------- Добавочные phys / spell дамаг --------
		offer(info->has_phys_damage, info->phys_damage, mob_limits::kDamagePercent, best.phys_damage);
		offer(info->has_spell_power, info->spell_power, mob_limits::kDamagePercent, best.spell_power);

		// -------- Умения (планируемые) --------

		// Значения умения по умолчанию (kUndefined) для данной роли
		auto def_skill_it = info->mob_skills_map.find(ESkill::kUndefined);
		if (def_skill_it != info->mob_skills_map.end()) {
			const auto *p = &def_skill_it->second;
			int dv = CalcBaseValue(p, calc, effective_remorts);
			dv = ApplyDeviation(p, dv);
			dv = std::max(0, dv);

			if (dv > best_default_skill) {
				best_default_skill = dv;
			}
		}

		for (const auto & it : info->mob_skills_map) {
			ESkill id = it.first;

			if (id == ESkill::kUndefined) {
				continue; // служебное: дефолт
			}

			p_data = &it.second;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = std::max(0, base_value);

			if (base_value > 0) {
				auto pit = planned_skills.find(id);
				if (pit == planned_skills.end() || base_value > pit->second) {
					planned_skills[id] = base_value; // берём лучший по ролям
				}
				applied_any = 1;
			}
		}

		// ------- Заклинания (планируемые) --------

		// Значения заклинания по умолчанию (kUndefined) для данной роли
		auto def_spell_it = info->mob_spells_map.find(ESpell::kUndefined);
		if (def_spell_it != info->mob_spells_map.end()) {
			const auto *p = &def_spell_it->second;
			int dv = CalcBaseValue(p, calc, effective_remorts);
			dv = ApplyDeviation(p, dv);
			dv = mob_limits::kSpellCharges.Clamp(dv);

			if (dv > best_default_spell) {
				best_default_spell = dv;
			}
		}

		for (const auto & it : info->mob_spells_map) {
			ESpell spell_id = it.first;

			if (spell_id == ESpell::kUndefined) {
				continue; // служебное: дефолт
			}

			p_data = &it.second;

			int charges = CalcBaseValue(p_data, calc, effective_remorts);
			charges = ApplyDeviation(p_data, charges);
			charges = mob_limits::kSpellCharges.Clamp(charges);

			if (charges > 0) {
				auto pit = planned_spells.find(spell_id);
				if (pit == planned_spells.end() || charges > pit->second) {
					planned_spells[spell_id] = charges; // берём лучший по ролям
				}
				applied_any = 1;
			}
		}

		for (const auto &feat_pair : info->mob_feats_map) {
			const EFeat feat_id = feat_pair.first;
			const int threshold_mort = feat_pair.second;

			configured_feats[feat_id] = true;

			if (effective_remorts >= threshold_mort) {
				planned_feats[feat_id] = true;
			}
		}
	}

	// --- Проставляем лучшие по всем ролям значения ---
	for (const auto &[id, value] : best.resists) {
		GET_RESIST(ch, id) = value.Get();
	}
	ApplyBest(best.magic_resist, GET_MR(ch));
	ApplyBest(best.physical_resist, GET_PR(ch));
	ApplyBest(best.affect_resist, GET_AR(ch));
	ApplyBest(best.armour, GET_ARMOUR(ch));
	ApplyBest(best.absorb, GET_ABSORBE(ch));
	// Дышащему мобу кубики урезаем один раз, когда лучшие по всем ролям уже выбраны.
	if (best.dam_n_dice.IsSet()) {
		GET_NDD(ch) = is_breathing ? CutBreathDice(best.dam_n_dice.Get()) : best.dam_n_dice.Get();
	}
	if (best.dam_s_dice.IsSet()) {
		GET_SDD(ch) = is_breathing ? CutBreathDice(best.dam_s_dice.Get()) : best.dam_s_dice.Get();
	}
	ApplyBest(best.hitroll, GET_HR(ch));
	ApplyBest(best.damroll, GET_DR(ch));
	ApplyBest(best.morale, GET_MORALE(ch));
	ApplyBest(best.initiative, GET_INITIATIVE(ch));
	ApplyBest(best.cast_success, GET_CAST_SUCCESS(ch));
	if (best.hit_points.IsSet()) {
		ch->set_hit(best.hit_points.Get());
	}
	ApplyBest(best.size, GET_SIZE(ch));
	// Опыт за моба по классу (kExp) -- только в данже. Опыт -- отдельная величина, не боевой параметр:
	// в обычной зоне его задаёт автор зоны, и пересчёт по классам его не трогает.
	if (best.exp.IsSet() && in_dungeon) {
		ch->set_exp(best.exp.Get());
	}
	ApplyBest(best.likes_work, GET_LIKES(ch));
	ApplyBest(best.phys_damage, ch->add_abils.percent_physdam_add);
	ApplyBest(best.spell_power, ch->add_abils.percent_spellpower_add);

	// --- Проставляем умения и заклинания ---
	// Сначала затираем, чтобы была возможность проставить нужные значения тем умениям/заклинаниям, которые прописаны мобу, но не прописаны классу
	ch->clear_skills();
	RemoveAllMobSpells(ch);

	// Проставляем умения из конфига класса
	for (const auto &key_value : planned_skills) {
		SetSkill(ch, key_value.first, key_value.second);
	}

	// Применяем значения по умолчанию для умений, которые есть у моба, но не прописаны в классе
	if (best_default_skill > 0) {
		for (ESkill id : old_skills) {
			if (planned_skills.find(id) != planned_skills.end()) {
				continue;
			}
			SetSkill(ch, id, best_default_skill);
		}
	}

	// Проставляем заклинания из конфига класса
	for (const auto &kv : planned_spells) {
		SET_SPELL_MEM(ch, kv.first, kv.second);
	}

	// Применяем значения по умолчанию для заклинаний, которые есть у моба, но не прописаны в классе
	if (best_default_spell > 0) {
		for (ESpell id : old_spells) {
			if (planned_spells.find(id) != planned_spells.end()) {
				continue;
			}
			SET_SPELL_MEM(ch, id, best_default_spell);
		}
	}

	// Правила чистки из <cleaning_rules>: когда все умения и заклинания уже проставлены, чтобы они
	// действовали на всех пересчитанных мобов, а не только на тех, у кого были заклинания вне класса.
	mob_classes::ApplyCleaningRules(ch, zone_vnum);
	// Флаг "есть заклинания" считаем по зарядам, когда чистка уже прошла: она может убрать все.
	ch->mob_specials.have_spell = HasAnySpellCharges(ch);

	for (int i = 0; i < 6; ++i) {
		if (has_base[i]) {
			ApplyBaseStatToChar(ch, BaseStatByIndex(i), best_base[i]);
		}
	}

	// --- Применяем окончательные сависы (только заданные классами) ---
	if (has_will) {
		ApplyDesiredSaving(ch, ESaving::kWill, desired_will);
	}
	if (has_crit) {
		ApplyDesiredSaving(ch, ESaving::kCritical, desired_crit);
	}
	if (has_stab) {
		ApplyDesiredSaving(ch, ESaving::kStability, desired_stab);
	}
	if (has_refl) {
		ApplyDesiredSaving(ch, ESaving::kReflex, desired_refl);
	}

	// --- Проставляем окончательные способности ---
	for (const auto &feat_pair : configured_feats) {
		const EFeat feat_id = feat_pair.first;

		const bool should_have_feat =
			(planned_feats.find(feat_id) != planned_feats.end() && planned_feats[feat_id]);

		if (should_have_feat) {
			ch->SetFeat(feat_id);
		} else {
			ch->UnsetFeat(feat_id);
		}
	}


	return applied_any != 0;
}

// --------------------- Пересчёт в зоне ---------------------------------------

void RecalcMobParamsInZone(int zone_vnum, int remorts, int level, int difficulty) {
	ZoneRnum zrn = GetZoneRnum(zone_vnum);
	MobRnum mrn_first = zone_table[zrn].RnumMobsLocation.first;
	MobRnum mrn_last = zone_table[zrn].RnumMobsLocation.second;

	SkippedMobsLog skipped;
	for (MobRnum mrn = mrn_first; mrn <= mrn_last; ++mrn) {
		CharData *mob = &mob_proto[mrn];
		if (!HasClassToApply(mob)) {
			skipped.Add(mob);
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
	if (!mob_limits::kRemort.Contains(result.remorts)) {
		error = fmt::format("перевоплощений должно быть от {} до {}", mob_limits::kRemort.min, mob_limits::kRemort.max);
		return std::nullopt;
	}
	if (result.player_level < 1 || result.player_level > mob_limits::kLevel.max) {
		error = fmt::format("уровень должен быть от 1 до {}", mob_limits::kLevel.max);
		return std::nullopt;
	}
	return result;
}

bool RecalcAndResetZone(const RecalcZoneArgs &args, std::string &error) {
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