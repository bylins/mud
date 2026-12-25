/**
 \brief Правила чистки умений и заклинаний пересчитанных мобов (раздел <cleaning_rules> в mob_classes.xml).
 \details После пересчёта по классам у моба могут оказаться слишком жирные сочетания: холд вместе со
 станами, групповое лечение вместе с остальными лечениями. Правила убирают такие умения и заклинания
 и ограничивают слишком сильные умения. Раньше эти правила были зашиты в код пересчёта (issue #4362,
 ошибка 5).

 \code
 <cleaning_rules>
     <everywhere>
         <rule if_spell="kHold|kMassHold" remove_skills="kHammer|kOverwhelm|kChopoff|kBash"/>
         <rule cap_skills="kPunctual" val="10"/>
     </everywhere>
     <dungeon> ... </dungeon>
     <regular_zone> ... </regular_zone>
 </cleaning_rules>
 \endcode

 Условие if_skill выполнено, если у моба есть хоть одно из перечисленных умений, if_spell -- хоть одно
 из заклинаний. Если заданы оба, должны выполниться оба. Нет условий -- правило срабатывает всегда.
 Действия: remove_skills и remove_spells убирают умения и заклинания, cap_skills опускает умения до val
 (выше не поднимает).

 Мобу данжа (зона от dungeons::kZoneStartDungeons) применяются правила <everywhere>, потом <dungeon>;
 мобу обычной зоны -- <everywhere>, потом <regular_zone>. Правила идут по порядку, и каждое видит моба
 таким, каким его оставили предыдущие.
*/

#ifndef BYLINS_SRC_GAMEPLAY_CLASSES_MOB_CLEANING_RULES_H_
#define BYLINS_SRC_GAMEPLAY_CLASSES_MOB_CLEANING_RULES_H_

#include "engine/structs/structs.h"
#include "gameplay/magic/spells_constants.h"
#include "gameplay/skills/skills.h"
#include "utils/parser_wrapper.h"

#include <string>
#include <vector>

class CharData;

namespace mob_classes {

struct CleaningRule {
	std::vector<ESkill> if_skills;
	std::vector<ESpell> if_spells;
	std::vector<ESkill> remove_skills;
	std::vector<ESpell> remove_spells;
	std::vector<ESkill> cap_skills;
	int cap_value{0};
};

struct CleaningRules {
	std::vector<CleaningRule> everywhere;
	std::vector<CleaningRule> dungeon;
	std::vector<CleaningRule> regular_zone;
};

// Читает раздел <cleaning_rules> из корня mob_classes.xml, действующих правил не трогает. Нет раздела --
// правил нет. Правило с ошибкой пропускается, а ошибка дописывается в problems.
CleaningRules ParseCleaningRules(parser_wrapper::DataNode data, std::vector<std::string> &problems);

// Заменяет действующие правила.
void SetCleaningRules(CleaningRules rules);

const CleaningRules &GetCleaningRules();

// Применяет к мобу правила для зоны zone_vnum.
void ApplyCleaningRules(CharData *ch, ZoneVnum zone_vnum);

} // namespace mob_classes

#endif // BYLINS_SRC_GAMEPLAY_CLASSES_MOB_CLEANING_RULES_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
