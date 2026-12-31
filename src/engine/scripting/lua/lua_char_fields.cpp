#include "engine/scripting/lua/lua_char_fields.h"

#if defined(WITH_LUA_SCRIPTING)

#include "engine/scripting/lua/lua_char_affects.h"
#include "engine/db/db.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/olc/olc.h"
#include "gameplay/classes/classes_constants.h"
#include "gameplay/clans/house.h"
#include "gameplay/core/constants.h"
#include "gameplay/core/entity_names.h"
#include "gameplay/core/experience.h"
#include "gameplay/core/remort.h"
#include "gameplay/fight/fight_hit.h"
#include "gameplay/magic/magic_temp_spells.h"
#include "gameplay/magic/spells.h"
#include "gameplay/mechanics/alignment.h"
#include "gameplay/mechanics/armor.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/mechanics/luck.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/mount.h"
#include "gameplay/mechanics/noob.h"
#include "gameplay/mechanics/saving.h"
#include "gameplay/mechanics/weather.h"
#include "gameplay/skills/skills.h"
#include "gameplay/statistics/char_stat.h"
#include "utils/grammar/cases.h"
#include "utils/native_text.h"
#include "utils/utils.h"
#include "utils/utils_string.h"

#include <algorithm>
#include <ctime>
#include <stdexcept>

namespace lua_scripting {

namespace {

using CharStatGetter = int (*)(const CharData *);

// Характеристики: база, прибавка, итог -- как DG %x.str%, %x.stradd%, %x.realstr%.
const std::pair<const char *, CharStatGetter> kCharStatFields[] = {
	{"str", [](const CharData *ch) { return ch->get_str(); }},
	{"dex", [](const CharData *ch) { return ch->get_dex(); }},
	{"int", [](const CharData *ch) { return ch->get_int(); }},
	{"wis", [](const CharData *ch) { return ch->get_wis(); }},
	{"con", [](const CharData *ch) { return ch->get_con(); }},
	{"cha", [](const CharData *ch) { return ch->get_cha(); }},
	{"strAdd", [](const CharData *ch) { return ch->get_str_add(); }},
	{"dexAdd", [](const CharData *ch) { return ch->get_dex_add(); }},
	{"intAdd", [](const CharData *ch) { return ch->get_int_add(); }},
	{"wisAdd", [](const CharData *ch) { return ch->get_wis_add(); }},
	{"conAdd", [](const CharData *ch) { return ch->get_con_add(); }},
	{"chaAdd", [](const CharData *ch) { return ch->get_cha_add(); }},
	{"realStr", [](const CharData *ch) { return static_cast<int>(GetRealStr(ch)); }},
	{"realDex", [](const CharData *ch) { return static_cast<int>(GetRealDex(ch)); }},
	{"realInt", [](const CharData *ch) { return static_cast<int>(GetRealInt(ch)); }},
	{"realWis", [](const CharData *ch) { return static_cast<int>(GetRealWis(ch)); }},
	{"realCon", [](const CharData *ch) { return static_cast<int>(GetRealCon(ch)); }},
	{"realCha", [](const CharData *ch) { return static_cast<int>(GetRealCha(ch)); }},
};

bool FieldsApiError(LuaRuntimeContext runtime, const std::string &message)
{
	return LogLuaApiError(runtime, message.c_str());
}

sol::object FieldsNil(sol::state &lua)
{
	return sol::make_object(lua, sol::lua_nil);
}

std::string CharClanAbbrev(CharData *ch)
{
	if (ch->IsNpc() || !CLAN(ch))
	{
		return {};
	}
	std::string abbrev = CLAN(ch)->GetAbbrev();
	utils::ConvertToLow(abbrev);
	return abbrev;
}

// Список персонажей группы, как DG %x.group%: лидер и последователи с флагом группы.
sol::object CharGroup(sol::state &lua, LuaRuntimeContext runtime, CharData *ch)
{
	sol::table result = lua.create_table();
	if (!AFF_FLAGGED(ch, EAffect::kGroup))
	{
		return result;
	}
	CharData *leader = ch->has_master() ? ch->get_master() : ch;
	int index = 1;
	result[index++] = BuildCharView(lua, leader, runtime);
	for (auto *follower : leader->get_followers_list())
	{
		if (AFF_FLAGGED(follower, EAffect::kGroup))
		{
			result[index++] = BuildCharView(lua, follower, runtime);
		}
	}
	return result;
}

// Снимок инвентаря: обход, который отдаёт или удаляет предметы, не ломается.
sol::object CharInventory(sol::state &lua, LuaRuntimeContext runtime, CharData *ch)
{
	sol::table result = lua.create_table();
	int index = 1;
	for (auto *obj = ch->carrying; obj; obj = obj->get_next_content())
	{
		result[index++] = BuildObjView(lua, obj, runtime);
	}
	return result;
}

sol::object CharApplyValue(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &apply)
{
	EApply location = EApply::kNone;
	if (!apply.is<std::string>() || !ResolveLuaApplyName(apply.as<std::string>(), location))
	{
		FieldsApiError(runtime, "ch:applyValue: unknown apply");
		return FieldsNil(lua);
	}
	int sum = 0;
	for (const auto &af : ch->affected)
	{
		if (af->location == location)
		{
			sum += af->modifier;
		}
	}
	return sol::make_object(lua, sum);
}

sol::object CharStatistic(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &category)
{
	if (!category.is<int>() || category.as<int>() < 0 || category.as<int>() > CharStat::CategoryLast)
	{
		FieldsApiError(runtime, "ch:statistic: category must be an integer 0.." + std::to_string(CharStat::CategoryLast));
		return FieldsNil(lua);
	}
	const auto value = ch->GetStatistic(static_cast<CharStat::ECategory>(category.as<int>()));
	return sol::make_object(lua, static_cast<double>(value));
}

sol::object CharAddStatistic(sol::state &lua, LuaRuntimeContext runtime, CharData *ch,
	const sol::object &category, const sol::object &increment)
{
	if (!category.is<int>() || category.as<int>() < 0 || category.as<int>() > CharStat::CategoryLast)
	{
		FieldsApiError(runtime, "ch:addStatistic: category must be an integer 0.."
			+ std::to_string(CharStat::CategoryLast));
		return FieldsNil(lua);
	}
	int count = 1;
	if (increment.get_type() != sol::type::lua_nil && increment.get_type() != sol::type::none)
	{
		if (!increment.is<int>() || increment.as<int>() < 0)
		{
			FieldsApiError(runtime, "ch:addStatistic: count must be a non-negative integer");
			return FieldsNil(lua);
		}
		count = increment.as<int>();
	}
	const auto stat = static_cast<CharStat::ECategory>(category.as<int>());
	ch->IncreaseStatistic(stat, static_cast<ullong>(count));
	return sol::make_object(lua, static_cast<double>(ch->GetStatistic(stat)));
}

sol::object CharClearStatistic(sol::state &lua, LuaRuntimeContext runtime, CharData *ch,
	const sol::object &category)
{
	if (!category.is<int>() || category.as<int>() < 0 || category.as<int>() > CharStat::CategoryLast)
	{
		FieldsApiError(runtime, "ch:clearStatistic: category must be an integer 0.."
			+ std::to_string(CharStat::CategoryLast));
		return FieldsNil(lua);
	}
	ch->ClearStatisticElement(static_cast<CharStat::ECategory>(category.as<int>()));
	return sol::make_object(lua, true);
}

std::string TruncateCharName(std::string text)
{
	if (native_text::char_count(text) > MAX_MOB_NAME)
	{
		text.resize(native_text::char_offset(text, MAX_MOB_NAME - 1));
	}
	return text;
}

bool RequireNpcForSetter(LuaRuntimeContext runtime, const CharData *ch, const char *method)
{
	if (ch->IsNpc())
	{
		return true;
	}
	return FieldsApiError(runtime, std::string(method) + ": allowed for NPC only");
}

bool CharSetNamePart(LuaRuntimeContext runtime, CharData *ch, grammar::ECase name_case,
	const char *method, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, method))
	{
		return false;
	}
	if (!value.is<std::string>())
	{
		return FieldsApiError(runtime, std::string(method) + ": name must be a string");
	}
	ch->player_data.PNames[name_case] = TruncateCharName(value.as<std::string>());
	return true;
}

bool CharSetShortName(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setName"))
	{
		return false;
	}
	if (!value.is<std::string>())
	{
		return FieldsApiError(runtime, "ch:setName: name must be a string");
	}
	const auto name = TruncateCharName(value.as<std::string>());
	ch->set_name(name.c_str());
	return true;
}

bool CharSetDescription(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setDescription"))
	{
		return false;
	}
	if (!value.is<std::string>())
	{
		return FieldsApiError(runtime, "ch:setDescription: description must be a string");
	}
	ch->player_data.long_descr = value.as<std::string>() + "\r\n";
	return true;
}

bool CharSetAlias(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setAlias"))
	{
		return false;
	}
	if (!value.is<std::string>())
	{
		return FieldsApiError(runtime, "ch:setAlias: alias must be a string");
	}
	ch->SetCharAliases(value.as<std::string>());
	return true;
}

bool CharSetIntField(LuaRuntimeContext runtime, const char *method, const sol::object &value, int &out)
{
	if (!value.is<int>())
	{
		return FieldsApiError(runtime, std::string(method) + ": value must be an integer");
	}
	out = value.as<int>();
	return true;
}

bool CharSetMaxHpAdd(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setMaxHpAdd", value, amount))
	{
		return false;
	}
	ch->set_hit_add(amount);
	return true;
}

bool CharSetMaxHp(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setMaxHp"))
	{
		return false;
	}
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setMaxHp", value, amount))
	{
		return false;
	}
	ch->set_max_hit(amount);
	return true;
}

bool CharSetMana(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setMana", value, amount))
	{
		return false;
	}
	if (ch->IsNpc())
	{
		return false;
	}
	ch->mem_queue.stored = std::max(0, amount);
	return true;
}

bool CharSetMaxMoveAdd(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setMaxMoveAdd", value, amount))
	{
		return false;
	}
	ch->set_move_add(amount);
	return true;
}

bool CharSetCastSuccess(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setCastSuccess"))
	{
		return false;
	}
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setCastSuccess", value, amount))
	{
		return false;
	}
	GET_CAST_SUCCESS(ch) = amount;
	return true;
}

bool CharSetSizeAdd(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setSizeAdd"))
	{
		return false;
	}
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setSizeAdd", value, amount))
	{
		return false;
	}
	GET_SIZE_ADD(ch) = std::max(1, amount);
	return true;
}

bool CharSetAcAdd(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setAcAdd"))
	{
		return false;
	}
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setAcAdd", value, amount))
	{
		return false;
	}
	GET_AC_ADD(ch) = amount;
	return true;
}

bool CharSetAlign(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!value.is<int>())
	{
		return FieldsApiError(runtime, "ch:setAlign: value must be an integer");
	}
	alignment::SetAlignment(ch, value.as<int>());
	return true;
}

bool CharSetReligion(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!value.is<int>() || (value.as<int>() != kReligionPoly && value.as<int>() != kReligionMono))
	{
		return FieldsApiError(runtime, "ch:setReligion: value must be 0 or 1");
	}
	GET_RELIGION(ch) = value.as<int>();
	return true;
}

bool CharSetHrAdd(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setHrAdd"))
	{
		return false;
	}
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setHrAdd", value, amount))
	{
		return false;
	}
	GET_HR_ADD(ch) = amount;
	return true;
}

bool CharSetDrAdd(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setDrAdd"))
	{
		return false;
	}
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setDrAdd", value, amount))
	{
		return false;
	}
	GET_DR_ADD(ch) = amount;
	return true;
}

bool CharSetLuckAdd(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setLuckAdd"))
	{
		return false;
	}
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setLuckAdd", value, amount))
	{
		return false;
	}
	GET_LUCK(ch) = amount;
	return true;
}

bool CharSetPoison(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setPoison"))
	{
		return false;
	}
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setPoison", value, amount))
	{
		return false;
	}
	GET_POISON(ch) = amount;
	return true;
}

bool CharSetInitiative(LuaRuntimeContext runtime, CharData *ch, const sol::object &value)
{
	if (!RequireNpcForSetter(runtime, ch, "ch:setInitiative"))
	{
		return false;
	}
	int amount = 0;
	if (!CharSetIntField(runtime, "ch:setInitiative", value, amount))
	{
		return false;
	}
	GET_INITIATIVE(ch) = amount;
	return true;
}

template <typename Flag>
bool ResolveCharFlagName(const std::string &name, Flag &flag, const char *const *flag_names)
{
	try
	{
		flag = ITEM_BY_NAME<Flag>(name);
		return true;
	}
	catch (const std::out_of_range &)
	{
	}
	const auto flag_value = ext_search_block(name.c_str(), flag_names, false);
	if (!flag_value)
	{
		return false;
	}
	flag = static_cast<Flag>(flag_value);
	return true;
}

template <typename Flag>
sol::object CharHasFlag(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &name,
	const char *const *flag_names, const char *method)
{
	const std::string method_name = method;
	if (!name.is<std::string>())
	{
		FieldsApiError(runtime, method_name + ": flag name must be a string");
		return FieldsNil(lua);
	}
	const auto flag_name = name.as<std::string>();
	Flag flag;
	if (!ResolveCharFlagName(flag_name, flag, flag_names))
	{
		FieldsApiError(runtime, method_name + ": unknown flag '" + flag_name + "'");
		return FieldsNil(lua);
	}
	return sol::make_object(lua, ch->IsFlagged(flag));
}

sol::object CharHasMobFlag(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &name)
{
	return CharHasFlag<EMobFlag>(lua, runtime, ch, name, action_bits, "ch:hasMobFlag");
}

sol::object CharHasNpcFlag(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &name)
{
	return CharHasFlag<ENpcFlag>(lua, runtime, ch, name, function_bits, "ch:hasNpcFlag");
}

template <typename Flag>
sol::object CharSetFlag(sol::state &lua, LuaRuntimeContext runtime, CharData *ch,
	const sol::object &name, const sol::object &value, const char *method, const char *const *flag_names)
{
	const std::string method_name = method;
	if (!name.is<std::string>())
	{
		FieldsApiError(runtime, method_name + ": flag name must be a string");
		return FieldsNil(lua);
	}
	if (!value.is<bool>())
	{
		FieldsApiError(runtime, method_name + ": flag value must be a boolean");
		return FieldsNil(lua);
	}
	Flag flag;
	auto flag_name = name.as<std::string>();
	if (!ResolveCharFlagName(flag_name, flag, flag_names))
	{
		FieldsApiError(runtime, method_name + ": unknown flag '" + flag_name + "'");
		return FieldsNil(lua);
	}
	if (!ch->IsNpc())
	{
		return sol::make_object(lua, false);
	}
	if (value.as<bool>())
	{
		ch->SetFlag(flag);
	}
	else
	{
		ch->UnsetFlag(flag);
	}
	return sol::make_object(lua, true);
}

// Роли моба (DG %mob.role%): только настоящие роли, kUndefined и kTotal ролью не считаются.
bool CharRoleByName(const std::string &name, EMobClass &out)
{
	try
	{
		out = ITEM_BY_NAME<EMobClass>(name);
		if (out != EMobClass::kUndefined && out != EMobClass::kTotal)
		{
			return true;
		}
	}
	catch (const std::out_of_range &)
	{
	}
	for (auto role = EMobClass::kBoss; role < EMobClass::kTotal; ++role)
	{
		const auto &display_name = entity_names::FindMobClassName(NAME_BY_ITEM<EMobClass>(role));
		if (!display_name.empty() && utils::IsEquivalent(name, display_name))
		{
			out = role;
			return true;
		}
	}
	return false;
}

sol::object CharRoles(sol::state &lua, CharData *ch)
{
	sol::table result = lua.create_table();
	int index = 1;
	for (auto role = EMobClass::kBoss; role < EMobClass::kTotal; ++role)
	{
		if (ch->get_role(RoleBit(role)))
		{
			result[index++] = NAME_BY_ITEM<EMobClass>(role);
		}
	}
	return sol::make_object(lua, result);
}

sol::object CharHasRole(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &name)
{
	EMobClass role = EMobClass::kUndefined;
	if (!name.is<std::string>() || !CharRoleByName(name.as<std::string>(), role))
	{
		FieldsApiError(runtime, "ch:hasRole: unknown role");
		return FieldsNil(lua);
	}
	return sol::make_object(lua, ch->get_role(RoleBit(role)));
}

sol::object CharMaxSkill(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &skill)
{
	ESkill skill_id = ESkill::kUndefined;
	if (!GetLuaSkillId(skill, skill_id))
	{
		FieldsApiError(runtime, "ch:maxSkill: unknown skill");
		return FieldsNil(lua);
	}
	return sol::make_object(lua, CalcSkillHardCap(ch, skill_id));
}

// DG mskilladd: умение += delta в пределах от 1 до общего потолка умения (MUD::Skill(...).cap, а не
// maxSkill персонажа -- так же, как DG AddSkill). Игроку ничего не пишет, в системный лог -- пишет.
sol::object CharSkillAdd(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &skill,
	const sol::object &delta)
{
	ESkill skill_id = ESkill::kUndefined;
	if (!GetLuaSkillId(skill, skill_id))
	{
		FieldsApiError(runtime, "ch:skillAdd: unknown skill");
		return FieldsNil(lua);
	}
	if (!delta.is<int>())
	{
		FieldsApiError(runtime, "ch:skillAdd: delta must be an integer");
		return FieldsNil(lua);
	}
	const int current = GetSkillBonus(ch, skill_id);
	SetSkill(ch, skill_id, std::clamp(current + delta.as<int>(), 1, MUD::Skill(skill_id).cap));
	const int result = GetSkillBonus(ch, skill_id);
	LogLuaCharChange(runtime, ch, fmt::format("skillAdd: умение '{}' {} -> {} (delta {})",
		MUD::Skill(skill_id).GetName(), current, result, delta.as<int>()));
	return sol::make_object(lua, result);
}

// DG mspellturntemp: временное заклинание на seconds секунд, если оно доступно персонажу.
bool CharSpellTemp(LuaRuntimeContext runtime, CharData *ch, const sol::object &spell, const sol::object &seconds)
{
	ESpell spell_id = ESpell::kUndefined;
	if (!GetLuaSpellId(spell, spell_id))
	{
		return FieldsApiError(runtime, "ch:spellTemp: unknown spell");
	}
	if (!seconds.is<int>() || seconds.as<int>() <= 0)
	{
		return FieldsApiError(runtime, "ch:spellTemp: seconds must be a positive integer");
	}
	if (!CanGetSpell(ch, spell_id))
	{
		LogLuaCharChange(runtime, ch, fmt::format("spellTemp: заклинание '{}' недоступно",
			MUD::Spell(spell_id).GetCName()));
		return false;
	}
	temporary_spells::AddSpell(ch, spell_id, time(nullptr), seconds.as<int>());
	LogLuaCharChange(runtime, ch, fmt::format("spellTemp: заклинание '{}' на {} с",
		MUD::Spell(spell_id).GetCName(), seconds.as<int>()));
	return true;
}

sol::object CharSpellType(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &spell)
{
	ESpell spell_id = ESpell::kUndefined;
	if (!GetLuaSpellId(spell, spell_id))
	{
		FieldsApiError(runtime, "ch:spellType: unknown spell");
		return FieldsNil(lua);
	}
	return sol::make_object(lua, static_cast<int>(GET_SPELL_TYPE(ch, spell_id)));
}

sol::object CharSpellCount(sol::state &lua, LuaRuntimeContext runtime, CharData *ch, const sol::object &spell)
{
	ESpell spell_id = ESpell::kUndefined;
	if (!GetLuaSpellId(spell, spell_id))
	{
		FieldsApiError(runtime, "ch:spellCount: unknown spell");
		return FieldsNil(lua);
	}
	return sol::make_object(lua, static_cast<int>(GET_SPELL_MEM(ch, spell_id)));
}

sol::object CharSpellAdd(sol::state &lua, LuaRuntimeContext runtime, CharData *ch,
	const sol::object &spell, const sol::object &delta)
{
	ESpell spell_id = ESpell::kUndefined;
	if (!GetLuaSpellId(spell, spell_id))
	{
		FieldsApiError(runtime, "ch:spellAdd: unknown spell");
		return FieldsNil(lua);
	}
	if (!delta.is<int>())
	{
		FieldsApiError(runtime, "ch:spellAdd: delta must be an integer");
		return FieldsNil(lua);
	}
	const int current = GET_SPELL_MEM(ch, spell_id);
	const int result = std::clamp(current + delta.as<int>(), 0, 50);
	GET_SPELL_MEM(ch, spell_id) = static_cast<ubyte>(result);
	LogLuaCharChange(runtime, ch, fmt::format("spellAdd: заклинание '{}' {} -> {} (delta {})",
		MUD::Spell(spell_id).GetCName(), current, result, delta.as<int>()));
	return sol::make_object(lua, result);
}

// Метод Char: первый аргумент -- сам view, его пропускаем; персонаж ищется заново при вызове.
template<typename F>
sol::object FieldsMethod(sol::state &lua, const LuaEntityHandle &handle, F body)
{
	return sol::make_object(lua, sol::as_function([&lua, handle, body](sol::object, sol::variadic_args args) {
		auto *ch = ResolveChar(handle);
		if (!ch)
		{
			return sol::make_object(lua, sol::lua_nil);
		}
		const sol::object first = args.size() > 0 ? static_cast<sol::object>(args[0]) : FieldsNil(lua);
		const sol::object second = args.size() > 1 ? static_cast<sol::object>(args[1]) : FieldsNil(lua);
		return body(ch, first, second);
	}));
}

template<typename F>
sol::object FieldsBoolMethod(sol::state &lua, const LuaEntityHandle &handle, F body)
{
	return FieldsMethod(lua, handle, [&lua, body](CharData *ch, const sol::object &first,
		const sol::object &second) -> sol::object {
		return sol::make_object(lua, body(ch, first, second));
	});
}

} // namespace

std::optional<sol::object> CharFieldsMember(sol::state &lua, LuaRuntimeContext runtime,
	const LuaEntityHandle &handle, const std::string &key)
{
	for (const auto &[name, getter] : kCharStatFields)
	{
		if (key == name)
		{
			auto *ch = ResolveChar(handle);
			return ch ? sol::make_object(lua, getter(ch)) : FieldsNil(lua);
		}
	}

	static const char *const kFieldNames[] = {
		"remort", "level", "clan", "clanRank", "religion", "race", "align", "rentable", "agressor",
		"isCharmice", "isKiller", "isThief", "linkdrop", "loadRoom", "maxHpAdd", "maxMana", "maxMove",
		"maxMoveAdd", "realMaxHp", "realMaxMove", "maxRemortSkill", "size", "wait", "age", "castSuccess",
		"will", "reflex", "stability", "critical", "ac", "acAdd", "realAc", "sizeAdd", "realSize", "weight",
		"carryWeight", "canCarryWeight", "riding", "riddenby", "description", "alias",
		"maxGainExp", "tnlExp", "clanLevel", "hr", "hrAdd", "realHr", "dr", "drAdd", "realDr",
		"luck", "luckAdd", "realLuck", "poison", "initiative", "isNoob", "noobOutfit",
	};
	const bool is_field = std::find_if(std::begin(kFieldNames), std::end(kFieldNames),
		[&key](const char *name) { return key == name; }) != std::end(kFieldNames);
	if (is_field)
	{
		auto *ch = ResolveChar(handle);
		if (!ch)
		{
			return FieldsNil(lua);
		}
		if (key == "remort")
		{
			return sol::make_object(lua, remort::GetRealRemort(ch));
		}
		if (key == "level")
		{
			return sol::make_object(lua, GetRealLevel(ch));
		}
		if (key == "clan")
		{
			const auto abbrev = CharClanAbbrev(ch);
			return abbrev.empty() ? FieldsNil(lua) : sol::make_object(lua, abbrev);
		}
		if (key == "clanRank")
		{
			const bool member = !ch->IsNpc() && CLAN(ch) && CLAN_MEMBER(ch);
			return sol::make_object(lua, member ? CLAN_MEMBER(ch)->rank_num : 0);
		}
		if (key == "clanLevel")
		{
			const bool member = !ch->IsNpc() && CLAN(ch) && CLAN_MEMBER(ch);
			return sol::make_object(lua, member ? CLAN(ch)->GetClanLevel() : 0);
		}
		if (key == "religion")
		{
			return sol::make_object(lua, static_cast<int>(GET_RELIGION(ch)));
		}
		if (key == "race")
		{
			return sol::make_object(lua, static_cast<int>(GET_RACE(ch)));
		}
		if (key == "align")
		{
			return sol::make_object(lua, alignment::GetAlignment(ch));
		}
		if (key == "rentable")
		{
			return sol::make_object(lua, ch->IsNpc() || !NORENTABLE(ch));
		}
		if (key == "agressor")
		{
			return sol::make_object(lua, ch->IsNpc() ? 0 : AGRESSOR(ch));
		}
		if (key == "isCharmice")
		{
			return sol::make_object(lua, IsCharmice(ch));
		}
		if (key == "isKiller")
		{
			return sol::make_object(lua, ch->IsFlagged(EPlrFlag::kKiller));
		}
		if (key == "isThief")
		{
			return sol::make_object(lua, ch->IsFlagged(EPlrFlag::kBurglar));
		}
		if (key == "linkdrop")
		{
			return sol::make_object(lua, !ch->IsNpc() && !ch->desc);
		}
		if (key == "loadRoom")
		{
			return sol::make_object(lua, ch->IsNpc() ? 0 : static_cast<int>(GET_LOADROOM(ch)));
		}
		if (key == "maxHpAdd")
		{
			return sol::make_object(lua, ch->get_hit_add());
		}
		if (key == "maxMana")
		{
			return sol::make_object(lua, Mana(GetRealWis(ch)));
		}
		if (key == "maxMove")
		{
			return sol::make_object(lua, ch->get_max_move());
		}
		if (key == "maxMoveAdd")
		{
			return sol::make_object(lua, ch->get_move_add());
		}
		if (key == "realMaxHp")
		{
			return sol::make_object(lua, ch->get_real_max_hit());
		}
		if (key == "realMaxMove")
		{
			return sol::make_object(lua, ch->get_real_max_move());
		}
		if (key == "wait")
		{
			return sol::make_object(lua, static_cast<int>(ch->get_wait()));
		}
		if (key == "age")
		{
			return sol::make_object(lua, ch->IsNpc() ? 0 : CalcCharAge(ch)->year + GET_AGE_ADD(ch));
		}
		if (key == "castSuccess")
		{
			return sol::make_object(lua, GET_CAST_SUCCESS(ch));
		}
		if (key == "will")
		{
			return sol::make_object(lua, CalcSaving(ch, ch, ESaving::kWill, false));
		}
		if (key == "reflex")
		{
			return sol::make_object(lua, CalcSaving(ch, ch, ESaving::kReflex, false));
		}
		if (key == "stability")
		{
			return sol::make_object(lua, CalcSaving(ch, ch, ESaving::kStability, false));
		}
		if (key == "critical")
		{
			return sol::make_object(lua, CalcSaving(ch, ch, ESaving::kCritical, false));
		}
		if (key == "ac")
		{
			return sol::make_object(lua, GET_AC(ch));
		}
		if (key == "acAdd")
		{
			return sol::make_object(lua, GET_AC_ADD(ch));
		}
		if (key == "realAc")
		{
			return sol::make_object(lua, GetRealAc(ch));
		}
		if (key == "hr")
		{
			return sol::make_object(lua, GET_HR(ch));
		}
		if (key == "hrAdd")
		{
			return sol::make_object(lua, GET_HR_ADD(ch));
		}
		if (key == "realHr")
		{
			return sol::make_object(lua, GET_REAL_HR(ch));
		}
		if (key == "dr")
		{
			return sol::make_object(lua, GET_DR(ch));
		}
		if (key == "drAdd")
		{
			return sol::make_object(lua, GET_DR_ADD(ch));
		}
		if (key == "realDr")
		{
			return sol::make_object(lua, GetRealDamroll(ch));
		}
		if (key == "luck")
		{
			return sol::make_object(lua, GetRealCha(ch) / 2);
		}
		if (key == "luckAdd")
		{
			return sol::make_object(lua, GET_LUCK(ch));
		}
		if (key == "realLuck")
		{
			return sol::make_object(lua, luck::Value(ch));
		}
		if (key == "poison")
		{
			return sol::make_object(lua, GET_POISON(ch));
		}
		if (key == "initiative")
		{
			return sol::make_object(lua, GET_INITIATIVE(ch));
		}
		if (key == "isNoob")
		{
			return sol::make_object(lua, Noob::is_noob(ch));
		}
		if (key == "noobOutfit")
		{
			return sol::make_object(lua, Noob::print_start_outfit(ch));
		}
		if (key == "sizeAdd")
		{
			return sol::make_object(lua, GET_SIZE_ADD(ch));
		}
		if (key == "realSize")
		{
			return sol::make_object(lua, GET_REAL_SIZE(ch));
		}
		if (key == "weight")
		{
			return sol::make_object(lua, GET_WEIGHT(ch));
		}
		if (key == "carryWeight")
		{
			return sol::make_object(lua, ch->GetCarryingWeight());
		}
		if (key == "canCarryWeight")
		{
			return sol::make_object(lua, CAN_CARRY_W(ch));
		}
		if (key == "riding")
		{
			return mount::HasHorse(ch, false) ? BuildCharView(lua, mount::GetHorse(ch), runtime) : FieldsNil(lua);
		}
		if (key == "riddenby")
		{
			if (!mount::IsHorse(ch) || !ch->has_master())
			{
				return FieldsNil(lua);
			}
			auto *rider = ch->get_master();
			if (!mount::IsOnHorse(rider) || mount::GetHorse(rider)->get_uid() != ch->get_uid())
			{
				return FieldsNil(lua);
			}
			return BuildCharView(lua, rider, runtime);
		}
		if (key == "description")
		{
			return sol::make_object(lua, ch->player_data.long_descr);
		}
		if (key == "alias")
		{
			return sol::make_object(lua, ch->GetCharAliases());
		}
		if (key == "maxGainExp")
		{
			return sol::make_object(lua, experience::max_exp_gain_pc(ch));
		}
		if (key == "tnlExp")
		{
			return sol::make_object(lua, experience::GetExpUntilNextLvl(ch, ch->GetLevel() + 1) - ch->get_exp());
		}
		if (key == "maxRemortSkill")
		{
			return sol::make_object(lua, CalcSkillRemortCap(ch));
		}
		return sol::make_object(lua, static_cast<int>(GET_SIZE(ch)));
	}

	if (key == "group")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &, const sol::object &) {
			return CharGroup(lua, runtime, ch);
		});
	}
	if (key == "inventory")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &, const sol::object &) {
			return CharInventory(lua, runtime, ch);
		});
	}
	if (key == "applyValue")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &apply, const sol::object &) {
			return CharApplyValue(lua, runtime, ch, apply);
		});
	}
	if (key == "statistic")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &category, const sol::object &) {
			return CharStatistic(lua, runtime, ch, category);
		});
	}
	if (key == "addStatistic")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &category,
			const sol::object &count) {
			return CharAddStatistic(lua, runtime, ch, category, count);
		});
	}
	if (key == "clearStatistic")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &category,
			const sol::object &) {
			return CharClearStatistic(lua, runtime, ch, category);
		});
	}
	if (key == "hasMobFlag")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &name, const sol::object &) {
			return CharHasMobFlag(lua, runtime, ch, name);
		});
	}
	if (key == "hasNpcFlag")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &name, const sol::object &) {
			return CharHasNpcFlag(lua, runtime, ch, name);
		});
	}
	if (key == "setMobFlag")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &name,
			const sol::object &value) {
			return CharSetFlag<EMobFlag>(lua, runtime, ch, name, value, "ch:setMobFlag", action_bits);
		});
	}
	if (key == "setNpcFlag")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &name,
			const sol::object &value) {
			return CharSetFlag<ENpcFlag>(lua, runtime, ch, name, value, "ch:setNpcFlag", function_bits);
		});
	}
	if (key == "roles")
	{
		auto *ch = ResolveChar(handle);
		return ch ? CharRoles(lua, ch) : FieldsNil(lua);
	}
	if (key == "hasRole")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &name, const sol::object &) {
			return CharHasRole(lua, runtime, ch, name);
		});
	}
	if (key == "isAlliance")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &name, const sol::object &) {
			if (!name.is<std::string>())
			{
				FieldsApiError(runtime, "ch:isAlliance: clan name must be a string");
				return sol::make_object(lua, false);
			}
			auto clan = name.as<std::string>();
			return sol::make_object(lua, ClanSystem::is_alliance(ch, clan.data()));
		});
	}
	if (key == "people")
	{
		auto *ch = ResolveChar(handle);
		if (!ch || ch->in_room == kNowhere)
		{
			return FieldsNil(lua);
		}
		for (auto *person : world[ch->in_room]->people)
		{
			if (!GET_INVIS_LEV(person))
			{
				return BuildCharView(lua, person, runtime);
			}
		}
		return FieldsNil(lua);
	}
	if (key == "setLoadRoom")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &vnum, const sol::object &) {
			if (ch->IsNpc())
			{
				FieldsApiError(runtime, "ch:setLoadRoom: character is an NPC");
				return FieldsNil(lua);
			}
			if (!vnum.is<int>() || GetRoomRnum(vnum.as<int>()) == kNowhere)
			{
				FieldsApiError(runtime, "ch:setLoadRoom: invalid room vnum");
				return FieldsNil(lua);
			}
			GET_LOADROOM(ch) = vnum.as<int>();
			ch->save_char();
			return sol::make_object(lua, true);
		});
	}
	if (key == "setDescription")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetDescription(runtime, ch, value);
		});
	}
	if (key == "setAlign")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetAlign(runtime, ch, value);
		});
	}
	if (key == "setReligion")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetReligion(runtime, ch, value);
		});
	}
	if (key == "setAlias")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetAlias(runtime, ch, value);
		});
	}
	if (key == "setName")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetShortName(runtime, ch, value);
		});
	}
	if (key == "setIname")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetNamePart(runtime, ch, grammar::ECase::kNom, "ch:setIname", value);
		});
	}
	if (key == "setRname")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetNamePart(runtime, ch, grammar::ECase::kGen, "ch:setRname", value);
		});
	}
	if (key == "setDname")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetNamePart(runtime, ch, grammar::ECase::kDat, "ch:setDname", value);
		});
	}
	if (key == "setVname")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetNamePart(runtime, ch, grammar::ECase::kAcc, "ch:setVname", value);
		});
	}
	if (key == "setTname")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetNamePart(runtime, ch, grammar::ECase::kIns, "ch:setTname", value);
		});
	}
	if (key == "setPname")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetNamePart(runtime, ch, grammar::ECase::kPre, "ch:setPname", value);
		});
	}
	if (key == "setMaxHpAdd")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetMaxHpAdd(runtime, ch, value);
		});
	}
	if (key == "setMaxHp")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetMaxHp(runtime, ch, value);
		});
	}
	if (key == "setMana")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetMana(runtime, ch, value);
		});
	}
	if (key == "setMaxMoveAdd")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetMaxMoveAdd(runtime, ch, value);
		});
	}
	if (key == "setCastSuccess")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetCastSuccess(runtime, ch, value);
		});
	}
	if (key == "setSizeAdd")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetSizeAdd(runtime, ch, value);
		});
	}
	if (key == "setAcAdd")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetAcAdd(runtime, ch, value);
		});
	}
	if (key == "setHrAdd")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetHrAdd(runtime, ch, value);
		});
	}
	if (key == "setDrAdd")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetDrAdd(runtime, ch, value);
		});
	}
	if (key == "setLuckAdd")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetLuckAdd(runtime, ch, value);
		});
	}
	if (key == "setPoison")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetPoison(runtime, ch, value);
		});
	}
	if (key == "setInitiative")
	{
		return FieldsBoolMethod(lua, handle, [runtime](CharData *ch, const sol::object &value, const sol::object &) {
			return CharSetInitiative(runtime, ch, value);
		});
	}
	if (key == "maxSkill")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &skill, const sol::object &) {
			return CharMaxSkill(lua, runtime, ch, skill);
		});
	}
	if (key == "skillAdd")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &skill, const sol::object &delta) {
			return CharSkillAdd(lua, runtime, ch, skill, delta);
		});
	}
	if (key == "spellTemp")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &spell, const sol::object &seconds) {
			return sol::make_object(lua, CharSpellTemp(runtime, ch, spell, seconds));
		});
	}
	if (key == "spellType")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &spell, const sol::object &) {
			return CharSpellType(lua, runtime, ch, spell);
		});
	}
	if (key == "spellCount")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &spell, const sol::object &) {
			return CharSpellCount(lua, runtime, ch, spell);
		});
	}
	if (key == "spellAdd")
	{
		return FieldsMethod(lua, handle, [&lua, runtime](CharData *ch, const sol::object &spell, const sol::object &delta) {
			return CharSpellAdd(lua, runtime, ch, spell, delta);
		});
	}
	return std::nullopt;
}

} // namespace lua_scripting

#endif // WITH_LUA_SCRIPTING

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
