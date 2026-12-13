#include "engine/scripting/lua/lua_char_affects.h"

#if defined(WITH_LUAJIT_PROTOTYPE)

#include "engine/entities/char_data.h"
#include "gameplay/affects/affect_data.h"
#include "gameplay/affects/affect_handler.h"
#include "gameplay/affects/affect_messages.h"
#include "gameplay/skills/skills.h"
#include "utils/utils_parse.h"

#include <stdexcept>

namespace lua_scripting {

namespace {

// Флаги, которые триггер может задать сам: как аффект тикает, чем снимается, баф это или дебаф.
// Остальные флаги аффекта всегда берутся из affects.xml.
const AffectFlags &TriggerSettableFlags()
{
	static const AffectFlags kSettable{
		kAfBattledec, kAfPulsedec, kAfSameTime, kAfDeadkeep,
		kAfDispellable, kAfCurable,
		kAfBuff, kAfDebuff
	};
	return kSettable;
}

bool ApiError(LuaRuntimeContext runtime, const std::string &message)
{
	return LogLuaApiError(runtime, message.c_str());
}

bool ReadName(const sol::object &value, std::string &out)
{
	if (!value.is<std::string>())
	{
		return false;
	}
	out = value.as<std::string>();
	return !out.empty();
}

// Список имён флагов, например { "kAfDispellable", "kAfBuff" }. Пустой список -- «без этих флагов».
bool ReadFlags(const sol::object &value, AffectFlags &out, std::string &error)
{
	if (!value.is<sol::table>())
	{
		error = "flags must be a list of flag names";
		return false;
	}
	const auto &settable = TriggerSettableFlags();
	for (const auto &entry : value.as<sol::table>())
	{
		if (!entry.second.is<std::string>())
		{
			error = "flags must be a list of flag names";
			return false;
		}
		const auto name = entry.second.as<std::string>();
		EAffFlag flag;
		try
		{
			flag = ITEM_BY_NAME<EAffFlag>(name);
		}
		catch (const std::out_of_range &)
		{
			error = "unknown flag '" + name + "'";
			return false;
		}
		if (!settable.get(flag))
		{
			error = "flag '" + name + "' comes from affects.xml and cannot be set by a trigger";
			return false;
		}
		out.set(flag);
	}
	return true;
}

// Срок в тех же единицах, что у DG dgaffect: у боевого аффекта, тикающего пульсами, -- раунды
// (игроку переводятся в его тики), у тикающего пульсами -- пульсы, у остальных -- как dgaffect.
int TriggerDuration(CharData *ch, int duration, const AffectFlags &flags)
{
	if (flags.get(kAfPulsedec) && flags.get(kAfBattledec))
	{
		return CalcDuration(ch, ch, ESkill::kUndefined, duration, 0, 0, 0);
	}
	if (flags.get(kAfPulsedec))
	{
		return duration;
	}
	return CalcDuration(ch, ch, ESkill::kUndefined, duration * 2, 0, 0, 0);
}

} // namespace

bool ResolveLuaAffectName(const std::string &name, EAffect &out)
{
	if (name.empty())
	{
		return false;
	}
	try
	{
		const auto affect = ITEM_BY_NAME<EAffect>(name);
		if (affect != EAffect::kUndefined)
		{
			out = affect;
			return true;
		}
	}
	catch (const std::out_of_range &)
	{
	}
	return affects::FindByShortDesc(name, out);
}

bool ResolveLuaApplyName(const std::string &name, EApply &out)
{
	if (name.empty())
	{
		return false;
	}
	try
	{
		const auto apply = ITEM_BY_NAME<EApply>(name);
		if (apply != EApply::kNone)
		{
			out = apply;
			return true;
		}
	}
	catch (const std::out_of_range &)
	{
	}
	// Индекс 0 -- «ничего»: прибавка к ничему апплаем не считается.
	if (const int index = search_block_by_words(name, apply_types); index > 0)
	{
		out = static_cast<EApply>(index);
		return true;
	}
	return false;
}

bool CharAddAffect(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &spec)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return ApiError(runtime, "ch:addAffect: invalid character");
	}
	if (!spec.is<sol::table>())
	{
		return ApiError(runtime, "ch:addAffect: expected a table { affect = ... } or { apply = ..., value = ... }");
	}
	const auto table = spec.as<sol::table>();
	const sol::object affect_name = table["affect"];
	const sol::object apply_name = table["apply"];
	const sol::object value = table["value"];
	const sol::object duration = table["duration"];
	const sol::object flags = table["flags"];

	if (affect_name.valid() == apply_name.valid())
	{
		return ApiError(runtime, "ch:addAffect: give exactly one of 'affect' or 'apply'");
	}
	if (!duration.is<int>() || duration.as<int>() <= 0)
	{
		return ApiError(runtime, "ch:addAffect: 'duration' must be a positive integer");
	}

	Affect<EApply> af;
	std::string name;
	if (apply_name.valid())
	{
		EApply location = EApply::kNone;
		if (!ReadName(apply_name, name) || !ResolveLuaApplyName(name, location))
		{
			return ApiError(runtime, "ch:addAffect: unknown apply '" + name + "'");
		}
		if (!value.is<int>())
		{
			return ApiError(runtime, "ch:addAffect: 'value' must be an integer for an apply");
		}
		// Прибавка из триггера -- общий тип «чары» (kWitchery), как у dgaffect.
		af.affect_type = EAffect::kWitchery;
		af.location = location;
		af.modifier = value.as<int>();
	}
	else
	{
		EAffect affect = EAffect::kUndefined;
		if (!ReadName(affect_name, name) || !ResolveLuaAffectName(name, affect))
		{
			return ApiError(runtime, "ch:addAffect: unknown affect '" + name + "'");
		}
		af.affect_type = affect;
		af.location = EApply::kNone;
		af.modifier = 0;
	}

	const AffectFlags &config = affects::AffectFlagsByType(af.affect_type);
	AffectFlags result = config;
	if (flags.valid())
	{
		AffectFlags given;
		std::string error;
		if (!ReadFlags(flags, given, error))
		{
			return ApiError(runtime, "ch:addAffect: " + error);
		}
		result.subtract(TriggerSettableFlags());
		result.merge(given);
	}

	af.duration = TriggerDuration(ch, duration.as<int>(), result);
	if (flags.valid())
	{
		af.battleflag = result;
		ImposeAffectWithOwnFlags(ch, af);
	}
	else
	{
		ImposeAffect(ch, af);
	}
	return true;
}

bool CharRemoveAffect(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &name)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return ApiError(runtime, "ch:removeAffect: invalid character");
	}
	std::string text;
	EAffect affect = EAffect::kUndefined;
	if (!ReadName(name, text) || !ResolveLuaAffectName(text, affect))
	{
		return ApiError(runtime, "ch:removeAffect: unknown affect '" + text + "'");
	}
	bool present = false;
	for (const auto &af : ch->affected)
	{
		if (af->affect_type == affect)
		{
			present = true;
			break;
		}
	}
	if (present)
	{
		RemoveAffectFromCharAndRecalculate(ch, affect);
	}
	return present;
}

bool CharRemoveApply(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &name)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return ApiError(runtime, "ch:removeApply: invalid character");
	}
	std::string text;
	EApply location = EApply::kNone;
	if (!ReadName(name, text) || !ResolveLuaApplyName(text, location))
	{
		return ApiError(runtime, "ch:removeApply: unknown apply '" + text + "'");
	}
	// Снимаем только прибавку из триггера к этому апплаю: у всех таких прибавок общий тип
	// kWitchery, и снятие по типу унесло бы их разом.
	bool removed = false;
	auto it = ch->affected.begin();
	while (it != ch->affected.end())
	{
		if ((*it)->affect_type == EAffect::kWitchery && (*it)->location == location)
		{
			it = RemoveAffect(ch, it);
			removed = true;
		}
		else
		{
			++it;
		}
	}
	if (removed)
	{
		affect_total(ch);
	}
	return removed;
}

sol::object CharAffectedBy(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle,
	const sol::object &name)
{
	auto *ch = ResolveChar(handle);
	std::string text;
	EAffect affect = EAffect::kUndefined;
	if (!ReadName(name, text) || !ResolveLuaAffectName(text, affect))
	{
		ApiError(runtime, "ch:affectedBy: unknown affect '" + text + "'");
		return sol::make_object(lua, sol::lua_nil);
	}
	if (!ch)
	{
		return sol::make_object(lua, false);
	}
	for (const auto &af : ch->affected)
	{
		if (af->affect_type == affect)
		{
			return sol::make_object(lua, true);
		}
	}
	return sol::make_object(lua, false);
}

sol::object CharAffectModifier(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle,
	const sol::object &affect, const sol::object &apply)
{
	auto *ch = ResolveChar(handle);
	std::string affect_text;
	std::string apply_text;
	EAffect affect_id = EAffect::kUndefined;
	EApply location = EApply::kNone;
	if (!ReadName(affect, affect_text) || !ResolveLuaAffectName(affect_text, affect_id))
	{
		ApiError(runtime, "ch:affectModifier: unknown affect '" + affect_text + "'");
		return sol::make_object(lua, sol::lua_nil);
	}
	if (!ReadName(apply, apply_text) || !ResolveLuaApplyName(apply_text, location))
	{
		ApiError(runtime, "ch:affectModifier: unknown apply '" + apply_text + "'");
		return sol::make_object(lua, sol::lua_nil);
	}
	if (ch)
	{
		for (const auto &af : ch->affected)
		{
			if (af->affect_type == affect_id && af->location == location)
			{
				return sol::make_object(lua, af->modifier);
			}
		}
	}
	return sol::make_object(lua, 0);
}

bool CharDispel(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !RemoveDispellableAffects(ch))
	{
		return false;
	}
	affect_total(ch);
	return true;
}

} // namespace lua_scripting

#endif // WITH_LUAJIT_PROTOTYPE

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
