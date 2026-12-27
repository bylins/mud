/**
\authors Created by Sventovit
\date 28.01.2022.
\brief Фильтр поиска предметов на базаре, в хранилищах и так далее.
\details Фильтр поиска предметов на базаре, в хранилищах и так далее.
*/

#include <fmt/format.h>

#include "objects_filter.h"
#include "utils/russian_keys.h"
#include "utils/native_text.h"
#include "gameplay/mechanics/sight.h"

#include "gameplay/economics/exchange.h"
#include "gameplay/clans/house.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/global_objects.h"
#include "gameplay/mechanics/stable_objs.h"
#include "engine/db/player_index.h"
#include "gameplay/classes/pc_classes.h"
#include "utils/utils_string.h"

#include <set>

extern ESkill FixNameAndFindSkillId(char *name);
extern const char *sight::print_obj_state(int tm_pct);

namespace {

// Является ли класс магической группы (как в IsMage в pc_classes.cpp).
// Используется для фильтра по профессии: если предмет имеет EAntiFlag::kMage,
// он недоступен всему этому набору.
bool is_magic_class(ECharClass c) {
	static const std::set<ECharClass> magic_classes{
		ECharClass::kConjurer,
		ECharClass::kWizard,
		ECharClass::kCharmer,
		ECharClass::kNecromancer};
	return magic_classes.contains(c);
}

// Является ли класс воинской группы (как в IsFighter в pc_classes.cpp).
bool is_fight_class(ECharClass c) {
	static const std::set<ECharClass> fight_classes{
		ECharClass::kThief,
		ECharClass::kWarrior,
		ECharClass::kAssasine,
		ECharClass::kGuard,
		ECharClass::kPaladine,
		ECharClass::kRanger,
		ECharClass::kVigilant};
	return fight_classes.contains(c);
}

// EAntiFlag, соответствующий конкретному классу персонажа.
EAntiFlag class_specific_anti_flag(ECharClass c) {
	switch (c) {
		case ECharClass::kSorcerer:    return EAntiFlag::kSorcerer;
		case ECharClass::kConjurer:    return EAntiFlag::kConjurer;
		case ECharClass::kThief:       return EAntiFlag::kThief;
		case ECharClass::kWarrior:     return EAntiFlag::kWarrior;
		case ECharClass::kAssasine:    return EAntiFlag::kAssasine;
		case ECharClass::kGuard:       return EAntiFlag::kGuard;
		case ECharClass::kCharmer:     return EAntiFlag::kCharmer;
		case ECharClass::kWizard:      return EAntiFlag::kWizard;
		case ECharClass::kNecromancer: return EAntiFlag::kNecromancer;
		case ECharClass::kPaladine:    return EAntiFlag::kPaladine;
		case ECharClass::kRanger:      return EAntiFlag::kRanger;
		case ECharClass::kVigilant:    return EAntiFlag::kVigilant;
		case ECharClass::kMerchant:    return EAntiFlag::kMerchant;
		case ECharClass::kMagus:       return EAntiFlag::kMagus;
		default:                       return static_cast<EAntiFlag>(0);
	}
}

// ENoFlag, соответствующий конкретному классу персонажа.
// Биты ENoFlag для классов совпадают с EAntiFlag по позиции, но это
// разные битвекторы (anti_flags и no_flags), поэтому функции отдельные.
ENoFlag class_specific_no_flag(ECharClass c) {
	switch (c) {
		case ECharClass::kSorcerer:    return ENoFlag::kSorcerer;
		case ECharClass::kConjurer:    return ENoFlag::kConjurer;
		case ECharClass::kThief:       return ENoFlag::kThief;
		case ECharClass::kWarrior:     return ENoFlag::kWarrior;
		case ECharClass::kAssasine:    return ENoFlag::kAssasine;
		case ECharClass::kGuard:       return ENoFlag::kGuard;
		case ECharClass::kCharmer:     return ENoFlag::kCharmer;
		case ECharClass::kWizard:      return ENoFlag::kWizard;
		case ECharClass::kNecromancer: return ENoFlag::kNecromancer;
		case ECharClass::kPaladine:    return ENoFlag::kPaladine;
		case ECharClass::kRanger:      return ENoFlag::kRanger;
		case ECharClass::kVigilant:    return ENoFlag::kVigilant;
		case ECharClass::kMerchant:    return ENoFlag::kMerchant;
		case ECharClass::kMagus:       return ENoFlag::kMagus;
		default:                       return static_cast<ENoFlag>(0);
	}
}

// Заблокирован ли предмет для указанного класса. Проверяет и anti_flags
// (invalid_anti_class), и no_flags (invalid_no_class): обе системы
// независимо запрещают использование, и в display даже именованы
// по-разному -- "Недоступен" / "Неудобен", -- но игроку оба запрещают
// носить (#3269).
bool obj_blocked_for_class(const CObjectPrototype *obj, ECharClass c) {
	if (obj->has_anti_flag(EAntiFlag::kMage) && is_magic_class(c)) {
		return true;
	}
	if (obj->has_anti_flag(EAntiFlag::kFighter) && is_fight_class(c)) {
		return true;
	}
	const auto specific_anti = class_specific_anti_flag(c);
	if (specific_anti != static_cast<EAntiFlag>(0) && obj->has_anti_flag(specific_anti)) {
		return true;
	}

	if (obj->has_no_flag(ENoFlag::kMage) && is_magic_class(c)) {
		return true;
	}
	if (obj->has_no_flag(ENoFlag::kFighter) && is_fight_class(c)) {
		return true;
	}
	const auto specific_no = class_specific_no_flag(c);
	if (specific_no != static_cast<ENoFlag>(0) && obj->has_no_flag(specific_no)) {
		return true;
	}
	return false;
}

} // namespace

bool ParseFilter::init_type(const char *str) {
	if (utils::IsAbbr(str, "свет")
		|| utils::IsAbbr(str, "light")) {
		type = EObjType::kLightSource;
	} else if (utils::IsAbbr(str, "свиток")
		|| utils::IsAbbr(str, "scroll")) {
		type = EObjType::kScroll;
	} else if (utils::IsAbbr(str, "палочка")
		|| utils::IsAbbr(str, "wand")) {
		type = EObjType::kWand;
	} else if (utils::IsAbbr(str, "посох")
		|| utils::IsAbbr(str, "staff")) {
		type = EObjType::kStaff;
	} else if (utils::IsAbbr(str, "оружие")
		|| utils::IsAbbr(str, "weapon")) {
		type = EObjType::kWeapon;
	} else if (utils::IsAbbr(str, "броня")
		|| utils::IsAbbr(str, "armor")) {
		type = EObjType::kArmor;
	} else if (utils::IsAbbr(str, "напиток")
		|| utils::IsAbbr(str, "potion")) {
		type = EObjType::kPotion;
	} else if (utils::IsAbbr(str, "прочее")
		|| utils::IsAbbr(str, "другое")
		|| utils::IsAbbr(str, "other")) {
		type = EObjType::kOther;
	} else if (utils::IsAbbr(str, "контейнер")
		|| utils::IsAbbr(str, "container")) {
		type = EObjType::kContainer;
	} else if (utils::IsAbbr(str, "материал")
		|| utils::IsAbbr(str, "material")) {
		type = EObjType::kCraftMaterial;
	} else if (utils::IsAbbr(str, "зачарованный")
		|| utils::IsAbbr(str, "enchant")) {
		type = EObjType::kEnchant;
	} else if (utils::IsAbbr(str, "емкость")
		|| utils::IsAbbr(str, "tank")) {
		type = EObjType::kLiquidContainer;
	} else if (utils::IsAbbr(str, "книга")
		|| utils::IsAbbr(str, "book")) {
		type = EObjType::kBook;
	} else if (utils::IsAbbr(str, "руна")
		|| utils::IsAbbr(str, "rune")) {
		type = EObjType::kMagicIngredient;
	} else if (utils::IsAbbr(str, "ингредиент")
		|| utils::IsAbbr(str, "ingradient")) {
		type = EObjType::kMagicComponent;
	} else if (utils::IsAbbr(str, "легкие")
		|| utils::IsAbbr(str, "легкая")) {
		type = EObjType::kLightArmor;
	} else if (utils::IsAbbr(str, "средние")
		|| utils::IsAbbr(str, "средняя")) {
		type = EObjType::kMediumArmor;
	} else if (utils::IsAbbr(str, "тяжелые")
		|| utils::IsAbbr(str, "тяжелая")) {
		type = EObjType::kHeavyArmor;
	} else {
		return false;
	}

	return true;
}

bool ParseFilter::init_state(const char *str) {
	if (utils::IsAbbr(str, "ужасно"))
		state = 0;
	else if (utils::IsAbbr(str, "скоро сломается"))
		state = 20;
	else if (utils::IsAbbr(str, "плоховато"))
		state = 40;
	else if (utils::IsAbbr(str, "средне"))
		state = 60;
	else if (utils::IsAbbr(str, "идеально"))
		state = 80;
	else if (utils::IsAbbr(str, "нерушимо"))
		state = 1000;
	else return false;

	return true;
}

bool ParseFilter::init_wear(const char *str) {
	if (utils::IsAbbr(str, "палец")) {
		wear = EWearFlag::kFinger;
		wear_message = 1;
	} else if (utils::IsAbbr(str, "шея") || utils::IsAbbr(str, "грудь")) {
		wear = EWearFlag::kNeck;
		wear_message = 2;
	} else if (utils::IsAbbr(str, "тело")) {
		wear = EWearFlag::kBody;
		wear_message = 3;
	} else if (utils::IsAbbr(str, "голова")) {
		wear = EWearFlag::kHead;
		wear_message = 4;
	} else if (utils::IsAbbr(str, "ноги")) {
		wear = EWearFlag::kLegs;
		wear_message = 5;
	} else if (utils::IsAbbr(str, "ступни")) {
		wear = EWearFlag::kFeet;
		wear_message = 6;
	} else if (utils::IsAbbr(str, "кисти")) {
		wear = EWearFlag::kHands;
		wear_message = 7;
	} else if (utils::IsAbbr(str, "руки")) {
		wear = EWearFlag::kArms;
		wear_message = 8;
	} else if (utils::IsAbbr(str, "щит")) {
		wear = EWearFlag::kShield;
		wear_message = 9;
	} else if (utils::IsAbbr(str, "плечи")) {
		wear = EWearFlag::kShoulders;
		wear_message = 10;
	} else if (utils::IsAbbr(str, "пояс")) {
		wear = EWearFlag::kWaist;
		wear_message = 11;
	} else if (utils::IsAbbr(str, "запястья")) {
		wear = EWearFlag::kWrist;
		wear_message = 12;
	} else if (utils::IsAbbr(str, "правая")) {
		wear = EWearFlag::kWield;
		wear_message = 13;
	} else if (utils::IsAbbr(str, "левая")) {
		wear = EWearFlag::kHold;
		wear_message = 14;
	} else if (utils::IsAbbr(str, "обе")) {
		wear = EWearFlag::kBoth;
		wear_message = 15;
	} else if (utils::IsAbbr(str, "колчан")) {
		wear = EWearFlag::kQuiver;
		wear_message = 16;
	} else {
		return false;
	}

	return true;
}

bool ParseFilter::init_cost(const char *str) {
	if (sscanf(str, "%d%[-+]", &cost, &cost_sign) != 2) {
		return false;
	}
	if (cost_sign == '-') {
		cost = -cost;
	}

	return true;
}


bool ParseFilter::init_rent(const char *str) {
	if (sscanf(str, "%d%[-+]", &rent, &rent_sign) != 2) {
		return false;
	}
	if (rent_sign == '-') {
		rent = -rent;
	}

	return true;
}

bool ParseFilter::init_remorts(const char *str) {
	if (sscanf(str, "%d%[-+=]", &remorts, &remorts_sign) != 2) {
		return false;
	}
	return true;
}

bool ParseFilter::init_skill(char *str) {
	for (skill_id = ESkill::kFirst; skill_id <= ESkill::kLast; ++skill_id) {
		if (FixNameAndFindSkillId(str) == skill_id) {
			return true;
		}
	}
	skill_id = ESkill::kUndefined;
	return false;
}

bool ParseFilter::init_profession(const char *str) {
	if (!str || !*str) {
		return false;
	}
	const ECharClass class_id = FindAvailableCharClassId(str);
	if (class_id == ECharClass::kUndefined) {
		return false;
	}
	profession = class_id;
	return true;
}

bool ParseFilter::init_weap_class(const char *str) {
	if (utils::IsAbbr(str, "луки")) {
		weap_class = ESkill::kBows;
	} else if (utils::IsAbbr(str, "короткие")) {
		weap_class = ESkill::kShortBlades;
	} else if (utils::IsAbbr(str, "длинные")) {
		weap_class = ESkill::kLongBlades;
	} else if (utils::IsAbbr(str, "секиры")) {
		weap_class = ESkill::kAxes;
	} else if (utils::IsAbbr(str, "палицы")) {
		weap_class = ESkill::kClubs;
	} else if (utils::IsAbbr(str, "иное")) {
		weap_class = ESkill::kNonstandart;
	} else if (utils::IsAbbr(str, "двуручники")) {
		weap_class = ESkill::kTwohands;
	} else if (utils::IsAbbr(str, "проникающее")) {
		weap_class = ESkill::kPicks;
	} else if (utils::IsAbbr(str, "копья")) {
		weap_class = ESkill::kSpades;
	} else {
		return false;
	}

	type = EObjType::kWeapon;

	return true;
}

bool ParseFilter::init_realtime(const char *str) {
	tm trynewtimeup;
	tm trynewtimedown;
	int day, month, year;
	std::string tmp_string;

	if (strlen(str) != 11) {
		return false;
	}

	if ((str[2] != '.')
		|| (str[5] != '.')
		|| (str[10] != '<'
			&& str[10] != '>'
			&& str[10] != '=')) {
		return false;
	}

	if (!isdigit(static_cast<unsigned int>(str[0]))
		|| !isdigit(static_cast<unsigned int>(str[1]))
		|| !isdigit(static_cast<unsigned int>(str[3]))
		|| !isdigit(static_cast<unsigned int>(str[4]))
		|| !isdigit(static_cast<unsigned int>(str[6]))
		|| !isdigit(static_cast<unsigned int>(str[7]))
		|| !isdigit(static_cast<unsigned int>(str[8]))
		|| !isdigit(static_cast<unsigned int>(str[9]))) {
		return false;
	}

	tmp_string = "";
	tmp_string.push_back(str[0]);
	tmp_string.push_back(str[1]);
	day = std::stoi(tmp_string);
	tmp_string = "";
	tmp_string.push_back(str[3]);
	tmp_string.push_back(str[4]);
	month = std::stoi(tmp_string);
	tmp_string = "";
	tmp_string.push_back(str[6]);
	tmp_string.push_back(str[7]);
	tmp_string.push_back(str[8]);
	tmp_string.push_back(str[9]);
	year = std::stoi(tmp_string);

	if (year <= 1900) {
		return false;
	}
	if (month > 12) {
		return false;
	}
	if (year % 4 == 0 && month == 2 && day > 29) {
		return false;
	} else if (month == 1 && day > 31) {
		return false;
	} else if (year % 4 != 0 && month == 2 && day > 28) {
		return false;
	} else if (month == 3 && day > 31) {
		return false;
	} else if (month == 4 && day > 30) {
		return false;
	} else if (month == 5 && day > 31) {
		return false;
	} else if (month == 6 && day > 30) {
		return false;
	} else if (month == 7 && day > 31) {
		return false;
	} else if (month == 8 && day > 31) {
		return false;
	} else if (month == 9 && day > 30) {
		return false;
	} else if (month == 10 && day > 31) {
		return false;
	} else if (month == 11 && day > 30) {
		return false;
	} else if (month == 12 && day > 31) {
		return false;
	}

	trynewtimedown.tm_sec = 0;
	trynewtimedown.tm_hour = 0;
	trynewtimedown.tm_min = 0;
	trynewtimedown.tm_mday = day;
	trynewtimedown.tm_mon = month - 1;
	trynewtimedown.tm_year = year - 1900;
	new_timedown = mktime(&trynewtimedown);

	trynewtimeup.tm_sec = 59;
	trynewtimeup.tm_hour = 23;
	trynewtimeup.tm_min = 59;
	trynewtimeup.tm_mday = day;
	trynewtimeup.tm_mon = month - 1;
	trynewtimeup.tm_year = year - 1900;
	new_timeup = mktime(&trynewtimeup);

	new_timesign = str[10];

	return true;
}

size_t ParseFilter::affects_cnt() const {
	return affect_weap.size() + affect_apply.size() + affect_extra.size();
}

// Совпало ли имя флага с запросом. isname тут не годится: он срезает у запроса ведущие
// не-буквы, поэтому "!рассыпется" искалось как "рассыпется" и находило противоположный флаг --
// какой из пары попадётся, решал порядок в таблице, а не запрос (issue #3774). IsEquivalent
// сравнивает пословно, разбирая точки в именах вроде "защита.от.стихии.огня", и ведущий "!"
// остаётся частью имени.
static bool MatchAffectName(const char *str, const char *affect_name) {
	return utils::IsEquivalent(str, affect_name);
}

// issue #4113: имена аффектов многословные, а в фильтр они приходят одним словом -- значение
// читается через one_argument, до пробела, поэтому игрок пишет их через точку. Строгий поиск
// (имя с "!" на конце) сверял строки побайтно и на разных разделителях не совпадал никогда.
// FixDot приводит к словам обе стороны, так что точка, пробел и подчёркивание равнозначны.
static bool SameAffectName(const char *str, const char *affect_name) {
	return utils::FixDot(str) == utils::FixDot(affect_name);
}

bool ParseFilter::init_affect(char *str, size_t str_len, size_t str_size) {
	// Аимя!
	bool strong = false;
	if (str_len > 1 && str[str_len - 1] == '!') {
		strong = true;
		str[str_len - 1] = '\0';
	}
	// А1, А2, А3
	if (str_len == 1) {
		switch (*str) {
			case '1': snprintf(str, str_size, "можно вплавить 1 камень");
				break;
			case '2': snprintf(str, str_size, "можно вплавить 2 камня");
				break;
			case '3': snprintf(str, str_size, "можно вплавить 3 камня");
				break;
		}
	}

	utils::ConvertToLow(str);
	str_len = strlen(str);

	for (int num = 0; *apply_types[num] != '\n'; ++num) {
		if (strong && SameAffectName(str, apply_types[num])) {
			affect_apply.push_back(num);
			return true;
		} else if (!strong && MatchAffectName(str, apply_types[num])) {
			affect_apply.push_back(num);
			return true;
		}
	}

	int num = 0;
	for (int flag = 0; flag < 4; ++flag) {
		for (/* тут ничего не надо */; *equipment_affects[num] != '\n'; ++num) {
			if (strong && SameAffectName(str, equipment_affects[num])) {
				affect_weap.push_back(num);
				return true;
			} else if (!strong && MatchAffectName(str, equipment_affects[num])) {
				affect_weap.push_back(num);
				return true;
			}
		}
		++num;
	}

	num = 0;
	for (int flag = 0; flag < 4; ++flag) {
		for (/* тут ничего не надо */; *extra_bits[num] != '\n'; ++num) {
			if (strong && SameAffectName(str, extra_bits[num])) {
				affect_extra.push_back(num);
				return true;
			} else if (!strong && MatchAffectName(str, extra_bits[num])) {
				affect_extra.push_back(num);
				return true;
			}
		}
		num++;
	}

	return false;
}

/// имя, метка для клан-хранов
bool ParseFilter::check_name(const CObjectPrototype *obj, CharData *ch) const {
	bool result = false;
	char name_obj[kMaxStringLength];
	strcpy(name_obj, obj->get_PName(grammar::ECase::kNom).c_str());
	utils::RemoveColors(name_obj);
	if (name.empty()
		|| isname(name, name_obj)) {
		result = true;
	} else if ((obj->get_type() == EObjType::kMagicComponent
		|| obj->get_type() == EObjType::kMagicIngredient)
		&& obj->get_rnum() >= 0
		&& isname(name, obj_proto[obj->get_rnum()]->get_aliases().c_str())) {
		result = true;
	} else if (ch
		&& filter_type == CLAN
		&& CHECK_CUSTOM_LABEL(name, static_cast<const ObjData *>(obj), ch)) {
		result = true;
	}

	return result;
}

bool ParseFilter::check_type(const CObjectPrototype *obj) const {
	if (type < 0
		|| type == obj->get_type()) {
		return true;
	}

	return false;
}

bool ParseFilter::check_state(const CObjectPrototype *obj) const {
	bool result = false;
	if (state < 0) {
		result = true;
	} else if (obj->get_rnum() >= 0) {
		int proto_tm = obj_proto.at(obj->get_rnum())->get_timer();
		if (proto_tm <= 0) {
			char buf_[kMaxInputLength];
			snprintf(buf_, sizeof(buf_), "SYSERROR: wrong obj-proto timer %d, vnum=%d (%s %s:%d)",
					 proto_tm, obj_proto.at(obj->get_rnum())->get_rnum(), __func__, __FILE__, __LINE__);
			mudlog(buf_, CMP, kLvlImmortal, SYSLOG, true);
		} else {
			int tm_pct;
			if (stable_objs::IsTimerUnlimited(obj)) {
				tm_pct = 1000;
			} else {
				tm_pct = obj->get_timer() * 100 / proto_tm;
			}

			if (filter_type == CLAN
				&& tm_pct >= state
				&& tm_pct < state + 20) {
				result = true;
			} else if (filter_type == EXCHANGE && tm_pct >= state) {
				result = true;
			}
		}
	}
	return result;
}

bool ParseFilter::check_skill(const CObjectPrototype *obj) const {
	if (skill_id == ESkill::kUndefined)
		return true;
	if (obj->has_skills()) {
		auto it = obj->get_skills().find(skill_id);
		if (it != obj->get_skills().end()) {
			return true;
		}
	}
	return false;
}

bool ParseFilter::check_profession(const CObjectPrototype *obj) const {
	if (profession == ECharClass::kUndefined)
		return true;
	return !obj_blocked_for_class(obj, profession);
}

bool ParseFilter::check_wear(const CObjectPrototype *obj) const {
	if (wear == EWearFlag::kUndefined
		|| CAN_WEAR(obj, wear)) {
		return true;
	}
	return false;
}

bool ParseFilter::check_weap_class(const CObjectPrototype *obj) const {
	if (MUD::Skills().IsInvalid(weap_class) || weap_class == static_cast<ESkill>(obj->get_spec_param())) {
		return true;
	}
	return false;
}

bool ParseFilter::check_cost(int obj_price) const {
	bool result = false;

	if (cost_sign == '\0') {
		result = true;
	} else if (cost >= 0 && obj_price >= cost) {
		result = true;
	} else if (cost < 0 && obj_price <= -cost) {
		result = true;
	}
	return result;
}

bool ParseFilter::check_rent(int obj_price) const {
	bool result = false;

	if (rent_sign == '\0') {
		result = true;
	} else if (rent >= 0 && obj_price >= rent) {
		result = true;
	} else if (rent < 0 && obj_price <= -rent) {
		result = true;
	}
	return result;
}

bool ParseFilter::check_remorts(const CObjectPrototype *obj) const {
	int obj_remorts = 0;

	if (obj->get_minimum_remorts() != 0) {
		obj_remorts = obj->get_minimum_remorts();
	} else if (obj->get_auto_mort_req() > 0) {
		obj_remorts = obj->get_auto_mort_req();
	}
	if (obj_remorts == -1) {
		obj_remorts = 0;
	}
	if (remorts_sign == '\0')
		return true;
	if (remorts_sign == '=') {
		if (abs(obj_remorts) == remorts)
			return true;
		else
			return false;
	}
	if (obj_remorts >= 0) {
		if (remorts_sign == '+') {
			if (remorts <= obj_remorts)
				return true;
		}
		else if (remorts >= obj_remorts)
			return true;
	} else {
		if (remorts <= abs(obj_remorts))
			return true;
	}
	return false;
}

bool ParseFilter::check_affect_weap(const CObjectPrototype *obj) const {
	if (!affect_weap.empty()) {
		for (auto it = affect_weap.begin(); it != affect_weap.end(); ++it) {
			if (!CompareBits(obj->get_affect_flags(), equipment_affects, *it)) {
				return false;
			}
		}
	}
	return true;
}

std::string ParseFilter::show_obj_aff(const CObjectPrototype *obj) {
	if (!affect_apply.empty()) {
		for (auto it = affect_apply.begin(); it != affect_apply.end(); ++it) {
			for (int i = 0; i < kMaxObjAffect; ++i) {
				if (obj->get_affected(i).location == *it) {
					int mod = obj->get_affected(i).modifier;
					char buf_[kMaxInputLength];
					sprinttype(obj->get_affected(i).location, apply_types, buf_);
					if (IsNegativeApply(obj->get_affected(i).location)) {
						mod = -mod;
					}
					std::string return_str(buf_);
					if (mod > 0)
						return_str = return_str + " +" + std::to_string(mod);
					else
						return_str = return_str + " " + std::to_string(mod);
					return "(" + return_str + ")";
				}

			}
		}
	}
	return " ";
}

bool ParseFilter::check_affect_apply(const CObjectPrototype *obj) const {
	bool result = true;
	if (!affect_apply.empty()) {
		for (auto it = affect_apply.begin(); it != affect_apply.end() && result; ++it) {
			result = false;
			for (int i = 0; i < kMaxObjAffect; ++i) {
				if (obj->get_affected(i).location == *it) {
					result = true;
					break;
				}
			}
		}
	}
	return result;
}

bool ParseFilter::check_affect_extra(const CObjectPrototype *obj) const {
	if (!affect_extra.empty()) {
		for (auto it = affect_extra.begin(); it != affect_extra.end(); ++it) {
			if (!CompareBits(obj->get_extra_flags(), extra_bits, *it)) {
				return false;
			}
		}
	}
	return true;
}

bool ParseFilter::check_owner(ExchangeItem *exch_obj) const {
	if (owner.empty()
		|| isname(owner, GetNameById(GET_EXCHANGE_ITEM_SELLERID(exch_obj)))) {
		return true;
	}
	return false;
}

bool ParseFilter::check_realtime(ExchangeItem *exch_obj) const {
	bool result = false;

	if (new_timesign == '\0')
		result = true;
	else if (new_timesign == '=' && (new_timedown <= exch_obj->time)
		&& (new_timeup >= exch_obj->time))
		result = true;
	else if (new_timesign == '<' && (new_timeup >= exch_obj->time))
		result = true;
	else if (new_timesign == '>' && (new_timedown <= exch_obj->time))
		result = true;

	return result;
}

bool ParseFilter::check(const CObjectPrototype *obj, CharData *ch) {
	if (check_name(obj, ch)
		&& check_type(obj)
		&& check_state(obj)
		&& check_wear(obj)
		&& check_weap_class(obj)
		&& check_cost(obj->get_cost())
		&& check_rent(obj->get_rent_on() * kClanStorehouseCoeff / 100)
		&& check_affect_apply(obj)
		&& check_affect_weap(obj)
		&& check_affect_extra(obj)
		&& check_skill(obj)
		&& check_profession(obj)
		&& check_remorts(obj)) {
		return true;
	}
	return false;
}

bool ParseFilter::check(ExchangeItem *exch_obj) {
	ObjData *obj = GET_EXCHANGE_ITEM(exch_obj);
	if (check_name(obj)
		&& check_owner(exch_obj)
		&& check_type(obj)
		&& check_state(obj)
		&& check_wear(obj)
		&& check_weap_class(obj)
		&& check_cost(GET_EXCHANGE_ITEM_COST(exch_obj))
		&& check_affect_apply(obj)
		&& check_affect_weap(obj)
		&& check_affect_extra(obj)
		&& check_realtime(exch_obj)
		&& check_skill(obj)
		&& check_profession(obj)
		&& check_remorts(obj)) {
		return true;
	}
	return false;
}

bool ParseFilter::parse_filter(const CharData *ch, ParseFilter &filter, const char *argument) {
	char buf_tmp[kMaxInputLength];

	if (!*argument && ch) {
		std::stringstream ss;
		ss << "Возможные фильтры:\r\n" <<
		   "   И - Имя (название) предмета\r\n" <<
		   "   Т - Тип предмета (свет,свиток,палочка,посох,оружие,броня,напиток,прочее,\r\n" <<
		   "       контейнер,книга,руна,ингредиент)\r\n" <<
		   "   C - Состояние предмета (ужасно,скоро исп,плоховато,средне,идеально)\r\n" <<
		   "   О - Куда можно одеть предмет (палец,шея,тело,голова,ноги,ступни,кисти,руки,\r\n" <<
		   "       щит,плечи,пояс,запястья,левая,правая,обе)\r\n" <<
		   "   К - Класс оружия (луки,короткие,длинные,секиры,палицы,иное,двуручники,\r\n" <<
		   "       проникающее,копья)\r\n" <<
		   "   А - название аффекта (длинное.имя.аффекта), до трех Аххх за один запрос,\r\n" <<
		   "       для слотов под камни доступны короткие алиасы А1, А2, А3 - 1..3 слота.\r\n" <<
		   "       допускается несколько слов через . и строгий поиск (! на конце слова)\r\n" <<
		   "   Ц - цена предмета, знак '+' в конце указанной цены выведeт предметы,\r\n" <<
		   "       которые равны или дороже указанной цены. Знак '-' выведет предметы,\r\n" <<
		   "       которые равны или дешевле указанной цены.\r\n" <<
		   "   Р - стоимость ренты предмета, знак '+' в конце указанной стоимости выведeт\r\n" <<
		   "       предметы, содержание которых равно или дороже указанной цифры. Знак\r\n" <<
		   "       '-' выведет  предметы, содержание которых равно или дешевле указанной\r\n" <<
		   "       цифры.                                                                 \r\n" <<
		   "   М - количество перевоплощений, знак '+' в конце указанного количества\r\n" <<
		   "       выведет предметы, которые требует больше или равное количество        \r\n" <<
		   "       перевоплощений. Знак '-' выведет предметы, которое требует меньше или\r\n" <<
		   "       равное количество перевоплощений.  Знак '=' выведет предметы конкретного перевоплощения\r\n" <<
		   "   У - Добавляемое умение\r\n" <<
		   "   В - Продавец предмета на базаре.\r\n" <<
		   "   П - Профессия (имя класса), отсекаются предметы запрещенные классу.\r\n" <<
		   " Можно указать несколько фильтров, разделив их пробелом.\r\n";
		SendMsgToChar(ss.str(), ch);
		return false;
	}
	while (*argument) {
		// Буква фильтра съедается целиком: first_char_code читает символ, а шаг должен быть на
		// столько же байт. В UTF-8 русская буква занимает два, и "++argument" оставлял в потоке
		// хвостовой байт -- он приклеивался к значению, и "базар ф Имеч" искал не "меч".
		switch (native_text::first_char_code(argument)) {
			case rus::kIUpper: argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (strlen(buf_tmp) == 0) {
					SendMsgToChar("Укажите имя предмета.\r\n", ch);
					return false;
				}
				filter.name = buf_tmp;
				break;
			case rus::kTeUpper: argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (!filter.init_type(buf_tmp)) {
					SendMsgToChar("Неверный тип предмета.\r\n", ch);
					return false;
				}
				break;
			case rus::kEsUpper: argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (!filter.init_state(buf_tmp)) {
					SendMsgToChar("Неверное состояние предмета.\r\n", ch);
					return false;
				}
				break;
			case rus::kOUpper: argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (!filter.init_wear(buf_tmp)) {
					SendMsgToChar("Неверное место одевания предмета.\r\n", ch);
					return false;
				}
				break;
			case rus::kTseUpper: argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (!filter.init_cost(buf_tmp)) {
					SendMsgToChar("Неверный формат в фильтре: Ц<цена><+->.\r\n", ch);
					return false;
				}
				break;
			case rus::kKaUpper: argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (!filter.init_weap_class(buf_tmp)) {
					SendMsgToChar("Неверный класс оружия.\r\n", ch);
					return false;
				}
				break;
			case rus::kAUpper: {
				argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				size_t len = strlen(buf_tmp);
				if (len == 0) {
					SendMsgToChar("Укажите аффект предмета.\r\n", ch);
					return false;
				}
				if (filter.affects_cnt() >= 3) {
					break;
				}
				if (!filter.init_affect(buf_tmp, len, sizeof(buf_tmp))) {
					SendMsgToChar(ch, "Неверный аффект предмета: '%s'.\r\n", buf_tmp);
					return false;
				}
				break;
			} // case rus::kAUpper
			case rus::kErUpper:// стоимость ренты
				argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (!filter.init_rent(buf_tmp)) {
					SendMsgToChar("Неверный формат в фильтре: Р<стоимость><+->.\r\n", ch);
					return false;
				}
				break;
			case rus::kEmUpper:// количество мортов
				argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (!filter.init_remorts(buf_tmp)) {
					SendMsgToChar("Неверный формат в фильтре: М<количество мортов><+->.\r\n", ch);
					return false;
				}
				break;
			case rus::kUUpper:// умения
				argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (!filter.init_skill(buf_tmp)) {
					SendMsgToChar("Неверное умение.\r\n", ch);
					return false;
				}
				break;
			case rus::kVeUpper:// имя выставившего на базаре
				argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (filter_type != EXCHANGE) {
					SendMsgToChar("Только для базара.\r\n", ch);
					return false;
				}
				owner = buf_tmp;
				break;
			case rus::kPeUpper:// профессия (отсечь предметы запрещенные данному классу)
				argument = one_argument(argument + native_text::char_bytes(argument), buf_tmp);
				if (!filter.init_profession(buf_tmp)) {
					SendMsgToChar("Неверное название профессии.\r\n", ch);
					return false;
				}
				break;
			default:
				SendMsgToChar("Ошибка в фильтре.\r\n", ch);
				return false;
				break;
		}
	}
	return true;
}

std::string ParseFilter::print() const {
	std::string buffer;

	if (!name.empty()) {
		buffer = "И" + name + ", ";
	}
	/*
	if (owner_id >= 0)
	{
		const char *name = get_name_by_id(owner_id);
		if (name && name[0] != '\0')
		{
			buffer += name;
			buffer += " ";
		}
	}
	*/
	if (!owner.empty()) {
		buffer += "В" + owner + ", ";
	}
	if (type >= 0) {
		buffer += "Т";
		buffer += item_types[type];
		buffer += ", ";
	}
	if (state >= 0) {
		buffer += "С";
		buffer += sight::print_obj_state(state);
		buffer += ", ";
	}
	if (wear != EWearFlag::kUndefined) {
		buffer += "О";
		buffer += wear_bits[wear_message];
		buffer += ", ";
	}
	if (MUD::Skills().IsValid(weap_class)) {
		buffer += "К";
		buffer += MUD::Skill(weap_class).name;
		buffer += ", ";
	}
	if (cost >= 0) {
		buffer += ", ";
		buffer += fmt::format("Ц{}{}", cost, cost_sign);
	}
	if (rent >= 0) {
		buffer += fmt::format("Р{}{}", rent, rent_sign);
		buffer += ", ";
	}
	if (skill_id != ESkill::kUndefined) {
		buffer += fmt::format("К{}", MUD::Skill(skill_id).GetName());
		buffer += ", ";
	}
	if (profession != ECharClass::kUndefined) {
		buffer += "П";
		buffer += MUD::Class(profession).GetName();
		buffer += ", ";
	}
	if (remorts >= 0) {
		buffer += fmt::format("М{}{}", remorts, remorts_sign);
		buffer += ", ";
	}
	if (!affect_weap.empty()) {
		for (int it : affect_weap) {
			buffer += "А";
			buffer += equipment_affects[it];
			buffer += ", ";
		}
	}
	if (!affect_apply.empty()) {
		for (int it : affect_apply) {
			buffer += "А";
			buffer += apply_types[it];
			buffer += ", ";
		}
	}
	if (!affect_extra.empty()) {
		for (int it : affect_extra) {
			buffer += "А";
			buffer += extra_bits[it];
			buffer += ", ";
		}
	}
	if (!buffer.empty() && buffer.back() == ' ')
		buffer.erase(buffer.length() - 2);
	return buffer;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
