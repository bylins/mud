/**
 * \file recalc_mob_params_by_vnum.cpp - a part of the Bylins engine.
 * \authors Created by Svetodar.
 * \date 10.11.2025.
 * \brief Пересчёт параметров мобов по зонам/ролям.
 **/

#include "gameplay/classes/recalc_mob_params_by_vnum.h"
#include "gameplay/classes/mob_classes_info.h"
#include "gameplay/mechanics/minions.h"
#include "engine/entities/char_data.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/magic.h"
#include "utils/utils.h"
#include "gameplay/mechanics/dungeons.h"
#include "engine/entities/mob_limits.h"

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
// difficulty двигает "уровень опыта" на 5 уровней за шаг.
// Если "уровень опыта" уехал ниже 1 ? делим итоговый опыт на (1 + underflow_steps).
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

	static constexpr int kExpLevelPerDifficulty = 5;

	const int raw_exp_level = player_level + difficulty * kExpLevelPerDifficulty;

	int underflow_levels = 0;
	int exp_level = raw_exp_level;

	if (exp_level < 1) {
		underflow_levels = 1 - exp_level;
		exp_level = 1;
	}

	// ВАЖНО: опыт считаем ровно как CalcBaseValue, но по exp_level
	int exp_value = CalcBaseValue(param_data, exp_level, remorts);

	// Если "уровень опыта" ушёл ниже 1 ? штраф делением
	if (underflow_levels > 0) {
		const int underflow_steps = (underflow_levels + (kExpLevelPerDifficulty - 1)) / kExpLevelPerDifficulty;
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
		if (FindMobClassInfoPlain(role)) {
			return true;
		}
	}
	return false;
}

// Мобы зоны, которых пересчёт пропустил: ни у одной их роли нет доступного класса. Копит их по зоне,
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

// Дышащий моб бьёт ещё и дыханием, поэтому кубики его удара в руку урезаются. Меньше одного кубика
// и одной грани не бывает: 1 * 0.8 давало 0, то есть моб совсем без урона в руку.
static int CutBreathDice(int dice) {
	return std::max(1, static_cast<int>(dice * kBreathDiceFactor));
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
bool ApplyMobParams(CharData* ch, int level, int remorts, int difficulty) {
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

	// Минимальный уровень моба: ниже 15 быть не может
	if (level < 15) {
		level = 15;
	}

	int effective_remorts = remorts;
	if (effective_remorts < 0) {
		effective_remorts = 0;
	}

	// Сложность теперь повышает УРОВЕНЬ, а не морты
	const int lvl_per_difficulty = mob_classes::GetLvlPerDifficulty();
	const int boss_add_lvl = mob_classes::GetBossAddLvl();

	int effective_level = level + difficulty * lvl_per_difficulty;

	// Если моб - босс, добавляем бонусные уровни
	if (HasRole(ch, EMobClass::kBoss)) {
		effective_level += boss_add_lvl;
	}

	// Минимальный реальный/расчётный уровень: 15
	if (effective_level < 15) {
		effective_level = 15;
	}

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

	const int calc = effective_level;      // расчётный уровень с учётом difficulty и boss_add_lvl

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

	bool is_first_role_pass = true;
	bool has_dam_n_dice = false;
	bool has_dam_s_dice = false;

	// Обходим роли
	for (int r = 0; r < role_count; ++r) {
		EMobClass role = roles[r];
		const mob_classes::MobClassInfo *info = FindMobClassInfoPlain(role);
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
		for (const auto & it : info->resists_map) {
			EResist id = it.first;
			p_data = &it.second;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kResistance.Clamp(base_value);

			if (is_first_role_pass) {
				GET_RESIST(ch, id) = base_value;
			} else {
				if (base_value > GET_RESIST(ch, id)) {
					GET_RESIST(ch, id) = base_value;
				}
			}
			applied_any = 1;
		}

		// -------- Иные резисты (MR / PR / AR) --------
		if (info->has_magic_resist) {
			p_data = &info->magic_resist;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kSpecialResist.Clamp(base_value);

			if (is_first_role_pass) {
				GET_MR(ch) = base_value;
			} else {
				if (base_value > GET_MR(ch)) {
					GET_MR(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		if (info->has_physical_resist) {
			p_data = &info->physical_resist;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kSpecialResist.Clamp(base_value);

			if (is_first_role_pass) {
				GET_PR(ch) = base_value;
			} else {
				if (base_value > GET_PR(ch)) {
					GET_PR(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		if (info->has_affect_resist) {
			p_data = &info->affect_resist;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kSpecialResist.Clamp(base_value);

			if (is_first_role_pass) {
				GET_AR(ch) = base_value;
			} else {
				if (base_value > GET_AR(ch)) {
					GET_AR(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		// -------- Прочие статы (броня / поглощение) --------
		if (info->has_armour) {
			p_data = &info->armour;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kArmour.Clamp(base_value);

			if (is_first_role_pass) {
				GET_ARMOUR(ch) = base_value;
			} else {
				if (base_value > GET_ARMOUR(ch)) {
					GET_ARMOUR(ch) = base_value;
				}
			}
			applied_any = 1;

		}

		if (info->has_absorb) {
			p_data = &info->absorb;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kAbsorb.Clamp(base_value);

			if (is_first_role_pass) {
				GET_ABSORBE(ch) = base_value;
			} else {
				if (base_value > GET_ABSORBE(ch)) {
					GET_ABSORBE(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		// -------- Кубики дамага --------
		if (info->has_dam_n_dice) {
			p_data = &info->dam_n_dice;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = std::max(1, mob_limits::kDamDiceCount.Clamp(base_value));

			if (is_first_role_pass) {
				GET_NDD(ch) = base_value;
			} else {
				if (base_value > GET_NDD(ch)) {
					GET_NDD(ch) = base_value;
				}
			}

			has_dam_n_dice = true;
			applied_any = 1;
		}

		if (info->has_dam_s_dice) {
			p_data = &info->dam_s_dice;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = std::max(1, mob_limits::kDamDiceSize.Clamp(base_value));

			if (is_first_role_pass) {
				GET_SDD(ch) = base_value;
			} else {
				if (base_value > GET_SDD(ch)) {
					GET_SDD(ch) = base_value;
				}
			}

			has_dam_s_dice = true;
			applied_any = 1;
		}

		// -------- Хитролы/удача/каст --------
		if (info->has_hitroll) {
			p_data = &info->hitroll;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kHitroll.Clamp(base_value);

			if (is_first_role_pass) {
				GET_HR(ch) = base_value;
			} else {
				if (base_value > GET_HR(ch)) {
					GET_HR(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		if (info->has_damroll) {
			p_data = &info->damroll;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kDamroll.Clamp(base_value);

			if (is_first_role_pass) {
				GET_DR(ch) = base_value;
			} else {
				if (base_value > GET_DR(ch)) {
					GET_DR(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		if (info->has_morale) {
			p_data = &info->morale;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kMorale.Clamp(base_value);

			if (is_first_role_pass) {
				GET_MORALE(ch) = base_value;
			} else {
				if (base_value > GET_MORALE(ch)) {
					GET_MORALE(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		if (info->has_initiative) {
			p_data = &info->initiative;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kInitiative.Clamp(base_value);

			if (is_first_role_pass) {
				GET_INITIATIVE(ch) = base_value;
			} else {
				if (base_value > GET_INITIATIVE(ch)) {
					GET_INITIATIVE(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		if (info->has_cast_success) {
			p_data = &info->cast_success;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kCastSuccess.Clamp(base_value);

			if (is_first_role_pass) {
				GET_CAST_SUCCESS(ch) = base_value;
			} else {
				if (base_value > GET_CAST_SUCCESS(ch)) {
					GET_CAST_SUCCESS(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		// -------- HP / размер / exp / шанс применения умений --------

		if (info->has_hit_points) {
			p_data = &info->hit_points;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = std::max(1, mob_limits::kHpBonus.Clamp(base_value));

			if (is_first_role_pass) {
				ch->set_hit(base_value);
			} else {
				if (base_value > ch->get_hit()) {
					ch->set_hit(base_value);
				}
			}
			applied_any = 1;
		}

		if (info->has_size) {
			p_data = &info->size;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kSize.Clamp(base_value);

			if (is_first_role_pass) {
				GET_SIZE(ch) = static_cast<sbyte>(base_value);
			} else {
				if (base_value > GET_SIZE(ch)) {
					GET_SIZE(ch) = static_cast<sbyte>(base_value);
				}
			}
			applied_any = 1;
		}


		if (info->has_exp) {
			p_data = &info->exp;

			int exp_value = CalcExpValue(p_data, player_level_for_exp, difficulty, effective_remorts);
			exp_value = ApplyDeviation(p_data, exp_value);
			exp_value = std::max(0, exp_value);

			if (is_first_role_pass) {
				ch->set_exp(exp_value);
			} else {
				if ((long)exp_value > ch->get_exp()) {
					ch->set_exp(exp_value);
				}
			}
			applied_any = 1;
		}


		if (info->has_likes_work) {
			p_data = &info->likes_work;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kLikeWork.Clamp(base_value);

			if (is_first_role_pass) {
				GET_LIKES(ch) = base_value;
			} else {
				if (base_value > GET_LIKES(ch)) {
					GET_LIKES(ch) = base_value;
				}
			}
			applied_any = 1;
		}

		// -------- Добавочные phys / spell дамаг --------

		if (info->has_phys_damage) {
			p_data = &info->phys_damage;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kDamagePercent.Clamp(base_value);

			if (is_first_role_pass) {
				ch->add_abils.percent_physdam_add = base_value;
			} else {
				if (base_value > ch->add_abils.percent_physdam_add) {
					ch->add_abils.percent_physdam_add = base_value;
				}
			}
			applied_any = 1;
		}

		if (info->has_spell_power) {
			p_data = &info->spell_power;

			int base_value = CalcBaseValue(p_data, calc, effective_remorts);
			base_value = ApplyDeviation(p_data, base_value);
			base_value = mob_limits::kDamagePercent.Clamp(base_value);

			if (is_first_role_pass) {
				ch->add_abils.percent_spellpower_add = base_value;
			} else {
				if (base_value > ch->add_abils.percent_spellpower_add) {
					ch->add_abils.percent_spellpower_add = base_value;
				}
			}
			applied_any = 1;
		}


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
		is_first_role_pass = false;
	}

	// Дышащему мобу кубики урезаем один раз, когда лучшие по всем ролям уже выбраны. Внутри цикла
	// урезание копилось (0.8 -> 0.64 -> ...), и следующая роль сравнивала себя с уже урезанным значением.
	if (is_breathing) {
		if (has_dam_n_dice) {
			GET_NDD(ch) = CutBreathDice(GET_NDD(ch));
		}
		if (has_dam_s_dice) {
			GET_SDD(ch) = CutBreathDice(GET_SDD(ch));
		}
	}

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
	//Лимитируем точку, ибо овер
			if (id == ESkill::kPunctual) {
				SetSkill(ch, ESkill::kPunctual, 10);
			}
		}
	}

	// Проставляем заклинания из конфига класса
	if (!planned_spells.empty()) {
		ch->mob_specials.have_spell = true;
		for (const auto &kv : planned_spells) {
			SET_SPELL_MEM(ch, kv.first, kv.second);
		}
	}

	// Применяем значения по умолчанию для заклинаний, которые есть у моба, но не прописаны в классе
	if (best_default_spell > 0) {
		for (ESpell id : old_spells) {
			if (planned_spells.find(id) != planned_spells.end()) {
				continue;
			}
			ch->mob_specials.have_spell = true;
			SET_SPELL_MEM(ch, id, best_default_spell);
	//Нахрен убираем длитхолд, потому что это хуйня - 7 раундов в холде = 100% смерть
			SET_SPELL_MEM(ch, ESpell::kPowerHold, 0);
	//Если есть у моба холд - отключаем остальные стан-умения, ибо слишком жирно
			if (GET_SPELL_MEM(ch, ESpell::kHold) ||
				GET_SPELL_MEM(ch, ESpell::kMassHold) >= 1) {
				SetSkill(ch, ESkill::kHammer, 0);
				SetSkill(ch, ESkill::kOverwhelm, 0);
				SetSkill(ch, ESkill::kChopoff, 0);
				SetSkill(ch, ESkill::kBash, 0);
				}
	//Если есть у моба группхил - убираем остальные хилы, ибо слишком жирно
			if (GET_SPELL_MEM(ch, ESpell::kGroupHeal)) {
				SET_SPELL_MEM(ch, ESpell::kGreatHeal, 0);
				SET_SPELL_MEM(ch, ESpell::kHeal, 0);
				SET_SPELL_MEM(ch, ESpell::kCureCritic, 0);
				SET_SPELL_MEM(ch, ESpell::kCureLight, 0);
			}
		}
	}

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
		ApplyMobParams(mob, level, remorts, difficulty);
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
// --------------------- Команда recalc_zone -----------------------------------

void DGRecalcZone(const char *argument) {
	constexpr size_t kBuf = 256;

	char arg1[kBuf]{}; // zone_vnum
	char arg2[kBuf]{}; // remorts
	char arg3[kBuf]{}; // player_level
	char arg4[kBuf]{}; // difficulty

	// <zone_vnum> <remorts> <player_level> <difficulty>
	argument = three_arguments(argument, arg1, arg2, arg3);
	one_argument(argument, arg4);


	const int zone_vnum		= atoi(arg1);
	const int remorts		= atoi(arg2);
	const int player_level  = atoi(arg3);
	const int difficulty    = atoi(arg4);

	if (zone_vnum < dungeons::kZoneStartDungeons) {
		mudlog("Ошибка: перерасчёт разрешён только для зон с vnum >= 30000.\r\n");
		return;
	}

	RecalcMobParamsInZoneWithLevel(zone_vnum, remorts, player_level, difficulty);
//		zone_vnum, remorts, player_level, difficulty, added_level_by_difficulty);

}

void do_recalc_zone(CharData *ch, char *argument, int /*cmd*/, int /*subcmd*/) {
	constexpr size_t kBuf = 256;
	char arg1[kBuf]{}; // zone_vnum
	char arg2[kBuf]{}; // remorts
	char arg3[kBuf]{}; // player_level
	char arg4[kBuf]{}; // difficulty
	std::string full_arg{argument};
	// <zone_vnum> <remorts> <player_level> <difficulty>
	argument = three_arguments(argument, arg1, arg2, arg3);
	one_argument(argument, arg4);
	
	if (!*arg1 || !*arg2 || !*arg3 || !*arg4) {
		SendMsgToChar(ch,
			"Usage: recalc_zone <zone_vnum> <remorts> <player_level> <difficulty>\r\n");
		return;
	}
	DGRecalcZone(full_arg.c_str());
	SendMsgToChar(ch, "Zone recalc done. %s", full_arg.c_str());
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :