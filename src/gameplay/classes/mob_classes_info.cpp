/**
* \file mob_classes_info.cpp - a part of the Bylins engine.
 * \authors Created by Svetodar.
 * \date 25.11.2025.
 * \brief Brief description.
 * \details Detailed description.
 */

#include "gameplay/classes/mob_classes_info.h"
#include "gameplay/classes/mob_cleaning_rules.h"
#include "engine/ui/color.h"
#include "engine/db/global_objects.h"
#include "engine/entities/entities_constants.h"
#include "gameplay/core/entity_names.h"
#include "gameplay/classes/mob_autobalance.h"
#include "gameplay/core/remort.h"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <type_traits>

int GetEffectiveLevel(const CharData *ch) {
    if (!ch->IsNpc()) {
        return GetRealLevel(ch);
    }
    return mob_classes::CalcEffectiveLevel(GetRealLevel(ch), remort::GetRealRemort(ch));
}

std::optional<EMobClass> FindAvailableMobClassId(const CharData *ch, const std::string &mob_class_name) {
    for (const auto &it: MUD::MobClasses()) {
        if (it.IsAvailable()) {
            if (CompareParam(mob_class_name, it.GetName()) || CompareParam(mob_class_name, it.GetAbbr())) {
                return it.GetId();
            }
        } else {
            SendMsgToChar(ch, "Недоступен класс с названием: %s!\r\n", it.GetName());
        }
    }
    if (MUD::MobClasses().begin() == MUD::MobClasses().end()) {
        SendMsgToChar("Список классов пуст!\r\n", ch);
    }
    return std::nullopt;
}

namespace mob_classes {

using DataNode = parser_wrapper::DataNode;
using MobItemPtr = MobClassInfoBuilder::ItemPtr;

namespace {

    // Глобальные параметры пересчёта, раздел <global_vars>.
    struct GlobalVars {
        // Последний "низкий" уровень параметров класса
        int low_level_threshold{25};
        // Сколько перевоплощений добавляет одна ступень сложности данжа
        int remorts_per_dungeon_difficulty{1};
        // Сколько перевоплощений дополнительно получает моб с ролью kBoss
        int boss_add_remorts{0};
        // Сколько уровней стоит одно перевоплощение в эффективном уровне
        double remort_weight_in_levels{1.0};
    };
    GlobalVars g_global_vars;

    // Группы, которые пересчёт трогает в обычной зоне, и их режим (<regular_zone_groups>).
    using RegularZoneGroups = std::map<EParamGroup, EGroupMode>;
    RegularZoneGroups g_regular_zone_groups;

    // Имена групп -- имена разделов <mobclass>.
    constexpr std::pair<const char *, EParamGroup> kParamGroupNames[] = {
        {"base_stats", EParamGroup::kBaseStats},
        {"savings", EParamGroup::kSavings},
        {"resistances", EParamGroup::kResistances},
        {"npc_resistances", EParamGroup::kNpcResistances},
        {"combat_stats", EParamGroup::kCombatStats},
        {"skills", EParamGroup::kSkills},
        {"spells", EParamGroup::kSpells},
        {"feats", EParamGroup::kFeats},
        {"heal_efficiency", EParamGroup::kHealEfficiency},
    };

    // Боевые параметры, раздел <combat_stats>: id и поле класса.
    struct CombatStat {
        const char *name;
        MobClassInfo::ParametersData MobClassInfo::*data;
        bool MobClassInfo::*has;
    };
    constexpr CombatStat kCombatStats[] = {
        {"kArmour", &MobClassInfo::armour, &MobClassInfo::has_armour},
        {"kAbsorb", &MobClassInfo::absorb, &MobClassInfo::has_absorb},
        {"kDamNoDice", &MobClassInfo::dam_n_dice, &MobClassInfo::has_dam_n_dice},
        {"kDamSizeDice", &MobClassInfo::dam_s_dice, &MobClassInfo::has_dam_s_dice},
        {"kHitroll", &MobClassInfo::hitroll, &MobClassInfo::has_hitroll},
        {"kDamroll", &MobClassInfo::damroll, &MobClassInfo::has_damroll},
        {"kLuck", &MobClassInfo::luck, &MobClassInfo::has_luck},
        {"kInitiative", &MobClassInfo::initiative, &MobClassInfo::has_initiative},
        {"kCastSuccess", &MobClassInfo::cast_success, &MobClassInfo::has_cast_success},
        {"kHitPoints", &MobClassInfo::hit_points, &MobClassInfo::has_hit_points},
        {"kSize", &MobClassInfo::size, &MobClassInfo::has_size},
        {"kExp", &MobClassInfo::exp, &MobClassInfo::has_exp},
        {"kLikesWork", &MobClassInfo::likes_work, &MobClassInfo::has_likes_work},
        {"kPhysDamage", &MobClassInfo::phys_damage, &MobClassInfo::has_phys_damage},
        {"kSpellPower", &MobClassInfo::spell_power, &MobClassInfo::has_spell_power},
    };

    // Читает <name val="..."/> из <global_vars>. Нет элемента или число битое -- запись в problems, значение
    // остаётся прежним. Значение ниже min считается равным min.
    template<typename T>
    void ReadGlobalVar(DataNode global_vars, const char *name, T &value, T min, std::vector<std::string> &problems) {
        if (!global_vars.GoToChild(name)) {
            problems.push_back(fmt::format("в <global_vars> нет <{} val=\"...\"/>, оставляю прежнее значение ({}).",
                                           name, value));
            return;
        }
        try {
            const char *text = global_vars.GetValue("val");
            if constexpr (std::is_same_v<T, int>) {
                value = std::max(min, parse::ReadAsInt(text));
            } else {
                value = std::max(min, parse::ReadAsDouble(text));
            }
        } catch (...) {
            problems.push_back(fmt::format("некорректный <{} val=\"...\"/>, оставляю прежнее значение ({}).",
                                           name, value));
        }
    }

    // Читает <global_vars>, начиная с прежних значений current: чего в файле нет или что не читается, остаётся
    // прежним. Ошибки дописываются в problems.
    GlobalVars ParseGlobalVars(DataNode data, GlobalVars current, std::vector<std::string> &problems) {
        if (!data.GoToChild("global_vars")) {
            problems.emplace_back("нет раздела <global_vars>, оставляю прежние значения.");
            return current;
        }

        // Старый формат хранил значения в атрибутах: <global_vars lvl_per_difficulty="5" boss_add_lvl="5"/>.
        // Молча его не читаем и не пропускаем: иначе мобы тихо потеряли бы сложность и добавку босса.
        if (!parse::AttrStr(data, "lvl_per_difficulty").empty() || !parse::AttrStr(data, "boss_add_lvl").empty()) {
            problems.emplace_back("формат <global_vars> сменился, значения теперь задаются вложенными тегами: "
                                  "<low_level_threshold val=\"25\"/> <remorts_per_dungeon_difficulty val=\"1\"/> "
                                  "<boss_add_remorts val=\"0\"/> <remort_weight_in_levels val=\"1\"/>.");
        }
        // Сложность и добавка босса теперь в перевоплощениях, а не в уровнях: старые имена не читаем, чтобы
        // уровни не стали перевоплощениями незаметно.
        for (const char *old_name : {"lvl_per_dungeon_difficulty", "boss_add_lvl"}) {
            if (data.GoToChild(old_name)) {
                data.GoToParent();
                problems.push_back(fmt::format("<{}> больше не читается: сложность и добавка босса задаются в "
                                               "перевоплощениях, <remorts_per_dungeon_difficulty> и "
                                               "<boss_add_remorts>.", old_name));
            }
        }

        ReadGlobalVar(data, "low_level_threshold", current.low_level_threshold, 1, problems);
        ReadGlobalVar(data, "remorts_per_dungeon_difficulty", current.remorts_per_dungeon_difficulty, 0, problems);
        ReadGlobalVar(data, "boss_add_remorts", current.boss_add_remorts, 0, problems);
        ReadGlobalVar(data, "remort_weight_in_levels", current.remort_weight_in_levels, 0.0, problems);
        return current;
    }

    // Нет раздела -- в обычной зоне пересчёт не трогает ни одной группы. Неизвестная группа или режим --
    // запись в problems, и эта группа не включается: опечатка в режиме не должна молча стать "не хуже таблицы".
    RegularZoneGroups ParseRegularZoneGroups(DataNode data, std::vector<std::string> &problems) {
        RegularZoneGroups groups;
        if (!data.GoToChild("regular_zone_groups")) {
            return groups;
        }
        for (const auto &group_node : data.Children("group")) {
            const std::string id = group_node.GetValue("id");
            const auto name = std::find_if(std::begin(kParamGroupNames), std::end(kParamGroupNames),
                                           [&id](const auto &entry) { return id == entry.first; });
            if (name == std::end(kParamGroupNames)) {
                problems.push_back(fmt::format("<regular_zone_groups>: неизвестная группа '{}', пропускаю.", id));
                continue;
            }
            const std::string mode = group_node.GetValue("mode");
            if (mode.empty() || mode == "floor") {
                groups[name->second] = EGroupMode::kFloor;
            } else if (mode == "exact") {
                groups[name->second] = EGroupMode::kExact;
            } else {
                problems.push_back(fmt::format("<regular_zone_groups>: у группы '{}' неизвестный режим '{}' (floor "
                                               "или exact), пропускаю.", id, mode));
            }
        }
        return groups;
    }

    // Разделы корня mob_classes.xml, разобранные без применения.
    struct RootSections {
        GlobalVars global_vars;
        RegularZoneGroups regular_zone_groups;
        CleaningRules cleaning_rules;
    };

    RootSections ParseRootSections(DataNode data, std::vector<std::string> &problems) {
        RootSections sections;
        sections.global_vars = ParseGlobalVars(data, g_global_vars, problems);
        sections.regular_zone_groups = ParseRegularZoneGroups(data, problems);
        sections.cleaning_rules = ParseCleaningRules(data, problems);
        return sections;
    }

    // Разбирает разделы корня, пишет их ошибки в лог и делает их действующими.
    void LoadRootSections(DataNode data) {
        std::vector<std::string> problems;
        auto sections = ParseRootSections(data, problems);
        for (const auto &problem : problems) {
            err_log("mob_classes.xml: %s", problem.c_str());
        }
        g_global_vars = sections.global_vars;
        g_regular_zone_groups = std::move(sections.regular_zone_groups);
        SetCleaningRules(std::move(sections.cleaning_rules));
    }

    // Разделы корня, которые редактор Ведун правит как отдельные элементы (ключ -- имя тега).
    const std::vector<cfg_manager::EditableElement> kRootSectionElements = {
        {"global_vars", "Глобальные параметры пересчёта"},
        {"regular_zone_groups", "Группы, пересчитываемые в обычных зонах"},
        {"cleaning_rules", "Правила чистки умений и заклинаний"},
    };

    // Классы, которые не разберутся (FindError), через запятую; пусто -- все целы. Сами ошибки пишет
    // разбор, здесь только список -- для предупреждения о том, что из файла применилось (#4428).
    std::string BrokenClassIds(DataNode data) {
        std::string ids;
        for (const auto &node : data.Children("mobclass")) {
            if (MobClassInfoBuilder::FindError(node)) {
                const std::string id = node.GetValue("id");
                ids += (ids.empty() ? "" : ", ") + (id.empty() ? std::string("(без id)") : id);
            }
        }
        return ids;
    }

    bool IsRootSection(const std::string &id) {
        return std::any_of(kRootSectionElements.begin(), kRootSectionElements.end(),
                           [&id](const auto &element) { return element.id == id; });
    }

    // Атрибуты параметра класса. Прибавки необязательны (по умолчанию 0), base обязателен.
    constexpr const char *kParamIncrements[] = {
        "low_level_increment", "high_level_increment", "remort_increment",
        "low_level_remort_increment", "high_level_remort_increment",
    };

    // Обязательный атрибут. Нет его или он пуст -- ошибка с именем тега и атрибута: так новый элемент, который
    // добавили в редакторе и не заполнили, называется в отказе, а не даёт пустое сообщение.
    const char *RequiredAttr(const DataNode &node, const char *key) {
        const char *value = node.GetValue(key);
        if (!*value) {
            throw std::runtime_error(fmt::format("<{}> without {}", node.GetName(), key));
        }
        return value;
    }

    double ReadOptionalDouble(const DataNode &node, const char *key) {
        const char *text = node.GetValue(key);
        return *text ? parse::ReadAsDouble(text) : 0.0;
    }

    // Читает параметр класса (base, прибавки, отклонение). Любой другой атрибут, кроме id, -- ошибка:
    // так старый формат (low_increment, threshold_mort, increment) не прочитается молча как нули.
    MobClassInfo::ParametersData ReadParametersData(const DataNode &node) {
        for (const auto &[key, value] : node.Attributes()) {
            if (key == "id" || key == "base" || key == "deviation_type" || key == "deviation" || key == "max"
                || std::find_if(std::begin(kParamIncrements), std::end(kParamIncrements),
                                [&key](const char *name) { return key == name; }) != std::end(kParamIncrements)) {
                continue;
            }
            throw std::runtime_error("unknown attribute " + key);
        }
        MobClassInfo::ParametersData data;
        data.base = parse::ReadAsDouble(RequiredAttr(node, "base"));
        data.low_level_increment = ReadOptionalDouble(node, "low_level_increment");
        data.high_level_increment = ReadOptionalDouble(node, "high_level_increment");
        data.remort_increment = ReadOptionalDouble(node, "remort_increment");
        data.low_level_remort_increment = ReadOptionalDouble(node, "low_level_remort_increment");
        data.high_level_remort_increment = ReadOptionalDouble(node, "high_level_remort_increment");
        const char *deviation_type = node.GetValue("deviation_type");
        data.deviation_type = *deviation_type ? parse::ReadAsInt(deviation_type) : 0;
        data.deviation = static_cast<float>(ReadOptionalDouble(node, "deviation"));
        if (const char *max = node.GetValue("max"); *max) {
            data.max = parse::ReadAsInt(max);
        }
        return data;
    }

    // Читает умение класса: cap_percent обязателен, deviation необязателен. Любой другой атрибут, кроме
    // id, -- ошибка: так старый формат (base и прибавки) не прочитается молча.
    MobClassInfo::SkillData ReadSkillData(const DataNode &node) {
        for (const auto &[key, value] : node.Attributes()) {
            if (key != "id" && key != "cap_percent" && key != "deviation") {
                throw std::runtime_error("unknown attribute " + key + " (skills take cap_percent and deviation)");
            }
        }
        MobClassInfo::SkillData data;
        data.cap_percent = parse::ReadAsDouble(RequiredAttr(node, "cap_percent"));
        if (data.cap_percent < 0) {
            throw std::runtime_error("cap_percent must not be negative");
        }
        const char *deviation = node.GetValue("deviation");
        data.deviation = *deviation ? parse::ReadAsInt(deviation) : 0;
        if (data.deviation < 0) {
            throw std::runtime_error("deviation must not be negative");
        }
        return data;
    }

    // Доля для умений моба, которых класс не перечисляет: атрибуты other_cap_percent и other_deviation
    // самого <skills>. Нет other_cap_percent -- nullopt: такие умения остаются, какими их дал автор.
    std::optional<MobClassInfo::SkillData> ReadOtherSkills(const DataNode &skills) {
        for (const auto &[key, value] : skills.Attributes()) {
            if (key != "other_cap_percent" && key != "other_deviation" && key != "own_min_percent") {
                throw std::runtime_error("unknown <skills> attribute " + key
                                         + " (<skills> takes other_cap_percent, other_deviation and own_min_percent)");
            }
        }
        const char *cap_percent = skills.GetValue("other_cap_percent");
        if (!*cap_percent) {
            if (*skills.GetValue("other_deviation")) {
                throw std::runtime_error("other_deviation without other_cap_percent");
            }
            return std::nullopt;
        }
        MobClassInfo::SkillData data;
        data.cap_percent = parse::ReadAsDouble(cap_percent);
        if (data.cap_percent < 0) {
            throw std::runtime_error("other_cap_percent must not be negative");
        }
        const char *deviation = skills.GetValue("other_deviation");
        data.deviation = *deviation ? parse::ReadAsInt(deviation) : 0;
        if (data.deviation < 0) {
            throw std::runtime_error("other_deviation must not be negative");
        }
        return data;
    }

    // Нижняя граница для умений, что есть у моба до пересчёта: атрибут own_min_percent у <skills>.
    std::optional<double> ReadOwnMinPercent(const DataNode &skills) {
        const char *percent = skills.GetValue("own_min_percent");
        if (!*percent) {
            return std::nullopt;
        }
        const double value = parse::ReadAsDouble(percent);
        if (value < 0) {
            throw std::runtime_error("own_min_percent must not be negative");
        }
        return value;
    }

} // namespace

int GetLowLevelThreshold() {
    return g_global_vars.low_level_threshold;
}

int GetRemortsPerDungeonDifficulty() {
    return g_global_vars.remorts_per_dungeon_difficulty;
}

int GetBossAddRemorts() {
    return g_global_vars.boss_add_remorts;
}

double GetRemortWeightInLevels() {
    return g_global_vars.remort_weight_in_levels;
}

std::optional<EGroupMode> GetRegularZoneGroupMode(EParamGroup group) {
    const auto it = g_regular_zone_groups.find(group);
    if (it == g_regular_zone_groups.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<std::string> ParamGroupNames() {
    std::vector<std::string> names;
    for (const auto &[name, group] : kParamGroupNames) {
        names.emplace_back(name);
    }
    return names;
}

std::vector<std::string> CombatStatNames() {
    std::vector<std::string> names;
    for (const auto &stat : kCombatStats) {
        names.emplace_back(stat.name);
    }
    return names;
}

int CalcEffectiveLevel(int level, int remorts) {
    return level + static_cast<int>(std::lround(std::max(0, remorts) * g_global_vars.remort_weight_in_levels));
}

namespace {
constexpr double kRoundingNudge = 1e-6;
} // namespace

int MobClassInfo::ParametersData::Calc(int level, int remorts) const {
    level = std::max(1, level);
    remorts = std::max(0, remorts);
    const int low = std::min(level, g_global_vars.low_level_threshold) - 1;
    const int high = std::max(0, level - g_global_vars.low_level_threshold);
    const double value = base
        + low_level_increment * low
        + high_level_increment * high
        + remorts * (remort_increment + low_level_remort_increment * low + high_level_remort_increment * high);
    // Прибавки пишутся десятичными дробями, а 0.7 в двоичном виде -- 0.6999...: ровная половина вроде 3.5
    // иначе округлилась бы вниз, а 7 при округлении вниз стала бы 6. Сдвигаем на крошку от нуля, чтобы
    // значение округлялось как записано.
    const double nudged = value + std::copysign(kRoundingNudge, value);
    if (rounding == ERounding::kFloor) {
        return static_cast<int>(std::floor(nudged));
    }
    return static_cast<int>(std::lround(nudged));
}

// ------- Loader -------

void MobClassesLoader::Load(DataNode data) {
    LoadRootSections(data);
    MUD::MobClasses().Init(data.Children("mobclass"));
    // При загрузке сломанный класс просто выпадает, остальное применяется.
    if (const auto broken = BrokenClassIds(data); !broken.empty()) {
        err_log("mob_classes.xml применён не целиком: сломанные классы (%s) не загружены, их роли считаются "
                "по kUndefined. Остальные классы и разделы global_vars, regular_zone_groups, cleaning_rules "
                "загружены.", broken.c_str());
    }
}

void MobClassesLoader::Reload(DataNode data) {
    LoadRootSections(data);
    MUD::MobClasses().Reload(data.Children("mobclass"));
    // При перечитывании один сломанный класс отменяет замену всех классов, а разделы корня уже сменились.
    if (const auto broken = BrokenClassIds(data); !broken.empty()) {
        err_log("mob_classes.xml перечитан наполовину: из-за сломанных классов (%s) все классы остались прежними, "
                "а разделы global_vars, regular_zone_groups, cleaning_rules взяты из нового файла.",
                broken.c_str());
    }
    // Таблица классов сменилась -- пересчитываем сбалансированные прототипы. Уже стоящие мобы остаются
    // какими были, новые грузятся по новой таблице. При загрузке мира это делается отдельно, после неё.
    mob_autobalance::RebuildAll();
}

// ------- Редактор Ведун -------

std::vector<cfg_manager::EditableElement> MobClassesLoader::ListElements() const {
    auto elements = kRootSectionElements;
    for (const auto &mob_class : MUD::MobClasses()) {
        elements.push_back({NAME_BY_ITEM<EMobClass>(mob_class.GetId()), mob_class.GetName()});
    }
    return elements;
}

// Пробный разбор всего файла, ничего не меняя. Отказ -- на любой ошибке, которую загрузка записала бы в лог
// или из-за которой выбросила бы класс: в редакторе это почти всегда опечатка, и сохранять её незачем.
cfg_manager::ValidationResult MobClassesLoader::Validate(DataNode &doc) const {
    std::vector<std::string> problems;
    (void) ParseRootSections(doc, problems);
    std::set<std::string> seen_classes;
    for (const auto &node : doc.Children("mobclass")) {
        const std::string id = node.GetValue("id");
        if (!seen_classes.insert(id).second) {
            problems.push_back(fmt::format("<mobclass id=\"{}\"> встречается дважды.", id));
            continue;
        }
        if (const auto error = MobClassInfoBuilder::FindError(node)) {
            problems.push_back(fmt::format("<mobclass id=\"{}\">: {}", id, *error));
        }
    }
    if (problems.empty()) {
        return {true, ""};
    }
    std::string error = "mob_classes: " + problems.front();
    if (problems.size() > 1) {
        error += fmt::format(" (и ещё ошибок: {})", problems.size() - 1);
    }
    return {false, error};
}

// Разделы корня ищутся по имени тега, классы -- по атрибуту id.
DataNode MobClassesLoader::FindElementNode(DataNode root, const std::string &id) const {
    const bool is_section = IsRootSection(id);
    for (auto &child : root.Children()) {
        if (is_section ? id == child.GetName()
                       : std::strcmp(child.GetName(), "mobclass") == 0 && id == child.GetValue("id")) {
            return child;
        }
    }
    return DataNode{};
}

std::string MobClassesLoader::CanonicalElementId(const std::string &id) const {
    for (const auto &element : kRootSectionElements) {
        if (str_cmp(element.id, id) == 0) {
            return element.id;
        }
    }
    for (auto mob_class = EMobClass::kUndefined; mob_class < EMobClass::kTotal; ++mob_class) {
        const auto &name = NAME_BY_ITEM<EMobClass>(mob_class);
        if (str_cmp(name, id) == 0) {
            return name;
        }
    }
    return "";
}

// Недостающий раздел заводится пустым. Новый класс -- пустой <mobclass id="..."/>: пока его не заполнят,
// он ничего не задаёт.
DataNode MobClassesLoader::CreateElementNode(DataNode root, const std::string &id) const {
    if (IsRootSection(id)) {
        return root.AddChild(id);
    }
    auto node = root.AddChild("mobclass");
    node.SetValue("id", id);
    return node;
}

// ---------- Builder ----------

MobClassInfoBuilder::ItemPtr MobClassInfoBuilder::Build(DataNode &node) {
    // Быстрый фильтр: у mobclass есть атрибут id; у global_vars его нет.
    try {
        (void)node.GetValue("id"); // если нет ? бросит исключение
    } catch (...) {
        return nullptr; // не mobclass ? пропускаем
    }

    try {
        return ParseMobClass(node);
    } catch (const std::exception &e) {
        err_log("Mob class parsing error (incorrect value '%s')", e.what());
        return nullptr;
    }
}

std::optional<std::string> MobClassInfoBuilder::FindError(DataNode node) {
    try {
        (void) ParseMobClass(node);
    } catch (const std::exception &e) {
        return e.what();
    }
    return std::nullopt;
}

MobClassInfoBuilder::ItemPtr MobClassInfoBuilder::ParseMobClass(DataNode node) {
    auto info = ParseHeader(node);
    ParseBaseStats(info, node);
    ParseSavings(info, node);
    ParseResistances(info, node);
    ParseNpcResistances(info, node);
    ParseCombatStats(info, node);
    ParseHealEfficiency(info, node);
    ParseName(info, node);
    ParseMobSkills(info, node);
    ParseMobSpells(info, node);
    ParseMobFeats(info, node);
    return info;
}

MobClassInfoBuilder::ItemPtr MobClassInfoBuilder::ParseHeader(DataNode &node) {
    auto id{EMobClass::kUndefined};
    try {
        id = parse::ReadAsConstant<EMobClass>(node.GetValue("id"));
    } catch (const std::exception &e) {
        err_log("Incorrect mob class id (%s).", e.what());
        throw;
    }
    auto mode = MobClassInfoBuilder::ParseItemMode(node, EItemMode::kEnabled);
    auto info = std::make_shared<MobClassInfo>(id, mode);

    // применяем дефолт из корня
    return info;
}

void MobClassInfoBuilder::ParseName(ItemPtr &info, DataNode &node) {
    // issue.thing-names: rus display name comes from entity_names.xml; eng admin name stays in config.
    info->name = entity_names::FindMobClassName(NAME_BY_ITEM(info->GetId()));
    if (node.GoToChild("name")) {
        try {
            info->eng_name = parse::ReadAsStr(node.GetValue("eng"));
        } catch (const std::exception &e) {
            err_log("Incorrect 'name' section (mob class: %s, value: %s).",
                    NAME_BY_ITEM(info->GetId()).c_str(), e.what());
        }
        node.GoToParent();
    }
}

    // ----- Base stats -----

void MobClassInfoBuilder::ParseBaseStats(ItemPtr &info, DataNode &node) {
    if (!node.GoToChild("base_stats")) {
        return;
    }

    ParseBaseStatsData(info, node);
    node.GoToParent();
}

    void MobClassInfoBuilder::ParseBaseStatsData(ItemPtr &info, DataNode &node) {
    auto stat_data = MobClassInfo::ParametersData();

    for (const auto &stat_node : node.Children("stat")) {
        EBaseStat id;
        try {
            id = parse::ReadAsConstant<EBaseStat>(RequiredAttr(stat_node, "id"));
            stat_data = ReadParametersData(stat_node);
            // Характеристики игрока считаются с округлением вниз, и класс моба повторяет их.
            stat_data.rounding = MobClassInfo::ParametersData::ERounding::kFloor;
        } catch (const std::exception &e) {
            std::ostringstream out;
            out << "Incorrect base stat format (wrong value: " << e.what() << ").";
            throw std::runtime_error(out.str());
        }

        info->base_stats_map[id] = stat_data;
    }
}

// ----- Savings -----

void MobClassInfoBuilder::ParseSavings(ItemPtr &info, DataNode &node) {
    if (!node.GoToChild("savings")) {
        return;
    }
    ParseSavingsData(info, node);
    node.GoToParent();
}

void MobClassInfoBuilder::ParseSavingsData(ItemPtr &info, DataNode &node) {
    auto saving_data = MobClassInfo::ParametersData();
    for (const auto &stat_node : node.Children("saving")) {
        ESaving id;
        try {
            id = parse::ReadAsConstant<ESaving>(RequiredAttr(stat_node, "id"));
            saving_data = ReadParametersData(stat_node);
        } catch (const std::exception &e) {
            std::ostringstream out;
            out << "Incorrect base saving format (wrong value: " << e.what() << ").";
            throw std::runtime_error(out.str());
        }
        info->savings_map[id] = saving_data;
    }
}

// ----- Resists -----

    void MobClassInfoBuilder::ParseResistances(ItemPtr &info, DataNode &node) {
    if (!node.GoToChild("resistances")) {
        return;
    }

    ParseResistanceData(info, node);
    node.GoToParent();
}

void MobClassInfoBuilder::ParseResistanceData(ItemPtr &info, DataNode &node) {
    auto resistance_data = MobClassInfo::ParametersData();

    for (const auto &stat_node : node.Children("resistance")) {
        const char *id_cstr = RequiredAttr(stat_node, "id");
        const std::string id_str{id_cstr};

        try {
            resistance_data = ReadParametersData(stat_node);
        } catch (const std::exception &e) {
            std::ostringstream out;
            out << "Incorrect resistance format (wrong value: " << e.what() << ").";
            throw std::runtime_error(out.str());
        }

        // MR / PR / AR живут в своём разделе: здесь они молча не читаются.
        if (id_str == "kMagicResist" || id_str == "kPhysicResist" || id_str == "kAffectResist") {
            throw std::runtime_error(id_str + " belongs to <npc_resistances>");
        }

        // Обычный EResist
        EResist id;
        try {
            id = parse::ReadAsConstant<EResist>(id_cstr);
        } catch (const std::exception &e) {
            std::ostringstream out;
            out << "Incorrect resistance id (wrong value: " << e.what() << ").";
            throw std::runtime_error(out.str());
        }

        info->resists_map[id] = resistance_data;
    }
}



// ----- NPC resists: MR / PR / AR -----

void MobClassInfoBuilder::ParseNpcResistances(ItemPtr &info, DataNode &node) {
    if (!node.GoToChild("npc_resistances")) {
        return;
    }
    for (const auto &stat_node : node.Children("resistance")) {
        const std::string id = RequiredAttr(stat_node, "id");
        MobClassInfo::ParametersData data;
        try {
            data = ReadParametersData(stat_node);
        } catch (const std::exception &e) {
            throw std::runtime_error(std::string("Incorrect npc resistance format (wrong value: ") + e.what() + ").");
        }
        if (id == "kMagicResist") {
            info->magic_resist = data;
            info->has_magic_resist = true;
        } else if (id == "kPhysicResist") {
            info->physical_resist = data;
            info->has_physical_resist = true;
        } else if (id == "kAffectResist") {
            info->affect_resist = data;
            info->has_affect_resist = true;
        } else {
            throw std::runtime_error("Incorrect npc resistance id '" + id
                                     + "' (kMagicResist, kPhysicResist or kAffectResist).");
        }
    }
    node.GoToParent();
}

// ----- Combat stats -----
void MobClassInfoBuilder::ParseCombatStats(ItemPtr &info, DataNode &node) {
    if (!node.GoToChild("combat_stats")) {
        return;
    }

    ParseCombatStatsData(info, node);
    node.GoToParent();
}

void MobClassInfoBuilder::ParseCombatStatsData(ItemPtr &info, DataNode &node) {
    MobClassInfo::ParametersData data;

    for (const auto &stat_node : node.Children("param")) {
        const char *id_cstr = RequiredAttr(stat_node, "id");
        const std::string id_str{id_cstr};

        try {
            data = ReadParametersData(stat_node);
        } catch (const std::exception &e) {
            std::ostringstream out;
            out << "Incorrect combat stat format (wrong value: " << e.what() << ").";
            throw std::runtime_error(out.str());
        }

        const auto stat = std::find_if(std::begin(kCombatStats), std::end(kCombatStats),
                                       [&id_str](const auto &entry) { return id_str == entry.name; });
        if (stat == std::end(kCombatStats)) {
            std::ostringstream out;
            out << "Incorrect combat stat id (wrong value: " << id_str << ").";
            throw std::runtime_error(out.str());
        }
        info.get()->*(stat->data) = data;
        info.get()->*(stat->has) = true;
    }
}

// ----- Heal efficiency (issue #4486) -----
void MobClassInfoBuilder::ParseHealEfficiency(ItemPtr &info, DataNode &node) {
    if (!node.GoToChild("heal_efficiency")) {
        return;
    }
    try {
        info->heal_efficiency = ReadParametersData(node);
    } catch (const std::exception &e) {
        node.GoToParent();
        throw std::runtime_error(std::string("Incorrect <heal_efficiency> format (wrong value: ") + e.what() + ").");
    }
    info->has_heal_efficiency = true;
    node.GoToParent();
}

// ----- Skills -----

void MobClassInfoBuilder::ParseMobSkills(ItemPtr &info, DataNode &node) {
    if (!node.GoToChild("skills")) {
        return;
    }
    ParseMobSkillsData(info, node);
    node.GoToParent();
}

void MobClassInfoBuilder::ParseMobSkillsData(ItemPtr &info, DataNode &node) {
    try {
        info->other_skills = ReadOtherSkills(node);
        info->own_min_percent = ReadOwnMinPercent(node);
    } catch (const std::exception &e) {
        throw std::runtime_error(std::string("Incorrect <skills> format (") + e.what() + ").");
    }
    MobClassInfo::SkillData mob_skills_data;
    for (const auto &stat_node : node.Children("skill")) {
        ESkill id;
        try {
            id = parse::ReadAsConstant<ESkill>(RequiredAttr(stat_node, "id"));
            // Прежде доля для прочих умений писалась строкой kUndefined -- её легко принять за "нет умения".
            // Молча не читаем: иначе прочие умения моба тихо перестали бы пересчитываться.
            if (id == ESkill::kUndefined) {
                throw std::runtime_error("kUndefined is replaced by <skills other_cap_percent=\"...\">");
            }
            mob_skills_data = ReadSkillData(stat_node);
        } catch (const std::exception &e) {
            std::ostringstream out;
            out << "Incorrect skill format (wrong value: " << e.what() << ").";
            throw std::runtime_error(out.str());
        }
        info->mob_skills_map[id] = mob_skills_data;
    }
}

void MobClassInfoBuilder::ParseMobSpells(ItemPtr &info, DataNode &node) {
    if (!node.GoToChild("spells")) {
        return;
    }

    // Заряды для заклинаний моба, которых класс не перечисляет: <other_spells base="..."/>, формула как у
    // <spell>, без id.
    for (const auto &other_node : node.Children("other_spells")) {
        if (info->other_spells) {
            throw std::runtime_error("Incorrect spell format (more than one <other_spells>).");
        }
        try {
            if (*other_node.GetValue("id")) {
                throw std::runtime_error("<other_spells> takes no id");
            }
            info->other_spells = ReadParametersData(other_node);
        } catch (const std::exception &e) {
            throw std::runtime_error(std::string("Incorrect <other_spells> format (") + e.what() + ").");
        }
    }

    MobClassInfo::ParametersData spell_data;

    for (const auto &spell_node : node.Children("spell")) {
        ESpell id{};

        try {
            id = parse::ReadAsConstant<ESpell>(RequiredAttr(spell_node, "id"));
            // Прежде заряды для прочих заклинаний писались строкой kUndefined. Молча не читаем: иначе прочие
            // заклинания моба тихо перестали бы пересчитываться.
            if (id == ESpell::kUndefined) {
                throw std::runtime_error("kUndefined is replaced by <other_spells base=\"...\"/>");
            }

            spell_data = ReadParametersData(spell_node);
        } catch (const std::exception &e) {
            std::ostringstream out;
            out << "Incorrect spell format (wrong value: " << e.what() << ").";
            throw std::runtime_error(out.str());
        }

        info->mob_spells_map[id] = spell_data;
    }

    node.GoToParent();
}

void MobClassInfoBuilder::ParseMobFeats(ItemPtr &info, DataNode &node) {
    if (!node.GoToChild("feats")) {
        return;
    }
    ParseMobFeatsData(info, node);
    node.GoToParent();
}

    void MobClassInfoBuilder::ParseMobFeatsData(ItemPtr &info, DataNode &node) {
    for (const auto &feat_node : node.Children("feat")) {
        EFeat feat_id{};
        int min_level = 1;

        try {
            // Старый порог в перевоплощениях (threshold_mort) молча как уровень не читаем.
            if (*feat_node.GetValue("threshold_mort")) {
                throw std::runtime_error("threshold_mort is replaced by min_level (effective level)");
            }
            feat_id = parse::ReadAsConstant<EFeat>(RequiredAttr(feat_node, "id"));
            min_level = parse::ReadAsInt(RequiredAttr(feat_node, "min_level"));
        } catch (const std::exception &e) {
            std::ostringstream out;
            out << "Incorrect feat format (wrong value: " << e.what() << ").";
            throw std::runtime_error(out.str());
        }

        info->mob_feats_map[feat_id] = std::max(1, min_level);
    }
}


static const char *DeviationTypeToString(int deviation_type) {
    // 0 - additive, 1 - multiplicative (percent)
    return (deviation_type == 0) ? "add" : "mul%";
}

// ----- Print -----

namespace {

void AddParamHeader(table_wrapper::Table &table, const char *first_column) {
    table << table_wrapper::kHeader
          << first_column << "Base" << "LowLvl" << "HighLvl" << "Rem" << "LowLvlRem" << "HighLvlRem"
          << "Grad" << "Deviation" << "Max"
          << table_wrapper::kEndRow;
}

void AddParamRow(table_wrapper::Table &table, const std::string &name, const MobClassInfo::ParametersData &data) {
    table << name
          << data.base
          << data.low_level_increment
          << data.high_level_increment
          << data.remort_increment
          << data.low_level_remort_increment
          << data.high_level_remort_increment
          << DeviationTypeToString(data.deviation_type)
          << data.deviation
          << (data.max ? std::to_string(*data.max) : std::string("-"))
          << table_wrapper::kEndRow;
}

void PrintTable(CharData *ch, std::ostringstream &buffer, const char *title, table_wrapper::Table &table) {
    buffer << "\r\n" << kColorGrn << " " << title << ":" << kColorNrm << "\r\n";
    table_wrapper::DecorateNoBorderTable(ch, table);
    table_wrapper::PrintTableToStream(buffer, table);
}

} // namespace

void MobClassInfo::PrintBaseStatsTable(CharData *ch, std::ostringstream &buffer) const {
    if (base_stats_map.empty()) {
        return;
    }
    table_wrapper::Table table;
    AddParamHeader(table, "Stat");
    for (const auto &[id, data] : base_stats_map) {
        AddParamRow(table, NAME_BY_ITEM<EBaseStat>(id), data);
    }
    PrintTable(ch, buffer, "Base stats", table);
}

void MobClassInfo::PrintSavingsTable(CharData *ch, std::ostringstream &buffer) const {
    table_wrapper::Table table;
    AddParamHeader(table, "Saving");
    for (const auto &[id, data] : savings_map) {
        AddParamRow(table, NAME_BY_ITEM<ESaving>(id), data);
    }
    PrintTable(ch, buffer, "Savings", table);
}

void MobClassInfo::PrintResistancesTable(CharData *ch, std::ostringstream &buffer) const {
    table_wrapper::Table table;
    AddParamHeader(table, "Resistance");
    for (const auto &[id, data] : resists_map) {
        AddParamRow(table, NAME_BY_ITEM<EResist>(id), data);
    }
    PrintTable(ch, buffer, "Resistances", table);
}

void MobClassInfo::PrintNpcResistancesTable(CharData *ch, std::ostringstream &buffer) const {
    if (!has_magic_resist && !has_physical_resist && !has_affect_resist) {
        return;
    }
    table_wrapper::Table table;
    AddParamHeader(table, "Resistance");
    if (has_magic_resist) {
        AddParamRow(table, "MagicResist", magic_resist);
    }
    if (has_physical_resist) {
        AddParamRow(table, "PhysicResist", physical_resist);
    }
    if (has_affect_resist) {
        AddParamRow(table, "AffectResist", affect_resist);
    }
    PrintTable(ch, buffer, "NPC resistances", table);
}

void MobClassInfo::PrintCombatStatsTable(CharData *ch, std::ostringstream &buffer) const {
    const std::pair<bool, std::pair<const char *, const ParametersData *>> params[] = {
        {has_armour, {"Armour", &armour}},
        {has_absorb, {"Absorb", &absorb}},
        {has_dam_n_dice, {"DamNoDice", &dam_n_dice}},
        {has_dam_s_dice, {"DamSizeDice", &dam_s_dice}},
        {has_hitroll, {"Hitroll", &hitroll}},
        {has_damroll, {"Damroll", &damroll}},
        {has_luck, {"Luck", &luck}},
        {has_initiative, {"Initiative", &initiative}},
        {has_cast_success, {"CastSuccess", &cast_success}},
        {has_hit_points, {"HitPoints", &hit_points}},
        {has_size, {"Size", &size}},
        {has_exp, {"Exp", &exp}},
        {has_likes_work, {"LikesWork", &likes_work}},
        {has_phys_damage, {"+PhysDamage%", &phys_damage}},
        {has_spell_power, {"+SpellPower%", &spell_power}},
    };
    table_wrapper::Table table;
    AddParamHeader(table, "Param");
    bool any = false;
    for (const auto &[has, param] : params) {
        if (has) {
            AddParamRow(table, param.first, *param.second);
            any = true;
        }
    }
    if (any) {
        PrintTable(ch, buffer, "Combat stats", table);
    }
}

void MobClassInfo::PrintHealEfficiencyTable(CharData *ch, std::ostringstream &buffer) const {
    if (!has_heal_efficiency) {
        return;
    }
    table_wrapper::Table table;
    AddParamHeader(table, "Param");
    AddParamRow(table, "HealEfficiency%", heal_efficiency);
    PrintTable(ch, buffer, "Heal efficiency", table);
}

void MobClassInfo::PrintMobSkillsTable(CharData *ch, std::ostringstream &buffer) const {
    table_wrapper::Table table;
    table << table_wrapper::kHeader << "Skill" << "CapPercent" << "Deviation" << table_wrapper::kEndRow;
    if (other_skills) {
        table << "(other skills)" << other_skills->cap_percent << other_skills->deviation << table_wrapper::kEndRow;
    }
    if (own_min_percent) {
        table << "(own skills, at least)" << *own_min_percent << "-" << table_wrapper::kEndRow;
    }
    for (const auto &[id, data] : mob_skills_map) {
        table << NAME_BY_ITEM<ESkill>(id) << data.cap_percent << data.deviation << table_wrapper::kEndRow;
    }
    PrintTable(ch, buffer, "Skills", table);
}

void MobClassInfo::PrintMobSpellsTable(CharData *ch, std::ostringstream &buffer) const {
    if (mob_spells_map.empty() && !other_spells) {
        return;
    }
    table_wrapper::Table table;
    AddParamHeader(table, "Spell");
    if (other_spells) {
        AddParamRow(table, "(other spells)", *other_spells);
    }
    for (const auto &[id, data] : mob_spells_map) {
        AddParamRow(table, NAME_BY_ITEM<ESpell>(id), data);
    }
    PrintTable(ch, buffer, "Spells", table);
}

void MobClassInfo::PrintMobFeatsTable(CharData *ch, std::ostringstream &buffer) const {
    if (mob_feats_map.empty()) {
        return;
    }
    table_wrapper::Table table;
    table << table_wrapper::kHeader << "Feat" << "MinLevel" << table_wrapper::kEndRow;
    for (const auto &[id, min_level] : mob_feats_map) {
        table << NAME_BY_ITEM<EFeat>(id) << min_level << table_wrapper::kEndRow;
    }
    PrintTable(ch, buffer, "Feats", table);
}

void MobClassInfo::Print(CharData *ch, std::ostringstream &buffer) const {
    buffer << "Print mob class:\r\n"
           << " Id: " << kColorGrn << NAME_BY_ITEM<EMobClass>(GetId()) << kColorNrm << "\r\n"
           << " Название: " << kColorGrn << name << kColorNrm << "\r\n"
           << " Англ.: " << kColorGrn << eng_name << kColorNrm << "\r\n"
           << " Mode: " << kColorGrn << NAME_BY_ITEM<EItemMode>(GetMode()) << kColorNrm << "\r\n";
    PrintBaseStatsTable(ch, buffer);
    PrintSavingsTable(ch, buffer);
    PrintResistancesTable(ch, buffer);
    PrintNpcResistancesTable(ch, buffer);
    PrintCombatStatsTable(ch, buffer);
    PrintHealEfficiencyTable(ch, buffer);
    PrintMobSkillsTable(ch, buffer);
    PrintMobSpellsTable(ch, buffer);
    PrintMobFeatsTable(ch, buffer);
}

} // namespace mob_classes

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :