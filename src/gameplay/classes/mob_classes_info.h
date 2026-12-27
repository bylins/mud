/**
* \file mob_classes_info.h - a part of the Bylins engine.
 * \authors Created by Svetodar.
 * \date 25.11.2025.
 * \brief Brief description.
 * \details Detailed description.
 */

#ifndef BYLINS_MOB_CLASSES_INFO_H
#define BYLINS_MOB_CLASSES_INFO_H

#include "engine/boot/cfg_manager.h"
#include "classes_constants.h"
#include "gameplay/abilities/feats.h"
#include "gameplay/magic/spells.h"
#include "gameplay/skills/skills.h"
#include "engine/structs/info_container.h"
#include "utils/grammar/cases.h"

#include <optional>
#include <string>
#include <vector>

enum class EBaseStat;

// Уровень, по которому считаются умения и защиты персонажа (стаб, пинок, сбивание, яд, крит, попадание,
// блинк, уклонение и т.п.). Игроку -- его настоящий уровень. Мобу -- эффективный: уровень + перевоплощения
// * remort_weight_in_levels из mob_classes.xml. Сбалансированный моб стоит на уровне не выше 30, и сильнее
// его делают перевоплощения зоны -- без них его умения ослабли бы вместе с уровнем.
int GetEffectiveLevel(const CharData *ch);

// Доступный класс моба по русскому или английскому названию; нет такого -- nullopt. kUndefined -- настоящий
// класс (запасной для ролей без своего класса), поэтому "не найдено" им не обозначается.
std::optional<EMobClass> FindAvailableMobClassId(const CharData *ch, const std::string &mob_class_name);

namespace mob_classes {

// Глобальные параметры пересчёта мобов, раздел <global_vars> в mob_classes.xml.

// Последний "низкий" уровень: до него включительно параметры растут по низким прибавкам, выше -- по высоким.
int GetLowLevelThreshold();
// Сколько перевоплощений добавляет одна ступень сложности данжа.
int GetRemortsPerDungeonDifficulty();
// Сколько перевоплощений дополнительно получает моб с ролью kBoss.
int GetBossAddRemorts();
// Сколько уровней стоит одно перевоплощение в эффективном уровне моба.
double GetRemortWeightInLevels();

// Эффективный уровень моба: уровень + перевоплощения * GetRemortWeightInLevels(). По нему моб получает
// способности (<feats>), а не по одному уровню или одним перевоплощениям.
int CalcEffectiveLevel(int level, int remorts);

// Группы параметров класса -- разделы <mobclass> с тем же именем.
enum class EParamGroup {
    kBaseStats,         // <base_stats>
    kSavings,           // <savings>
    kResistances,       // <resistances>
    kNpcResistances,    // <npc_resistances>: MR, PR, AR
    kCombatStats,       // <combat_stats>
    kSkills,            // <skills>
    kSpells,            // <spells>
    kFeats,             // <feats>
    kHealEfficiency,    // <heal_efficiency>: эффективность входящего исцеления (issue #4486)
};

// Как пересчёт ставит значение группы.
enum class EGroupMode {
    kFloor,     // не хуже таблицы: своё значение моба остаётся, если оно лучше
    kExact,     // ровно по таблице (с отклонением)
};

// Режим группы в обычной зоне (автобаланс), раздел <regular_zone_groups>. Группы, которой там нет, пересчёт
// в обычной зоне не трогает: nullopt. В данже пересчитываются все группы, ровно по таблице.
std::optional<EGroupMode> GetRegularZoneGroupMode(EParamGroup group);

// Загрузчик mob_classes.xml. В редакторе Ведун -- набор "mobclass": разделы корня (global_vars,
// regular_zone_groups, cleaning_rules) и классы <mobclass>.
// Имена групп (<regular_zone_groups>) и боевых параметров (<combat_stats>) -- для списков редактора Ведун.
std::vector<std::string> ParamGroupNames();
std::vector<std::string> CombatStatNames();

class MobClassesLoader : virtual public cfg_manager::IEditableCfgLoader {
public:
    void Load(parser_wrapper::DataNode data) final;
    void Reload(parser_wrapper::DataNode data) final;

    [[nodiscard]] std::string EditableWhat() const final { return "mobclass"; }
    [[nodiscard]] std::vector<cfg_manager::EditableElement> ListElements() const final;
    [[nodiscard]] cfg_manager::ValidationResult Validate(parser_wrapper::DataNode &doc) const final;
    [[nodiscard]] parser_wrapper::DataNode FindElementNode(
        parser_wrapper::DataNode root, const std::string &id) const final;
    [[nodiscard]] std::string CanonicalElementId(const std::string &id) const final;
    [[nodiscard]] parser_wrapper::DataNode CreateElementNode(
        parser_wrapper::DataNode root, const std::string &id) const final;
};

class MobClassInfo : public info_container::BaseItem<EMobClass> {
public:
    MobClassInfo() = default;
    MobClassInfo(EMobClass id, EItemMode mode) : BaseItem<EMobClass>(id, mode) {}

    std::string name{"!undefined!"};
    std::string eng_name{"!error"};

    [[nodiscard]] const char *GetName() const { return name.c_str(); }
    [[nodiscard]] const char *GetAbbr() const { return eng_name.c_str(); }
    void Print(CharData *ch, std::ostringstream &buffer) const;

    // Параметр класса. Значение на уровне L с R перевоплощениями (без отклонения):
    //   low  = min(L, T) - 1, high = max(0, L - T), T -- GetLowLevelThreshold();
    //   base + low_level_increment * low + high_level_increment * high
    //   + R * (remort_increment + low_level_remort_increment * low + high_level_remort_increment * high).
    // На первом уровне без перевоплощений это ровно base.
    struct ParametersData {
        double base{0.0};
        double low_level_increment{0.0};
        double high_level_increment{0.0};
        double remort_increment{0.0};
        double low_level_remort_increment{0.0};
        double high_level_remort_increment{0.0};
        // это показывает какой тип отклонения использовать
        // 0 - прибавление/вычитание, 1 - умножение
        int deviation_type{0};
        // на сколько отклоняемся
        float deviation{0.f};
        // Предел значения (атрибут max): с отклонением параметр не выше него. Нет -- не ограничен.
        std::optional<int> max;

        // Как формула округляется до целого. Основные характеристики округляются вниз, остальное -- до
        // ближайшего.
        enum class ERounding { kNearest, kFloor };
        ERounding rounding{ERounding::kNearest};

        // Значение на уровне level с remorts перевоплощениями, без отклонения и предела.
        [[nodiscard]] int Calc(int level, int remorts) const;
    };

    // Base stats (Str/Dex/Con/Wis/Int/Cha)
    std::unordered_map<EBaseStat, ParametersData> base_stats_map;
    void PrintBaseStatsTable(CharData *ch, std::ostringstream &buffer) const;

    std::unordered_map<ESaving, ParametersData>  savings_map;
    void PrintSavingsTable(CharData *ch, std::ostringstream &buffer) const;

    std::unordered_map<EResist, ParametersData>  resists_map;
    void PrintResistancesTable(CharData *ch, std::ostringstream &buffer) const;

    // Combat stats (armour / absorb)
    ParametersData armour;
    ParametersData absorb;
    bool has_armour{false};
    bool has_absorb{false};

    // Damage dice (ndd / sdd)
    ParametersData dam_n_dice;
    ParametersData dam_s_dice;
    bool has_dam_n_dice{false};
    bool has_dam_s_dice{false};

    // Hitroll / damroll / luck / cast success
    ParametersData hitroll;
    ParametersData damroll;
    ParametersData luck;
    ParametersData initiative;
    ParametersData cast_success;
    bool has_hitroll{false};
    bool has_damroll{false};
    bool has_luck{false};
    bool has_initiative{false};
    bool has_cast_success{false};

    // HP / size / exp / likes_work
    ParametersData hit_points;
    ParametersData size;
    ParametersData exp;
    ParametersData likes_work;
    bool has_hit_points{false};
    bool has_size{false};
    bool has_exp{false};
    bool has_likes_work{false};

    // Percent damage bonuses
    ParametersData phys_damage;
    ParametersData spell_power;
    bool has_phys_damage{false};
    bool has_spell_power{false};

    void PrintCombatStatsTable(CharData *ch, std::ostringstream &buffer) const;

    // Эффективность входящего исцеления в процентах (100 -- как у игрока), раздел <heal_efficiency>
    // (issue #4486). Ниже mob_limits::kHealEfficiency.min не бывает: формула может уходить в минус на
    // низких уровнях, тогда моб лечится как игрок.
    ParametersData heal_efficiency;
    bool has_heal_efficiency{false};
    void PrintHealEfficiencyTable(CharData *ch, std::ostringstream &buffer) const;

    // NPC resists: MR / PR / AR, раздел <npc_resistances>
    ParametersData magic_resist;
    ParametersData physical_resist;
    ParametersData affect_resist;
    bool has_magic_resist{false};
    bool has_physical_resist{false};
    bool has_affect_resist{false};
    void PrintNpcResistancesTable(CharData *ch, std::ostringstream &buffer) const;

    // Умение класса -- доля предела умения на уровне и перевоплощениях моба (skill_cap::LevelCap, без
    // мудрости), не выше предела самого умения.
    struct SkillData {
        double cap_percent{0.0};
        // Отклонение в процентных пунктах: 70 +- 5 -- от 65 до 75 процентов.
        int deviation{0};
    };

    std::unordered_map<ESkill, SkillData>   mob_skills_map;
    // Доля для умений моба, которых класс не перечисляет (<skills other_cap_percent="...">). Нет её --
    // такие умения остаются, какими их дал автор (в данже они стираются).
    std::optional<SkillData> other_skills;
    // Не меньше какой доли предела должно быть умение, что есть у моба до пересчёта и которого класс не
    // перечисляет (<skills own_min_percent="...">): слабое поднимается до неё, сильное не трогается. Умения
    // из таблицы класса граница не трогает -- их доля cap_percent.
    std::optional<double> own_min_percent;
    void PrintMobSkillsTable(CharData *ch, std::ostringstream &buffer) const;

    std::unordered_map<ESpell, ParametersData> mob_spells_map;
    // Заряды для заклинаний моба, которых класс не перечисляет (<spells><other_spells .../>). Нет их --
    // такие заклинания остаются, какими их дал автор (в данже они стираются).
    std::optional<ParametersData> other_spells;
    void PrintMobSpellsTable(CharData *ch, std::ostringstream &buffer) const;
    inline bool HasMobSpell(ESpell id) const {
        return mob_spells_map.find(id) != mob_spells_map.end();
    }

    // Feats (binary: has / not has): способность -> эффективный уровень, с которого моб её получает.
    std::unordered_map<EFeat, int> mob_feats_map;
    void PrintMobFeatsTable(CharData *ch, std::ostringstream &buffer) const;

    inline bool IsFeatConfigured(EFeat feat_id) const {
        return mob_feats_map.find(feat_id) != mob_feats_map.end();
    }


};

class MobClassInfoBuilder : public info_container::IItemBuilder<MobClassInfo> {
public:
    ItemPtr Build(parser_wrapper::DataNode &node) final;
    // Ошибка разбора класса из node (то, из-за чего Build его выбросил бы), или nullopt.
    static std::optional<std::string> FindError(parser_wrapper::DataNode node);

private:
    static ItemPtr ParseMobClass(parser_wrapper::DataNode node);
    static ItemPtr ParseHeader(parser_wrapper::DataNode &node);
    static void ParseName(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseBaseStatsData(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseBaseStats(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseSavingsData(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseSavings(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseResistanceData(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseResistances(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseNpcResistances(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseCombatStatsData(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseCombatStats(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseHealEfficiency(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseMobSkillsData(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseMobSkills(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseMobSpells(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseMobFeats(ItemPtr &info, parser_wrapper::DataNode &node);
    static void ParseMobFeatsData(ItemPtr &info, parser_wrapper::DataNode &node);
    };

using MobClassesInfo = info_container::InfoContainer<EMobClass, MobClassInfo, MobClassInfoBuilder>;

} // namespace mob_classes

#endif //BYLINS_MOB_CLASSES_INFO_H

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :