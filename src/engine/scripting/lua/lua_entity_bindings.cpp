#include "engine/scripting/lua/lua_internal.h"
#include "engine/scripting/lua/lua_char_affects.h"
#include "engine/scripting/lua/lua_char_fields.h"

#if defined(WITH_LUA_SCRIPTING)

#include "administration/privilege.h"
#include "engine/network/msdp/msdp_services.h"
#include "gameplay/quests/journal.h"
#include "engine/core/comm.h"
#include "engine/core/char_handler.h"
#include "engine/core/obj_handler.h"
#include "engine/db/db.h"
#include "engine/db/global_objects.h"
#include "engine/db/obj_prototypes.h"
#include "engine/db/world_characters.h"
#include "engine/db/id.h"
#include "engine/db/world_objects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/obj_values_layout.h"
#include "engine/entities/room_data.h"
#include "engine/olc/olc.h"
#include "engine/scripting/dg_scripts.h"
#include "engine/structs/flag_data.h"
#include "engine/ui/cmd/do_follow.h"
#include "engine/ui/cmd/do_get.h"
#include "engine/ui/cmd_god/do_arena_restore.h"
#include "engine/ui/cmd_god/do_restore.h"
#include "engine/ui/interpreter.h"
#include "engine/core/target_resolver.h"
#include "gameplay/abilities/feats.h"
#include "gameplay/core/constants.h"
#include "gameplay/core/experience.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/fight/common.h"
#include "gameplay/fight/fight_constants.h"
#include "gameplay/fight/fight.h"
#include "gameplay/fight/fight_hit.h"
#include "gameplay/mechanics/damage.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/follow.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/illumination.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/mount.h"
#include "gameplay/mechanics/room_capacity.h"
#include "gameplay/mechanics/rune_stones.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/magic/spells.h"
#include "gameplay/skills/protect.h"
#include "gameplay/skills/skills.h"
#include "gameplay/statistics/money_drop.h"
#include "utils/grammar/gender.h"
#include "utils/native_text.h"
#include "utils/utils.h"
#include "utils/utils_string.h"

#include <algorithm>
#include <array>
#include <list>
#include <optional>
#include <sstream>
#include <tuple>
#include <type_traits>
#include <limits>

void ExtractTrigger(Trigger *trig);
extern std::list<combat_list_element> combat_list;

namespace lua_scripting {

namespace {

char kLuaViewHandleRegistryKey;

void PushViewHandleRegistry(lua_State *state)
{
	lua_pushlightuserdata(state, &kLuaViewHandleRegistryKey);
	lua_rawget(state, LUA_REGISTRYINDEX);
	if (lua_istable(state, -1))
	{
		return;
	}

	lua_pop(state, 1);
	lua_newtable(state);
	lua_newtable(state);
	lua_pushliteral(state, "__mode");
	lua_pushliteral(state, "k");
	lua_rawset(state, -3);
	lua_setmetatable(state, -2);

	lua_pushlightuserdata(state, &kLuaViewHandleRegistryKey);
	lua_pushvalue(state, -2);
	lua_rawset(state, LUA_REGISTRYINDEX);
}

void RegisterViewHandle(const sol::table &view, const LuaEntityHandle &handle)
{
	lua_State *state = view.lua_state();
	PushViewHandleRegistry(state);
	view.push();
	static_assert(std::is_trivially_destructible_v<LuaEntityHandle>);
	new (lua_newuserdata(state, sizeof(handle))) LuaEntityHandle(handle);
	lua_rawset(state, -3);
	lua_pop(state, 1);
}

std::optional<LuaEntityHandle> GetViewHandle(const sol::object &view)
{
	if (!view.is<sol::table>())
	{
		return std::nullopt;
	}

	lua_State *state = view.lua_state();
	PushViewHandleRegistry(state);
	view.push();
	lua_rawget(state, -2);
	const auto *handle = static_cast<const LuaEntityHandle *>(lua_touserdata(state, -1));
	std::optional<LuaEntityHandle> result;
	if (handle)
	{
		result = *handle;
	}
	lua_pop(state, 2);
	return result;
}

CharData *GetLuaCharFromObject(const sol::object &entity, LuaRuntimeContext)
{
	const auto handle = GetViewHandle(entity);
	return handle ? ResolveChar(*handle) : nullptr;
}

} // namespace

std::optional<LuaEntityHandle> GetLuaEntityHandle(const sol::object &entity)
{
	return GetViewHandle(entity);
}

// Имя или номер умения/заклинания из Lua; нужны и в lua_char_fields.cpp.
bool GetLuaSkillId(const sol::object &value, ESkill &skill_id)
{
	if (value.is<std::string>())
	{
		auto skill_name = value.as<std::string>();
		if (skill_name.empty())
		{
			return false;
		}
		skill_id = FixNameAndFindSkillId(skill_name.data());
		return MUD::Skills().IsValid(skill_id);
	}
	if (!value.is<int>())
	{
		return false;
	}

	const auto raw_id = value.as<int>();
	if (raw_id < to_underlying(ESkill::kFirst) || raw_id > to_underlying(ESkill::kLast))
	{
		return false;
	}

	skill_id = static_cast<ESkill>(raw_id);
	return true;
}

bool GetLuaSpellId(const sol::object &value, ESpell &spell_id)
{
	if (value.is<std::string>())
	{
		auto spell_name = value.as<std::string>();
		if (spell_name.empty())
		{
			return false;
		}
		spell_id = FixNameAndFindSpellId(spell_name);
		return spell_id != ESpell::kUndefined;
	}
	if (!value.is<int>())
	{
		return false;
	}

	const auto raw_id = value.as<int>();
	if (raw_id < to_underlying(ESpell::kFirst) || raw_id > to_underlying(ESpell::kLast))
	{
		return false;
	}

	spell_id = static_cast<ESpell>(raw_id);
	return true;
}

namespace {

bool GetLuaTurnValue(const sol::object &value, bool &enabled)
{
	if (value.is<bool>())
	{
		enabled = value.as<bool>();
		return true;
	}
	if (!value.is<std::string>())
	{
		return false;
	}

	const auto text = value.as<std::string>();
	if (text == "set")
	{
		enabled = true;
		return true;
	}
	if (text == "clear")
	{
		enabled = false;
		return true;
	}
	return false;
}

bool GetLuaFeatId(const sol::object &value, EFeat &feat_id)
{
	if (value.is<std::string>())
	{
		const auto feat_name = value.as<std::string>();
		if (feat_name.empty())
		{
			return false;
		}
		feat_id = FixNameAndFindFeatId(feat_name);
		return feat_id != EFeat::kUndefined;
	}
	if (!value.is<int>())
	{
		return false;
	}

	const auto raw_id = value.as<int>();
	if (raw_id <= to_underlying(EFeat::kUndefined) || raw_id > to_underlying(EFeat::kLast))
	{
		return false;
	}

	feat_id = static_cast<EFeat>(raw_id);
	return true;
}

bool GetLuaAffectId(const sol::object &value, EAffect &affect_id)
{
	if (!value.is<std::string>())
	{
		return false;
	}

	// Неизвестное имя -- false, а не исключение из ITEM_BY_NAME.
	return ResolveLuaAffectName(value.as<std::string>(), affect_id);
}

bool GetLuaDirection(const sol::object &value, int &dir)
{
	if (value.is<int>())
	{
		dir = value.as<int>();
		return dir >= 0 && dir < EDirection::kMaxDirNum;
	}
	if (!value.is<std::string>())
	{
		return false;
	}

	auto direction = value.as<std::string>();
	dir = search_block(direction.data(), dirs, false);
	if (dir < 0)
	{
		dir = search_block(direction.data(), dirs_rus, false);
	}
	return dir >= 0 && dir < EDirection::kMaxDirNum;
}

bool RemoveObjFromCurrentLocation(ObjData *obj)
{
	if (!obj)
	{
		return false;
	}
	if (obj->get_worn_by())
	{
		return UnequipChar(obj->get_worn_by(), obj->get_worn_on(), CharEquipFlags()) == obj;
	}
	if (obj->get_carried_by())
	{
		RemoveObjFromChar(obj);
		return true;
	}
	if (obj->get_in_obj())
	{
		RemoveObjFromObj(obj);
		return true;
	}
	if (obj->get_in_room() != kNowhere)
	{
		RemoveObjFromRoom(obj);
		return true;
	}

	return true;
}

bool AttachTriggerToScript(Script *script, int vnum, int attach_type)
{
	const auto rnum = GetTriggerRnum(vnum);
	if (!script || script->is_purged() || rnum < 0
		|| trig_index[rnum]->proto->get_script_language() != TriggerScriptLanguage::Lua
		|| trig_index[rnum]->proto->get_attach_type() != attach_type)
	{
		return false;
	}

	auto *trigger = read_trigger(rnum);
	if (!trigger)
	{
		return false;
	}
	if (!add_trigger(script, trigger, -1))
	{
		ExtractTrigger(trigger);
		return false;
	}

	return true;
}

bool DetachLuaTrigger(Script *script, int vnum)
{
	if (!script || script->is_purged())
	{
		return false;
	}
	auto *binding = script->script_trig_list.find_by_vnum(vnum);
	if (!binding || binding->get_script_language() != TriggerScriptLanguage::Lua)
	{
		return false;
	}
	if (GET_TRIG_DEPTH(binding))
	{
		// Keep the active instance alive just like an exec/run instance. Lookup
		// skips it immediately; the Lua engine releases it when the call ends.
		binding->is_runned = true;
		script->types = script->script_trig_list.get_type();
		return true;
	}
	return script->remove_trigger(vnum);
}

std::string GetCharName(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch ? ch->get_name() : "";
}

long GetCharUid(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch ? ch->get_uid() : 0;
}

int GetCharVnum(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return 0;
	}
	if (!ch->IsNpc())
	{
		return -1;
	}

	const auto rnum = ch->get_rnum();
	if (rnum < 0 || rnum > top_of_mobt)
	{
		return 0;
	}

	return mob_index[rnum].vnum;
}

CharData *GetCharLeader(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch && ch->has_master() ? ch->get_master() : nullptr;
}

sol::object CharSetLeader(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle,
	const sol::object &leader_object)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return sol::make_object(lua, sol::lua_nil);
	}
	if (!leader_object.valid() || leader_object == sol::lua_nil)
	{
		if (ch->has_master())
		{
			follow::StopFollower(ch, follow::kSfEmpty);
		}
		return sol::make_object(lua, sol::lua_nil);
	}
	auto *new_leader = GetLuaCharFromObject(leader_object, runtime);
	if (!new_leader)
	{
		LogLuaApiError(runtime, "ch:setLeader: invalid leader");
		return sol::make_object(lua, sol::lua_nil);
	}
	if (new_leader == ch || follow::CircleFollow(ch, new_leader))
	{
		return sol::make_object(lua, sol::lua_nil);
	}
	if (ch->has_master())
	{
		follow::StopFollower(ch, follow::kSfEmpty);
	}
	group::RemoveGroupFlags(ch);
	for (auto *f : ch->followers)
	{
		group::RemoveGroupFlags(f);
	}
	follow::AddFollower(new_leader, ch);
	return ch->get_master() == new_leader
		? BuildCharView(lua, new_leader, runtime)
		: sol::make_object(lua, sol::lua_nil);
}

int GetCharHp(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch ? ch->get_hit() : 0;
}

int GetCharMaxHp(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch ? ch->get_max_hit() : 0;
}

int GetCharMana(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch ? ch->mem_queue.stored : 0;
}

int GetCharMove(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch ? ch->get_move() : 0;
}

int GetCharRoomVnum(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	if (!ch || ch->in_room == kNowhere || ch->in_room < 0 || ch->in_room > top_of_world)
	{
		return 0;
	}

	return world[ch->in_room]->vnum;
}

bool IsCharNpc(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch && ch->IsNpc();
}

bool IsCharPc(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch && !ch->IsNpc();
}

bool IsCharImmortal(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch && privilege::IsImmortal(ch);
}

int GetCharClass(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch ? to_underlying(ch->GetClass()) : 0;
}

int GetCharSex(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch ? to_underlying(ch->get_sex()) : 0;
}

ObjData *GetCharEquipment(const LuaEntityHandle &handle, const sol::object &position)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !position.is<int>())
	{
		return nullptr;
	}

	const auto pos = position.as<int>();
	return pos >= 0 && pos < EEquipPos::kNumEquipPos ? GET_EQ(ch, pos) : nullptr;
}

ObjData *GetCharInventoryObject(const LuaEntityHandle &handle, const sol::object &target)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return nullptr;
	}

	if (target.is<int>())
	{
		const auto vnum = target.as<int>();
		for (auto *obj = ch->carrying; obj; obj = obj->get_next_content())
		{
			if (GET_OBJ_VNUM(obj) == vnum)
			{
				return obj;
			}
		}
		return nullptr;
	}

	if (target.is<std::string>())
	{
		const auto name = target.as<std::string>();
		return name.empty() ? nullptr : get_obj_in_list_vis(ch, name.c_str(), ch->carrying);
	}

	return nullptr;
}

bool CharLag(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &value, const sol::object &unit)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return LogLuaApiError(runtime, "lag: invalid character");
	}
	if (!value.is<int>())
	{
		return LogLuaApiError(runtime, "lag: value must be an integer");
	}

	const auto delay = value.as<int>();
	if (delay <= 0)
	{
		return LogLuaApiError(runtime, "lag: value must be positive");
	}
	if (privilege::IsImmortal(ch))
	{
		return true;
	}

	if (unit.get_type() == sol::type::lua_nil)
	{
		SetBattleLag(ch, delay);
		return true;
	}
	if (!unit.is<std::string>())
	{
		return LogLuaApiError(runtime, "lag: unit must be a string");
	}

	const auto unit_name = unit.as<std::string>();
	if (unit_name == "p")
	{
		SetWaitState(ch, delay);
		return true;
	}
	if (unit_name == "battle" || unit_name == "round")
	{
		SetBattleLag(ch, delay);
		return true;
	}

	return LogLuaApiError(runtime, "lag: unsupported unit");
}

std::optional<std::string> GetCharNamesField(const LuaEntityHandle &handle, const std::string &field_name)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return std::nullopt;
	}

	if (field_name == "name")
	{
		return GET_NAME(ch);
	}
	if (field_name == "iname")
	{
		return GET_PAD(ch, 0);
	}
	if (field_name == "rname")
	{
		return GET_PAD(ch, 1);
	}
	if (field_name == "dname")
	{
		return GET_PAD(ch, 2);
	}
	if (field_name == "vname")
	{
		return GET_PAD(ch, 3);
	}
	if (field_name == "tname")
	{
		return GET_PAD(ch, 4);
	}
	if (field_name == "pname")
	{
		return GET_PAD(ch, 5);
	}
	if (field_name == "UPname")
	{
		auto name = std::string(GET_NAME(ch));
		return utils::colorCAP(name);
	}
	if (field_name == "UPiname")
	{
		auto name = std::string(GET_PAD(ch, 0));
		return utils::colorCAP(name);
	}
	if (field_name == "UPrname")
	{
		auto name = std::string(GET_PAD(ch, 1));
		return utils::colorCAP(name);
	}
	if (field_name == "UPdname")
	{
		auto name = std::string(GET_PAD(ch, 2));
		return utils::colorCAP(name);
	}
	if (field_name == "UPvname")
	{
		auto name = std::string(GET_PAD(ch, 3));
		return utils::colorCAP(name);
	}
	if (field_name == "UPtname")
	{
		auto name = std::string(GET_PAD(ch, 4));
		return utils::colorCAP(name);
	}
	if (field_name == "UPpname")
	{
		auto name = std::string(GET_PAD(ch, 5));
		return utils::colorCAP(name);
	}

	if (field_name == "m")
	{
		return grammar::DativePronoun(ch->get_sex());
	}
	if (field_name == "s")
	{
		return grammar::PossessivePronoun(ch->get_sex());
	}
	if (field_name == "e")
	{
		return grammar::PersonalPronoun(ch->get_sex());
	}
	if (field_name == "g")
	{
		return grammar::SexEnding(ch->get_sex(), 1);
	}
	if (field_name == "u")
	{
		return grammar::SexEnding(ch->get_sex(), 2);
	}
	if (field_name == "w")
	{
		return grammar::SexEnding(ch->get_sex(), 3);
	}
	if (field_name == "q")
	{
		return grammar::SexEnding(ch->get_sex(), 4);
	}
	if (field_name == "y")
	{
		return grammar::SexEnding(ch->get_sex(), 5);
	}
	if (field_name == "a")
	{
		return grammar::SexEnding(ch->get_sex(), 6);
	}
	if (field_name == "r")
	{
		return grammar::SexEnding(ch->get_sex(), 7);
	}
	if (field_name == "x")
	{
		return grammar::SexEnding(ch->get_sex(), 8);
	}
	if (field_name == "h")
	{
		return grammar::InstrEnding(ch->get_sex());
	}

	return std::nullopt;
}

sol::object BuildCharNamesView(sol::state &lua, const LuaEntityHandle &handle)
{
	sol::table view = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, handle](sol::object, const std::string &key) -> sol::object {
		const auto value = GetCharNamesField(handle, key);
		return value ? sol::make_object(lua, *value) : sol::make_object(lua, sol::lua_nil);
	};
	metatable[sol::meta_function::new_index] = [](sol::this_state state) {
		return luaL_error(state, "CharData names Lua view is read-only");
	};
	view[sol::metatable_key] = metatable;
	return sol::make_object(lua, view);
}

bool CharHasAffect(const LuaEntityHandle &handle, const sol::object &affect)
{
	auto *ch = ResolveChar(handle);
	EAffect affect_id = EAffect::kUndefined;
	return ch && GetLuaAffectId(affect, affect_id) && AFF_FLAGGED(ch, affect_id);
}

bool CharSetAffect(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &affect,
	const sol::object &enabled)
{
	auto *ch = ResolveChar(handle);
	EAffect affect_id = EAffect::kUndefined;
	if (!ch || !GetLuaAffectId(affect, affect_id))
	{
		return LogLuaApiError(runtime, "ch:setAffect: unknown affect");
	}
	if (!enabled.is<bool>())
	{
		return LogLuaApiError(runtime, "ch:setAffect: value must be a boolean");
	}
	if (enabled.as<bool>())
	{
		AFF_FLAGS(ch).set(affect_id);
	}
	else
	{
		AFF_FLAGS(ch).unset(affect_id);
	}
	return true;
}

bool CharCanSee(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &target)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return false;
	}
	if (auto *victim = GetLuaCharFromObject(target, runtime))
	{
		return sight::CanSee(ch, victim);
	}
	const auto target_handle = GetViewHandle(target);
	const auto *obj = target_handle ? ResolveObj(*target_handle) : nullptr;
	return obj && sight::CanSeeObj(ch, obj);
}

bool ObjectVisibleToChar(const CharData *viewer, const ObjData *obj)
{
	if (!viewer || !obj)
	{
		return false;
	}
	if (!viewer->IsNpc() && viewer->IsFlagged(EPrf::kHolylight))
	{
		return true;
	}
	return viewer->in_room != kNowhere
		&& (!obj->has_flag(EObjFlag::kInvisible) || AFF_FLAGGED(viewer, EAffect::kDetectInvisible))
		&& !AFF_FLAGGED(viewer, EAffect::kBlind)
		&& (!is_dark(viewer->in_room)
			|| obj->has_flag(EObjFlag::kGlow)
			|| sight::CanSeeInDark(viewer)
			|| CanUseFeat(viewer, EFeat::kDarkReading));
}

bool CharCanBeSeen(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &viewer_object)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return false;
	}
	if (viewer_object.valid() && viewer_object != sol::lua_nil)
	{
		auto *viewer = GetLuaCharFromObject(viewer_object, runtime);
		return viewer && sight::CanSee(viewer, ch);
	}
	if (runtime.trigger && runtime.trigger->get_attach_type() == MOB_TRIGGER && runtime.owner)
	{
		return sight::CanSee(runtime.owner, ch);
	}
	return true;
}

bool ObjCanBeSeen(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &viewer_object)
{
	auto *obj = ResolveObj(handle);
	if (!obj)
	{
		return false;
	}
	if (!viewer_object.valid() || viewer_object == sol::lua_nil)
	{
		return true;
	}
	auto *viewer = GetLuaCharFromObject(viewer_object, runtime);
	return viewer && ObjectVisibleToChar(viewer, obj);
}

CharData *GetCharEnemy(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	return ch ? ch->GetEnemy() : nullptr;
}

CharData *GetNextCharInRoom(const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	if (!ch || ch->in_room < 0 || ch->in_room > top_of_world)
	{
		return nullptr;
	}
	auto &people = world[ch->in_room]->people;
	auto it = std::find(people.begin(), people.end(), ch);
	if (it == people.end())
	{
		return nullptr;
	}
	for (++it; it != people.end(); ++it)
	{
		if (!GET_INVIS_LEV(*it))
		{
			return *it;
		}
	}
	return nullptr;
}

sol::object BuildCharAttackers(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle)
{
	sol::table result = lua.create_table();
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return sol::make_object(lua, result);
	}
	int index = 1;
	for (const auto &entry : combat_list)
	{
		if (entry.deleted || !entry.ch || entry.ch->GetEnemy() != ch)
		{
			continue;
		}
		result[index++] = BuildCharView(lua, entry.ch, runtime);
	}
	return sol::make_object(lua, result);
}

long CurrencyRemovalAmount(long amount)
{
	return amount == std::numeric_limits<long>::min() ? std::numeric_limits<long>::max() : -amount;
}

long CharGold(const LuaEntityHandle &handle, const sol::object &delta)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return 0;
	}

	if (delta.is<long>())
	{
		const auto amount = delta.as<long>();
		if (amount > 0)
		{
			currencies::AddHand(*ch, currencies::kGold, amount);
		}
		else if (amount < 0)
		{
			currencies::RemoveHand(*ch, currencies::kGold, CurrencyRemovalAmount(amount));
		}
	}
	else if (delta.is<int>())
	{
		const auto amount = static_cast<long>(delta.as<int>());
		if (amount > 0)
		{
			currencies::AddHand(*ch, currencies::kGold, amount);
		}
		else if (amount < 0)
		{
			currencies::RemoveHand(*ch, currencies::kGold, CurrencyRemovalAmount(amount));
		}
	}

	return currencies::GetHand(*ch, currencies::kGold);
}

long CharBank(const LuaEntityHandle &handle, const sol::object &delta)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return 0;
	}

	const long before = currencies::GetBank(*ch, currencies::kGold);
	const long amount = delta.is<long>() ? delta.as<long>() : delta.is<int>() ? delta.as<int>() : 0;
	if (amount > 0)
	{
		currencies::AddBank(*ch, currencies::kGold, amount);
	}
	else if (amount < 0)
	{
		currencies::RemoveBank(*ch, currencies::kGold, CurrencyRemovalAmount(amount));
	}
	const long after = currencies::GetBank(*ch, currencies::kGold);
	const long diff = after - before;
	if (diff > 0)
	{
		split_or_clan_tax(ch, diff);
	}
	if (diff != 0 && !ch->IsNpc() && ch->in_room > 0)
	{
		MoneyDropStat::add(zone_table[world[ch->in_room]->zone_rn].vnum, diff);
	}
	return after;
}

// Без delta -- сколько валюты id на руках. С ненулевой delta -- как DG %actor.AddCurrency(id, N)%:
// начисляет или снимает, изменение игрока пишется в денежный лог. Неизвестная валюта -- nil.
sol::object CharCurrency(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle,
	const sol::object &id, const sol::object &delta)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !id.is<std::string>())
	{
		return sol::make_object(lua, sol::lua_nil);
	}

	const auto currency_id = id.as<std::string>();
	const auto &currency = currencies::FindByTextIdNoCase(currency_id);
	if (currency.GetId() < 0)
	{
		LogLuaApiError(runtime, ("ch:currency: unknown currency '" + currency_id + "'").c_str());
		return sol::make_object(lua, sol::lua_nil);
	}

	const auto &text_id = currency.GetTextId();
	if (delta.is<long>() && delta.as<long>() != 0)
	{
		const long amount = delta.as<long>();
		const long before = currencies::GetHand(*ch, text_id);
		if (amount > 0)
		{
			currencies::AddHand(*ch, text_id, amount);
		}
		else
		{
			currencies::RemoveHand(*ch, text_id, CurrencyRemovalAmount(amount));
		}
		const long change = currencies::GetHand(*ch, text_id) - before;
		if (change != 0 && !ch->IsNpc())
		{
			const long abs_change = change > 0 ? change : -change;
			mudlog(fmt::format("<{}> {{{}}} {} Lua-триггером {} {}. [Trigger: {}, Vnum: {}]",
					GET_PAD(ch, 0), GET_ROOM_VNUM(ch->in_room), change > 0 ? "получил" : "потерял",
					abs_change, currency.GetNameWithAmount(abs_change, grammar::ECase::kAcc),
					GetTriggerName(runtime.trigger), GetTriggerVnum(runtime.trigger)),
				NRM, kLvlGreatGod, MONEY_LOG, true);
		}
	}
	return sol::make_object(lua, currencies::GetHand(*ch, text_id));
}

// DG %actor.hitp(N)%: хиты не опускаются ниже 1.
bool SetCharHp(const LuaEntityHandle &handle, const sol::object &value)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !value.is<int>())
	{
		return false;
	}

	ch->set_hit(std::max(1, value.as<int>()));
	return true;
}

// DG %actor.move(N)%: очки движения не опускаются ниже 0.
bool SetCharMove(const LuaEntityHandle &handle, const sol::object &value)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !value.is<int>())
	{
		return false;
	}

	ch->set_move(std::max(0, value.as<int>()));
	return true;
}

// Без аргумента -- текущая позиция. С аргументом -- как DG %actor.position(N)%: позиция
// ограничивается допустимым диапазоном, всадника спешивают, бессмертных не трогают.
int CharPosition(const LuaEntityHandle &handle, const sol::object &value)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return 0;
	}

	if (value.is<int>() && !privilege::IsImmortal(ch))
	{
		const auto position = std::clamp(static_cast<EPosition>(value.as<int>()),
			EPosition::kPerish, --EPosition::kLast);
		if (mount::IsOnHorse(ch))
		{
			mount::Dismount(ch);
		}
		ch->SetPosition(position);
	}
	return static_cast<int>(ch->GetPosition());
}

// Без аргумента -- текущий опыт. С ненулевой дельтой -- как DG %actor.exp(+N)%/%actor.exp(-N)%:
// опыт начисляется через EndowExpToChar, изменение пишется в лог.
long CharExp(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &delta)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return 0;
	}

	if (delta.is<int>() && delta.as<int>() != 0)
	{
		const int amount = delta.as<int>();
		experience::EndowExpToChar(ch, amount);
		mudlog(fmt::format("SCRIPT_LOG (exp) у {} {} опыт на {} в Lua-триггере {}",
				GET_NAME(ch), amount > 0 ? "увеличен" : "уменьшен", std::abs(amount),
				GetTriggerVnum(runtime.trigger)),
			BRF, kLvlGreatGod, ERRLOG, true);
	}
	return ch->get_exp();
}

bool TeleportChar(const LuaEntityHandle &handle, const sol::object &room)
{
	auto *ch = ResolveChar(handle);
	const auto room_rnum = GetRoomFromLua(room);
	if (!ch || !IsValidRoom(MakeLuaRoomView(room_rnum)))
	{
		return false;
	}

	if (ch->in_room != kNowhere)
	{
		RemoveCharFromRoom(ch);
	}
	PlaceCharToRoom(ch, room_rnum);
	return true;
}

int CharSkill(const LuaEntityHandle &handle, const sol::object &skill, const sol::object &value)
{
	auto *ch = ResolveChar(handle);
	ESkill skill_id = ESkill::kUndefined;
	if (!ch || !GetLuaSkillId(skill, skill_id))
	{
		return 0;
	}
	if (value.is<int>())
	{
		SetSkill(ch, skill_id, value.as<int>());
	}
	return GetSkill(ch, skill_id);
}

int ObjGetSkill(const LuaEntityHandle &handle, const sol::object &skill)
{
	auto *obj = ResolveObj(handle);
	ESkill skill_id = ESkill::kUndefined;
	if (!obj || !GetLuaSkillId(skill, skill_id))
	{
		return 0;
	}
	return obj->get_skill(skill_id);
}

bool ObjSetSkill(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &skill,
	const sol::object &value)
{
	auto *obj = ResolveObj(handle);
	ESkill skill_id = ESkill::kUndefined;
	if (!obj || !GetLuaSkillId(skill, skill_id))
	{
		return false;
	}
	if (!value.is<int>())
	{
		LogLuaApiError(runtime, "obj:setSkill: value must be a number");
		return false;
	}
	obj->set_skill(skill_id, value.as<int>());
	return true;
}

sol::object ObjApply(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle,
	const sol::object &name, const sol::object &value)
{
	auto *obj = ResolveObj(handle);
	EApply location = EApply::kNone;
	if (!obj || !name.is<std::string>() || !ResolveLuaApplyName(name.as<std::string>(), location))
	{
		LogLuaApiError(runtime, "obj:apply: unknown apply");
		return sol::make_object(lua, sol::lua_nil);
	}
	if (value == sol::lua_nil)
	{
		for (size_t i = 0; i < kMaxObjAffect; ++i)
		{
			const auto &affected = obj->get_affected(i);
			if (affected.modifier != 0 && affected.location == location)
			{
				return sol::make_object(lua, affected.modifier);
			}
		}
		return sol::make_object(lua, 0);
	}
	if (!value.is<int>())
	{
		LogLuaApiError(runtime, "obj:apply: value must be a number");
		return sol::make_object(lua, sol::lua_nil);
	}
	const auto new_modifier = value.as<int>();
	for (size_t i = 0; i < kMaxObjAffect; ++i)
	{
		const auto &affected = obj->get_affected(i);
		if (affected.location == location && affected.modifier != 0)
		{
			obj->set_affected_modifier(i, new_modifier);
			return sol::make_object(lua, new_modifier);
		}
	}
	if (new_modifier != 0)
	{
		for (size_t i = 0; i < kMaxObjAffect; ++i)
		{
			if (obj->get_affected(i).modifier == 0)
			{
				obj->set_affected_location(i, location);
				obj->set_affected_modifier(i, new_modifier);
				return sol::make_object(lua, new_modifier);
			}
		}
	}
	return sol::make_object(lua, 0);
}

sol::object ObjHasExtraFlag(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle,
	const sol::object &name)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !name.is<std::string>())
	{
		LogLuaApiError(runtime, "obj:hasFlag: invalid object or flag name");
		return sol::make_object(lua, sol::lua_nil);
	}
	const auto flag_name = name.as<std::string>();
	const Bitvector flag = ext_search_block(flag_name.c_str(), extra_bits, false);
	if (!flag)
	{
		LogLuaApiError(runtime, ("obj:hasFlag: unknown flag '" + flag_name + "'").c_str());
		return sol::make_object(lua, sol::lua_nil);
	}
	return sol::make_object(lua, obj->get_extra_flags().test_index(
		bitset_flags_detail::packed_to_index(static_cast<std::uint32_t>(flag))));
}

bool ObjSetExtraFlag(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &name,
	const sol::object &enabled)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !name.is<std::string>())
	{
		return LogLuaApiError(runtime, "obj:setFlag: invalid object or flag name");
	}
	if (!enabled.is<bool>())
	{
		return LogLuaApiError(runtime, "obj:setFlag: flag value must be a boolean");
	}
	const auto flag_name = name.as<std::string>();
	const Bitvector flag = ext_search_block(flag_name.c_str(), extra_bits, false);
	if (!flag)
	{
		return LogLuaApiError(runtime, ("obj:setFlag: unknown flag '" + flag_name + "'").c_str());
	}
	const auto index = bitset_flags_detail::packed_to_index(static_cast<std::uint32_t>(flag));
	auto flags = obj->get_extra_flags();
	if (enabled.as<bool>())
	{
		flags.set_index(index);
	}
	else
	{
		flags.unset_index(index);
	}
	obj->set_extra_flags(flags);
	return true;
}

sol::object ObjHasAffectFlag(sol::state &lua, LuaRuntimeContext runtime, const LuaEntityHandle &handle,
	const sol::object &name)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !name.is<std::string>())
	{
		LogLuaApiError(runtime, "obj:hasAffectFlag: invalid object or flag name");
		return sol::make_object(lua, sol::lua_nil);
	}
	const auto flag_name = name.as<std::string>();
	const Bitvector flag = ext_search_block(flag_name.c_str(), equipment_affects, false);
	if (!flag)
	{
		LogLuaApiError(runtime, ("obj:hasAffectFlag: unknown flag '" + flag_name + "'").c_str());
		return sol::make_object(lua, sol::lua_nil);
	}
	return sol::make_object(lua, obj->get_affect_flags().test_index(
		bitset_flags_detail::packed_to_index(static_cast<std::uint32_t>(flag))));
}

bool ObjSetAffectFlag(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &name,
	const sol::object &enabled)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !name.is<std::string>())
	{
		return LogLuaApiError(runtime, "obj:setAffectFlag: invalid object or flag name");
	}
	if (!enabled.is<bool>())
	{
		return LogLuaApiError(runtime, "obj:setAffectFlag: flag value must be a boolean");
	}
	const auto flag_name = name.as<std::string>();
	const Bitvector flag = ext_search_block(flag_name.c_str(), equipment_affects, false);
	if (!flag)
	{
		return LogLuaApiError(runtime, ("obj:setAffectFlag: unknown flag '" + flag_name + "'").c_str());
	}
	const auto index = bitset_flags_detail::packed_to_index(static_cast<std::uint32_t>(flag));
	auto flags = obj->get_affect_flags();
	if (enabled.as<bool>())
	{
		flags.set_index(index);
	}
	else
	{
		flags.unset_index(index);
	}
	obj->SetEquipmentAffectFlags(flags);
	return true;
}

bool CharSkillTurn(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &skill,
	const sol::object &value)
{
	auto *ch = ResolveChar(handle);
	ESkill skill_id = ESkill::kUndefined;
	bool enabled = false;
	if (!ch || !GetLuaSkillId(skill, skill_id) || !GetLuaTurnValue(value, enabled))
	{
		return false;
	}
	if (MUD::Class(ch->GetClass()).skills[skill_id].IsUnavailable())
	{
		return false;
	}

	const int before = GetSkillBonus(ch, skill_id);
	if (before)
	{
		if (!enabled)
		{
			SetSkill(ch, skill_id, 0);
		}
	}
	else if (enabled)
	{
		SetSkill(ch, skill_id, 5);
	}
	const int after = GetSkillBonus(ch, skill_id);
	if (after != before)
	{
		LogLuaCharChange(runtime, ch, fmt::format("skillTurn: умение '{}' {} -> {}",
			MUD::Skill(skill_id).GetName(), before, after));
	}
	return true;
}

bool CharSpellTurn(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &spell,
	const sol::object &value)
{
	auto *ch = ResolveChar(handle);
	ESpell spell_id = ESpell::kUndefined;
	bool enabled = false;
	if (!ch || !GetLuaSpellId(spell, spell_id) || !GetLuaTurnValue(value, enabled) || !CanGetSpell(ch, spell_id))
	{
		return false;
	}

	const bool knew = IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kKnow);
	if (knew)
	{
		if (!enabled)
		{
			REMOVE_BIT(GET_SPELL_TYPE(ch, spell_id), ESpellType::kKnow);
			if (!IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kTemp))
			{
				GET_SPELL_MEM(ch, spell_id) = 0;
			}
		}
	}
	else if (enabled)
	{
		SET_BIT(GET_SPELL_TYPE(ch, spell_id), ESpellType::kKnow);
	}
	if (knew != enabled)
	{
		LogLuaCharChange(runtime, ch, fmt::format("spellTurn: заклинание '{}' {}",
			MUD::Spell(spell_id).GetCName(), enabled ? "выучено" : "забыто"));
	}
	return true;
}

bool CharCanGetSkill(const LuaEntityHandle &handle, const sol::object &skill)
{
	auto *ch = ResolveChar(handle);
	ESkill skill_id = ESkill::kUndefined;
	return ch && GetLuaSkillId(skill, skill_id) && CanGetSkill(ch, skill_id);
}

bool CharCanGetSpell(const LuaEntityHandle &handle, const sol::object &spell)
{
	auto *ch = ResolveChar(handle);
	ESpell spell_id = ESpell::kUndefined;
	return ch && GetLuaSpellId(spell, spell_id) && CanGetSpell(ch, spell_id);
}

bool CharCanGetFeat(const LuaEntityHandle &handle, const sol::object &feat)
{
	auto *ch = ResolveChar(handle);
	EFeat feat_id = EFeat::kUndefined;
	return ch && GetLuaFeatId(feat, feat_id) && CanGetFeat(ch, feat_id);
}

bool CharAttack(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &target)
{
	auto *ch = ResolveChar(handle);
	auto *victim = GetLuaCharFromObject(target, runtime);
	if (!ch || !victim || victim == ch || ch->IsFlagged(EMobFlag::kNoFight)
		|| AFF_FLAGGED(ch, EAffect::kCharmed))
	{
		return false;
	}

	if (ch->GetEnemy())
	{
		if (victim == ch->GetEnemy())
		{
			return false;
		}
		victim = TryToFindProtector(victim, ch);
		SwitchEnemy(ch, victim);
		SetWait(ch, 2, true);
		return true;
	}

	hit(ch, victim, ESkill::kUndefined, fight::kMainHand);
	return true;
}

bool CharFeat(const LuaEntityHandle &handle, const sol::object &feat, const sol::object &value)
{
	auto *ch = ResolveChar(handle);
	EFeat feat_id = EFeat::kUndefined;
	if (!ch || !GetLuaFeatId(feat, feat_id))
	{
		return false;
	}
	if (value.is<bool>())
	{
		if (value.as<bool>())
		{
			ch->SetFeat(feat_id);
		}
		else
		{
			ch->UnsetFeat(feat_id);
		}
	}
	return ch->HaveFeat(feat_id);
}

bool AttachTriggerToChar(const LuaEntityHandle &handle, const sol::object &vnum)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !ch->IsNpc() || !vnum.is<int>())
	{
		return false;
	}

	const auto result = AttachTriggerToScript(SCRIPT(ch).get(), vnum.as<int>(), MOB_TRIGGER);
	if (result)
	{
		timechange_register_mob(ch);
		character_list.update_random_trigger_mob(ch);
	}
	return result;
}

bool DetachTriggerFromChar(const LuaEntityHandle &handle, const sol::object &vnum)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !ch->IsNpc() || !vnum.is<int>()
		|| !DetachLuaTrigger(SCRIPT(ch).get(), vnum.as<int>()))
	{
		return false;
	}
	if (!IS_SET(SCRIPT(ch)->types, MTRIG_TIMECHANGE))
	{
		timechange_unregister_mob(ch);
	}
	return true;
}

bool SendToChar(const LuaEntityHandle &handle, const sol::object &message)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !ch->desc || !message.is<std::string>())
	{
		return false;
	}

	const auto text = message.as<std::string>();
	if (text.empty())
	{
		return false;
	}

	SendMsgToChar(text + "\r\n", ch);
	return true;
}

bool ForceCharCommand(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &command)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return LogLuaApiError(runtime, "force: invalid character");
	}
	if (!command.is<std::string>())
	{
		return LogLuaApiError(runtime, "force: command must be a string");
	}

	auto text = command.as<std::string>();
	utils::Trim(text);
	if (text.empty())
	{
		return LogLuaApiError(runtime, "force: empty command");
	}
	if (text.size() >= kMaxInputLength)
	{
		return LogLuaApiError(runtime, "force: command is too long");
	}
	if (!ch->IsNpc() && !ch->desc)
	{
		return LogLuaApiError(runtime, "force: player has no descriptor");
	}
	if (!ch->IsNpc() && GetRealLevel(ch) >= kLvlImmortal)
	{
		return LogLuaApiError(runtime, "force: immortal target");
	}

	std::array<char, kMaxInputLength> command_buffer{};
	std::copy(text.begin(), text.end(), command_buffer.begin());

	command_interpreter(ch, command_buffer.data());
	return true;
}

bool RewardDailyQuest(const LuaEntityHandle &handle, const sol::object &id)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !id.is<int>())
	{
		return false;
	}

	if (IsCharmice(ch))
	{
		if (!ch->has_master())
		{
			return false;
		}
		ch->get_master()->dquest(id.as<int>());
		return true;
	}

	ch->dquest(id.as<int>());
	return true;
}

bool HasQuest(const LuaEntityHandle &handle, const sol::object &id)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !id.is<int>())
	{
		return false;
	}

	const auto quest_id = id.as<int>();
	return quest_id > 0 && ch->quested_get(quest_id);
}

std::string GetQuest(const LuaEntityHandle &handle, const sol::object &id)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !id.is<int>())
	{
		return "";
	}

	const auto quest_id = id.as<int>();
	return quest_id > 0 ? ch->quested_get_text(quest_id) : "";
}

bool SetQuest(const LuaEntityHandle &handle, const sol::object &id, const sol::object &text)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !id.is<int>() || !text.is<std::string>())
	{
		return false;
	}

	const auto quest_id = id.as<int>();
	if (quest_id <= 0)
	{
		return false;
	}

	auto quest_text = text.as<std::string>();
	ch->quested_add(ch, quest_id, quest_text.data());
	return ch->quested_get(quest_id);
}

bool UnsetQuest(const LuaEntityHandle &handle, const sol::object &id)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !id.is<int>())
	{
		return false;
	}

	const auto quest_id = id.as<int>();
	return quest_id > 0 && ch->quested_remove(quest_id);
}

bool ActFromChar(
	LuaRuntimeContext runtime,
	const LuaEntityHandle &handle,
	const sol::object &message,
	const sol::object &options)
{
	auto *ch = ResolveChar(handle);
	if (!ch || !message.is<std::string>())
	{
		return false;
	}

	const auto text = message.as<std::string>();
	if (text.empty())
	{
		return false;
	}

	auto target = kToRoom;
	CharData *victim = nullptr;
	bool hide_invisible = false;
	if (options.is<sol::table>())
	{
		sol::table table = options;
		const sol::object victim_object = table["victim"];
		victim = GetLuaCharFromObject(victim_object, runtime);
		const sol::object hide_invisible_object = table["hideInvisible"];
		if (hide_invisible_object.is<bool>())
		{
			hide_invisible = hide_invisible_object.as<bool>();
		}
		const sol::object to = table["to"];
		if (to.is<std::string>())
		{
			const auto to_value = to.as<std::string>();
			if (to_value == "char")
			{
				target = kToChar;
			}
			else if (to_value == "victim")
			{
				target = kToVict;
			}
			else if (to_value == "notvictim")
			{
				target = kToNotVict;
			}
			else if (to_value != "room")
			{
				return LogLuaApiError(runtime, "act: invalid target");
			}
		}
	}
	if ((target == kToVict || target == kToNotVict) && !victim)
	{
		return LogLuaApiError(runtime, "act: victim target requires valid victim");
	}

	act(text.c_str(), hide_invisible, ch, nullptr, victim, target);
	return true;
}

int GetRoomVnum(const LuaRoomView &view)
{
	return IsValidRoom(view) ? view.vnum : 0;
}

std::string GetRoomName(const LuaRoomView &view)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	return room_rnum != kNowhere && world[room_rnum]->name ? world[room_rnum]->name : "";
}

bool SetRoomName(LuaRuntimeContext runtime, const LuaRoomView &view, const sol::object &name)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	if (room_rnum == kNowhere || !name.is<std::string>())
	{
		return LogLuaApiError(runtime, "room:setName: invalid room or name");
	}
	auto text = name.as<std::string>();
	if (native_text::char_count(text) > MAX_ROOM_NAME)
	{
		text.resize(native_text::char_offset(text, MAX_ROOM_NAME - 1));
	}
	world[room_rnum]->set_name(text);
	return true;
}

bool EchoToRoom(const LuaRoomView &view, const sol::object &message)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	if (room_rnum == kNowhere || !message.is<std::string>())
	{
		return false;
	}

	const auto text = message.as<std::string>();
	if (text.empty())
	{
		return false;
	}

	SendMsgToRoom(text.c_str(), room_rnum, 0);
	return true;
}

bool AsoundToRoom(const LuaRoomView &view, const sol::object &message)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	if (room_rnum == kNowhere || !message.is<std::string>())
	{
		return false;
	}
	const auto text = message.as<std::string>();
	if (text.empty())
	{
		return false;
	}
	for (int door = 0; door < EDirection::kMaxDirNum; ++door)
	{
		const auto &exit = world[room_rnum]->dir_option[door];
		if (!exit || !IsValidRoom(MakeLuaRoomView(exit->to_room())) || exit->to_room() == room_rnum)
		{
			continue;
		}
		SendMsgToRoom(text.c_str(), exit->to_room(), 0);
	}
	return true;
}

bool MoveCharForDgTeleport(CharData *ch, RoomRnum target, bool look, bool greet)
{
	if (!ch || ch->in_room == kNowhere || ch->in_room == target)
	{
		return false;
	}

	RemoveCharFromRoom(ch);
	PlaceCharToRoom(ch, target);
	if (look && !ch->IsNpc())
	{
		sight::look_at_room(ch, true);
	}
	if (greet)
	{
		greet_mtrigger(ch, -1);
		greet_otrigger(ch, -1);
	}
	return true;
}

struct LuaTeleportOptions
{
	bool horse = true;
	bool followers = false;
};

bool ParseLuaTeleportOptions(LuaRuntimeContext runtime, const sol::object &raw, LuaTeleportOptions &options)
{
	if (!raw.valid() || raw.get_type() == sol::type::none || raw.get_type() == sol::type::lua_nil)
	{
		return true;
	}
	if (!raw.is<sol::table>())
	{
		return LogLuaApiError(runtime, "room:teleportCharacters: options must be a table");
	}
	sol::table table = raw;
	const sol::object horse = table["horse"];
	if (horse.valid() && horse.get_type() != sol::type::lua_nil)
	{
		if (!horse.is<bool>())
		{
			return LogLuaApiError(runtime, "room:teleportCharacters: horse must be boolean");
		}
		options.horse = horse.as<bool>();
	}
	const sol::object followers = table["followers"];
	if (followers.valid() && followers.get_type() != sol::type::lua_nil)
	{
		if (!followers.is<bool>())
		{
			return LogLuaApiError(runtime, "room:teleportCharacters: followers must be boolean");
		}
		options.followers = followers.as<bool>();
	}
	return true;
}

bool DgTeleportSingleChar(CharData *ch, RoomRnum source, RoomRnum target, const LuaTeleportOptions &options)
{
	if (!ch || ch->in_room != source || ch->in_room == target)
	{
		return false;
	}

	bool onhorse = false;
	if (IsCharmice(ch) && ch->has_master() && ch->in_room == ch->get_master()->in_room)
	{
		ch = ch->get_master();
	}

	const auto people_copy = world[ch->in_room]->people;
	for (const auto charmee : people_copy)
	{
		if (IsCharmice(charmee) && charmee->get_master() == ch)
		{
			MoveCharForDgTeleport(charmee, target, false, false);
		}
	}

	if (options.horse && mount::GetHorse(ch) && (mount::IsOnHorse(ch) || mount::HasHorse(ch, true)))
	{
		MoveCharForDgTeleport(mount::GetHorse(ch), target, false, false);
		onhorse = true;
	}

	if (options.followers)
	{
		for (auto *follower : ch->followers)
		{
			if (follower && follower->in_room == source && follower->IsNpc())
			{
				MoveCharForDgTeleport(follower, target, false, false);
			}
		}
	}

	MoveCharForDgTeleport(ch, target, true, true);
	if (!onhorse)
	{
		mount::Dismount(ch);
	}
	return true;
}

bool DgTeleportRoomPeople(LuaRoomView source, RoomRnum target, bool chars_only, bool move_horse)
{
	const auto source_rnum = ResolveLuaRoomRnum(source);
	if (source_rnum == kNowhere || !IsValidRoom(MakeLuaRoomView(target)))
	{
		return false;
	}

	bool moved = false;
	CharData *lastchar = nullptr;
	const auto people_copy = world[source_rnum]->people;
	for (auto *ch : people_copy)
	{
		if (!ch || ch->in_room != source_rnum)
		{
			continue;
		}
		if (chars_only && ch->IsNpc() && !IsCharmice(ch))
		{
			continue;
		}
		if (ch->in_room == target)
		{
			continue;
		}

		bool onhorse = false;
		if (chars_only && move_horse && mount::GetHorse(ch) && (mount::IsOnHorse(ch) || mount::HasHorse(ch, true)))
		{
			MoveCharForDgTeleport(mount::GetHorse(ch), target, false, false);
			onhorse = true;
		}

		moved = MoveCharForDgTeleport(ch, target, true, false) || moved;
		if (chars_only && !onhorse)
		{
			mount::Dismount(ch);
		}
		if (!ch->IsNpc())
		{
			lastchar = ch;
		}
	}

	if (lastchar)
	{
		greet_mtrigger(lastchar, -1);
		greet_otrigger(lastchar, -1);
	}
	return moved;
}

bool DgTeleportFromRoom(LuaRuntimeContext runtime, LuaRoomView source, const sol::object &target,
	const sol::object &room, const sol::object &raw_options)
{
	const auto source_rnum = ResolveLuaRoomRnum(source);
	if (source_rnum == kNowhere)
	{
		return LogLuaApiError(runtime, "room:teleportCharacters: invalid source room");
	}

	const auto room_rnum = GetRoomFromLua(room);
	if (!IsValidRoom(MakeLuaRoomView(room_rnum)))
	{
		return LogLuaApiError(runtime, "room:teleportCharacters: invalid target room");
	}
	LuaTeleportOptions options;
	if (!ParseLuaTeleportOptions(runtime, raw_options, options))
	{
		return false;
	}

	if (target.is<std::string>())
	{
		const auto target_name = target.as<std::string>();
		if (target_name == "all")
		{
			return DgTeleportRoomPeople(source, room_rnum, false, options.horse);
		}
		if (target_name == "allchar")
		{
			return DgTeleportRoomPeople(source, room_rnum, true, options.horse);
		}
		return LogLuaApiError(runtime, "room:teleportCharacters: string target must be all or allchar");
	}

	auto *ch = GetLuaCharFromObject(target, runtime);
	if (!ch)
	{
		return LogLuaApiError(runtime, "room:teleportCharacters: target must be all, allchar, or Char");
	}
	return DgTeleportSingleChar(ch, source_rnum, room_rnum, options);
}

int CountRoomPeople(LuaRoomView room)
{
	const auto room_rnum = ResolveLuaRoomRnum(room);
	if (room_rnum == kNowhere)
	{
		return 0;
	}
	return static_cast<int>(world[room_rnum]->people.size());
}

CharData *GetRoomPersonAt(LuaRoomView room, int index)
{
	const auto room_rnum = ResolveLuaRoomRnum(room);
	if (room_rnum == kNowhere)
	{
		return nullptr;
	}
	if (index <= 0)
	{
		return nullptr;
	}
	int current = 1;
	for (auto *ch : world[room_rnum]->people)
	{
		if (current++ == index)
		{
			return ch;
		}
	}
	return nullptr;
}

enum class RoomCharListMode { kPlayers, kMobs, kChars, kAll };

sol::object BuildRoomCharList(sol::state &lua, LuaRoomView room, LuaRuntimeContext runtime, RoomCharListMode mode,
	const CharData *exclude = nullptr)
{
	sol::table result = lua.create_table();
	const auto room_rnum = ResolveLuaRoomRnum(room);
	if (room_rnum == kNowhere)
	{
		return sol::make_object(lua, result);
	}
	int index = 1;
	for (auto *ch : world[room_rnum]->people)
	{
		if (ch == exclude || GET_INVIS_LEV(ch))
		{
			continue;
		}
		const bool charmed = mount::IsHorse(ch) || AFF_FLAGGED(ch, EAffect::kCharmed);
		bool include = false;
		if (mode == RoomCharListMode::kAll)
		{
			include = true;
		}
		else if (mode == RoomCharListMode::kPlayers)
		{
			include = !ch->IsNpc();
		}
		else if (mode == RoomCharListMode::kChars)
		{
			include = !ch->IsNpc() || charmed;
		}
		else
		{
			include = ch->IsNpc() && !charmed;
		}
		if (include)
		{
			result[index++] = BuildCharView(lua, ch, runtime);
		}
	}
	return sol::make_object(lua, result);
}

RoomRnum GetObjListRoomRnum(const ObjData *obj)
{
	if (obj->get_in_room() != kNowhere)
	{
		return obj->get_in_room();
	}
	if (obj->get_carried_by())
	{
		return obj->get_carried_by()->in_room;
	}
	if (obj->get_worn_by())
	{
		return obj->get_worn_by()->in_room;
	}
	return obj->get_in_obj() ? GetObjListRoomRnum(obj->get_in_obj()) : kNowhere;
}

sol::object BuildObjCharList(sol::state &lua, const LuaEntityHandle &handle, LuaRuntimeContext runtime,
	RoomCharListMode mode)
{
	auto *obj = ResolveObj(handle);
	if (!obj)
	{
		return sol::make_object(lua, lua.create_table());
	}
	return BuildRoomCharList(lua, MakeLuaRoomView(GetObjListRoomRnum(obj)), runtime, mode);
}

int CountRoomObjects(LuaRoomView room)
{
	const auto room_rnum = ResolveLuaRoomRnum(room);
	if (room_rnum == kNowhere)
	{
		return 0;
	}
	return static_cast<int>(world[room_rnum]->contents.size());
}

ObjData *GetRoomObjectAt(LuaRoomView room, int index)
{
	const auto room_rnum = ResolveLuaRoomRnum(room);
	if (room_rnum == kNowhere)
	{
		return nullptr;
	}
	if (index <= 0)
	{
		return nullptr;
	}
	int current = 1;
	for (auto *obj : world[room_rnum]->contents)
	{
		if (current++ == index)
		{
			return obj;
		}
	}
	return nullptr;
}

sol::object GetLiveCollectionItem(sol::state &lua, LuaRuntimeContext runtime, LuaRoomView room, bool people, int index)
{
	return people
		? BuildCharView(lua, GetRoomPersonAt(room, index), runtime)
		: BuildObjView(lua, GetRoomObjectAt(room, index), runtime);
}

sol::object BuildLiveRoomCollection(sol::state &lua, LuaRoomView room, LuaRuntimeContext runtime, bool people)
{
	sol::table view = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, room, runtime, people](sol::object, sol::object key) -> sol::object {
		if (key.is<int>())
		{
			return GetLiveCollectionItem(lua, runtime, room, people, key.as<int>());
		}
		if (key.is<std::string>())
		{
			const auto name = key.as<std::string>();
			if (name == "count" || name == "size")
			{
				const auto count = people ? CountRoomPeople(room) : CountRoomObjects(room);
				return sol::make_object(lua, count);
			}
		}
		return sol::make_object(lua, sol::lua_nil);
	};
	metatable[sol::meta_function::length] = [room, people]() {
		return people ? CountRoomPeople(room) : CountRoomObjects(room);
	};
	metatable["__live_ipairs"] = [&lua, room, runtime, people](sol::object collection) {
		auto iterator = sol::make_object(lua, sol::as_function(
			[&lua, room, runtime, people](sol::object, int previous) -> std::tuple<sol::object, sol::object> {
				const auto next = previous + 1;
				auto value = GetLiveCollectionItem(lua, runtime, room, people, next);
				if (value == sol::lua_nil)
				{
					return std::make_tuple(sol::make_object(lua, sol::lua_nil), sol::make_object(lua, sol::lua_nil));
				}
				return std::make_tuple(sol::make_object(lua, next), value);
			}));
		return std::make_tuple(iterator, collection, 0);
	};
	metatable[sol::meta_function::new_index] = [](sol::this_state state) {
		return luaL_error(state, "Room collection Lua view is read-only");
	};
	view[sol::metatable_key] = metatable;
	return sol::make_object(lua, view);
}

int CountObjContents(const LuaEntityHandle &handle)
{
	auto *obj = ResolveObj(handle);
	if (!obj)
	{
		return 0;
	}
	int count = 0;
	for (auto *current = obj->get_contains(); current; current = current->get_next_content())
	{
		++count;
	}
	return count;
}

ObjData *GetObjContentAt(const LuaEntityHandle &handle, int index)
{
	auto *obj = ResolveObj(handle);
	if (!obj || index <= 0)
	{
		return nullptr;
	}
	int current = 1;
	for (auto *content = obj->get_contains(); content; content = content->get_next_content())
	{
		if (current++ == index)
		{
			return content;
		}
	}
	return nullptr;
}

sol::object BuildLiveObjCollection(sol::state &lua, const LuaEntityHandle &handle, LuaRuntimeContext runtime)
{
	sol::table view = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, handle, runtime](sol::object, sol::object key) -> sol::object {
		if (key.is<int>())
		{
			return BuildObjView(lua, GetObjContentAt(handle, key.as<int>()), runtime);
		}
		if (key.is<std::string>() && (key.as<std::string>() == "count" || key.as<std::string>() == "size"))
		{
			return sol::make_object(lua, CountObjContents(handle));
		}
		return sol::make_object(lua, sol::lua_nil);
	};
	metatable[sol::meta_function::length] = [handle]() {
		return CountObjContents(handle);
	};
	metatable["__live_ipairs"] = [&lua, handle, runtime](sol::object collection) {
		auto iterator = sol::make_object(lua, sol::as_function(
			[&lua, handle, runtime](sol::object, int previous) -> std::tuple<sol::object, sol::object> {
				const auto next = previous + 1;
				auto value = BuildObjView(lua, GetObjContentAt(handle, next), runtime);
				if (value == sol::lua_nil)
				{
					return std::make_tuple(sol::make_object(lua, sol::lua_nil), sol::make_object(lua, sol::lua_nil));
				}
				return std::make_tuple(sol::make_object(lua, next), value);
			}));
		return std::make_tuple(iterator, collection, 0);
	};
	metatable[sol::meta_function::new_index] = [](sol::this_state state) {
		return luaL_error(state, "Object collection Lua view is read-only");
	};
	view[sol::metatable_key] = metatable;
	return sol::make_object(lua, view);
}

bool PushLuaLiveCollectionIpairsInternal(lua_State *state)
{
	if (!lua_istable(state, 1) || !lua_getmetatable(state, 1))
	{
		return false;
	}

	lua_getfield(state, -1, "__live_ipairs");
	if (!lua_isfunction(state, -1))
	{
		lua_pop(state, 2);
		return false;
	}

	lua_pushvalue(state, 1);
	lua_call(state, 1, 3);
	lua_remove(state, -4);
	lua_remove(state, 1);
	return true;
}

RoomRnum GetRoomExit(const LuaRoomView &view, const sol::object &direction)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	int dir = 0;
	if (room_rnum == kNowhere || !GetLuaDirection(direction, dir) || !world[room_rnum]->dir_option[dir])
	{
		return kNowhere;
	}

	return world[room_rnum]->dir_option[dir]->to_room();
}

int GetRoomExitVnum(const LuaRoomView &view, EDirection direction)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	if (room_rnum == kNowhere)
	{
		return 0;
	}
	const auto &exit = world[room_rnum]->dir_option[static_cast<int>(direction)];
	if (!exit || !IsValidRoom(MakeLuaRoomView(exit->to_room())))
	{
		return 0;
	}
	return world[exit->to_room()]->vnum;
}

sol::object GetRoomExitVnumForField(sol::state &lua, const LuaRoomView &view, EDirection direction)
{
	const auto vnum = GetRoomExitVnum(view, direction);
	return vnum != 0 ? sol::make_object(lua, vnum) : sol::make_object(lua, sol::lua_nil);
}

sol::object RoomRunestone(sol::state &lua, LuaRuntimeContext runtime, const LuaRoomView &room,
	sol::variadic_args args)
{
	const auto room_rnum = ResolveLuaRoomRnum(room);
	if (room_rnum == kNowhere)
	{
		return sol::make_object(lua, sol::lua_nil);
	}
	auto &stone = MUD::Runestones().FindRunestone(world[room_rnum]->vnum);
	if (args.size() > 0)
	{
		bool enabled = false;
		if (args[0].is<bool>())
		{
			enabled = args[0].as<bool>();
		}
		else if (args[0].is<int>())
		{
			enabled = args[0].as<int>() != 0;
		}
		else
		{
			LogLuaApiError(runtime, "room:runestone: state must be a number or boolean");
			return sol::make_object(lua, sol::lua_nil);
		}
		stone.SetEnabled(enabled);
		MUD::Runestones().RefreshStoneObject(stone);
		MUD::Runestones().SaveState();
	}
	const int state = !stone.IsAllowed() ? -1 : (stone.IsEnabled() ? 1 : 0);
	return sol::make_object(lua, state);
}

bool PurgeRoomExit(const LuaRoomView &view, const sol::object &direction)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	int dir = 0;
	if (room_rnum == kNowhere || !GetLuaDirection(direction, dir))
	{
		return false;
	}

	if (world[room_rnum]->dir_option[dir])
	{
		world[room_rnum]->dir_option[dir].reset();
	}
	return true;
}

bool SetRoomExit(const LuaRoomView &view, const sol::object &direction, const sol::object &options)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	int dir = 0;
	if (room_rnum == kNowhere || !GetLuaDirection(direction, dir) || !options.is<sol::table>())
	{
		return false;
	}

	auto exit = world[room_rnum]->dir_option[dir];
	if (!exit)
	{
		exit = std::make_shared<ExitData>();
		world[room_rnum]->dir_option[dir] = exit;
	}

	bool result = true;
	sol::table table = options;
	const sol::object flags = table["flags"];
	if (flags.is<std::string>())
	{
		const auto value = flags.as<std::string>();
		bool names_valid = true;
		bool any_name = false;
		for (const auto &token : utils::Split(value, '|'))
		{
			auto name = token;
			utils::Trim(name);
			if (name.empty() || !ext_search_block(name.c_str(), exit_bits, false))
			{
				names_valid = false;
				break;
			}
			any_name = true;
		}
		if (names_valid && any_name)
		{
			for (const auto &token : utils::Split(value, '|'))
			{
				auto name = token;
				utils::Trim(name);
				exit->exit_info.set(static_cast<EExitFlag>(ext_search_block(name.c_str(), exit_bits, false)));
			}
		}
		else
		{
			asciiflag_conv(value.c_str(), &exit->exit_info);
		}
	}

	const sol::object to_room = table["toRoom"];
	if (to_room.valid() && to_room != sol::lua_nil)
	{
		const auto room_rnum = GetRoomFromLua(to_room);
		if (room_rnum != kNowhere)
		{
			exit->to_room(room_rnum);
		}
		else
		{
			result = false;
		}
	}

	const sol::object description = table["description"];
	if (description.is<std::string>())
	{
		exit->general_description = description.as<std::string>() + "\r\n";
	}

	const sol::object key = table["key"];
	if (key.is<int>())
	{
		exit->key = key.as<int>();
	}

	const sol::object name = table["name"];
	if (name.is<std::string>())
	{
		const auto value = name.as<std::string>();
		exit->set_keywords(value.c_str());
	}

	const sol::object lock = table["lock"];
	if (lock.is<int>())
	{
		const auto value = lock.as<int>();
		if (value >= 0 && value <= 255)
		{
			exit->lock_complexity = value;
		}
		else
		{
			result = false;
		}
	}

	return result;
}

bool AttachTriggerToRoom(const LuaRoomView &view, const sol::object &vnum)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	if (room_rnum == kNowhere || !vnum.is<int>())
	{
		return false;
	}

	const auto result = AttachTriggerToScript(SCRIPT(world[room_rnum]).get(), vnum.as<int>(), WLD_TRIGGER);
	if (result)
	{
		timechange_register_room(world[room_rnum]);
	}
	return result;
}

bool DetachTriggerFromRoom(const LuaRoomView &view, const sol::object &vnum)
{
	const auto room_rnum = ResolveLuaRoomRnum(view);
	if (room_rnum == kNowhere || !vnum.is<int>()
		|| !DetachLuaTrigger(SCRIPT(world[room_rnum]).get(), vnum.as<int>()))
	{
		return false;
	}
	if (!IS_SET(SCRIPT(world[room_rnum])->types, WTRIG_TIMECHANGE))
	{
		timechange_unregister_room(world[room_rnum]);
	}
	return true;
}

int GetObjVnum(const LuaEntityHandle &handle)
{
	auto *obj = ResolveObj(handle);
	return obj ? obj->get_vnum() : 0;
}

long GetObjId(const LuaEntityHandle &handle)
{
	auto *obj = ResolveObj(handle);
	return obj ? obj->get_uid() : 0;
}

std::string GetObjName(const LuaEntityHandle &handle)
{
	auto *obj = ResolveObj(handle);
	return obj ? obj->get_aliases() : "";
}

std::string GetObjShortDescription(const LuaEntityHandle &handle)
{
	auto *obj = ResolveObj(handle);
	return obj ? obj->get_short_description() : "";
}

std::string GetObjAlias(const LuaEntityHandle &handle)
{
	auto *obj = ResolveObj(handle);
	if (!obj)
	{
		return "";
	}
	std::istringstream is(obj->get_aliases());
	std::string first;
	std::string second;
	is >> first;
	is >> second;
	return second.empty() ? first : first + "." + second;
}

std::optional<std::string> GetObjNamesField(const LuaEntityHandle &handle, const std::string &field_name)
{
	auto *obj = ResolveObj(handle);
	if (!obj)
	{
		return std::nullopt;
	}

	const auto get_pname_or_aliases = [obj](grammar::ECase name_case) -> std::string {
		const auto &pname = obj->get_PName(name_case);
		return pname.empty() ? obj->get_aliases() : pname;
	};

	if (field_name == "name")
	{
		return obj->get_aliases();
	}
	if (field_name == "iname")
	{
		return get_pname_or_aliases(grammar::ECase::kNom);
	}
	if (field_name == "rname")
	{
		return get_pname_or_aliases(grammar::ECase::kGen);
	}
	if (field_name == "dname")
	{
		return get_pname_or_aliases(grammar::ECase::kDat);
	}
	if (field_name == "vname")
	{
		return get_pname_or_aliases(grammar::ECase::kAcc);
	}
	if (field_name == "tname")
	{
		return get_pname_or_aliases(grammar::ECase::kIns);
	}
	if (field_name == "pname")
	{
		return get_pname_or_aliases(grammar::ECase::kPre);
	}
	if (field_name == "g")
	{
		return grammar::ObjSexEnding(obj->get_sex(), 1);
	}
	if (field_name == "u")
	{
		return grammar::ObjSexEnding(obj->get_sex(), 2);
	}
	if (field_name == "w")
	{
		return grammar::ObjSexEnding(obj->get_sex(), 3);
	}
	if (field_name == "q")
	{
		return grammar::ObjSexEnding(obj->get_sex(), 4);
	}
	if (field_name == "y")
	{
		return grammar::ObjSexEnding(obj->get_sex(), 5);
	}
	if (field_name == "a")
	{
		return grammar::ObjSexEnding(obj->get_sex(), 6);
	}
	if (field_name == "r")
	{
		return grammar::ObjSexEnding(obj->get_sex(), 7);
	}
	if (field_name == "x")
	{
		return grammar::ObjSexEnding(obj->get_sex(), 8);
	}
	if (field_name == "h")
	{
		return grammar::InstrEnding(obj->get_sex());
	}
	return std::nullopt;
}

sol::object BuildObjNamesView(sol::state &lua, const LuaEntityHandle &handle)
{
	sol::table view = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, handle](sol::object, const std::string &key) -> sol::object {
		const auto value = GetObjNamesField(handle, key);
		return value ? sol::make_object(lua, *value) : sol::make_object(lua, sol::lua_nil);
	};
	metatable[sol::meta_function::new_index] = [](sol::this_state state) {
		return luaL_error(state, "ObjData names Lua view is read-only");
	};
	view[sol::metatable_key] = metatable;
	return sol::make_object(lua, view);
}

RoomRnum GetObjRoomFieldRnum(const ObjData *obj)
{
	if (!obj)
	{
		return kNowhere;
	}
	if (obj->get_carried_by())
	{
		return obj->get_carried_by()->in_room;
	}
	if (obj->get_worn_by())
	{
		return obj->get_worn_by()->in_room;
	}
	return obj->get_in_room();
}

int GetObjRoomVnum(const LuaEntityHandle &handle)
{
	const auto room_rnum = GetObjRoomFieldRnum(ResolveObj(handle));
	if (room_rnum == kNowhere || room_rnum < 0 || room_rnum > top_of_world)
	{
		return 0;
	}

	return world[room_rnum]->vnum;
}

int GetObjTimer(const LuaEntityHandle &handle)
{
	auto *obj = ResolveObj(handle);
	return obj ? obj->get_timer() : 0;
}

bool ObjSetCost(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &value)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !value.is<int>())
	{
		return LogLuaApiError(runtime, "obj:setCost: invalid object or value");
	}
	obj->set_cost(value.as<int>());
	return true;
}

bool ObjSetTimer(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &value)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !value.is<int>())
	{
		return LogLuaApiError(runtime, "obj:setTimer: invalid object or value");
	}
	obj->set_timer(value.as<int>());
	return true;
}

bool ObjSetRent(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &value)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !value.is<int>())
	{
		return LogLuaApiError(runtime, "obj:setRent: invalid object or value");
	}
	obj->set_rent_off(value.as<int>());
	return true;
}

bool ObjSetRentEq(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &value)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !value.is<int>())
	{
		return LogLuaApiError(runtime, "obj:setRentEq: invalid object or value");
	}
	obj->set_rent_on(value.as<int>());
	return true;
}

bool ObjSetCurrentDurability(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &value)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !value.is<int>())
	{
		return LogLuaApiError(runtime, "obj:setCurrentDurability: invalid object or value");
	}
	obj->set_current_durability(value.as<int>());
	return true;
}

// issue #4489: obj:value(KEY) -- a named value; nil when the object's type does not carry the key.
// A key the type carries and the object lacks reads as 0, as the engine reads it.
std::optional<int> GetObjValue(const LuaEntityHandle &handle, const sol::object &key_name)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !key_name.is<std::string>())
	{
		return std::nullopt;
	}
	const auto key = obj_values::KeyFromName(key_name.as<std::string>());
	if (!key || !obj_values::IsAllowedKey(obj->get_type(), *key))
	{
		return std::nullopt;
	}
	return obj->GetValue(*key);
}

// issue #4489: obj:setValue(KEY, n) -- false for an unknown key or one the type does not carry.
// 0 removes the key.
bool SetObjValue(LuaRuntimeContext runtime, const LuaEntityHandle &handle, const sol::object &key_name,
	const sol::object &value)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !key_name.is<std::string>() || !value.is<int>())
	{
		return LogLuaApiError(runtime, "obj:setValue: invalid object, key or value");
	}
	const auto &name = key_name.as<std::string>();
	const auto key = obj_values::KeyFromName(name);
	if (!key)
	{
		const auto message = fmt::format("obj:setValue: unknown key '{}'", name);
		return LogLuaApiError(runtime, message.c_str());
	}
	if (!obj_values::IsAllowedKey(obj->get_type(), *key))
	{
		const auto message = fmt::format("obj:setValue: the object's type has no key '{}'", name);
		return LogLuaApiError(runtime, message.c_str());
	}
	if (const int number = value.as<int>(); number != 0)
	{
		obj->SetValue(*key, number);
	}
	else
	{
		obj->RemoveValue(*key);
	}
	return true;
}

ObjData *ObjContains(const LuaEntityHandle &handle, const sol::object &target)
{
	auto *obj = ResolveObj(handle);
	if (!obj)
	{
		return nullptr;
	}

	if (target.is<int>())
	{
		const auto vnum = target.as<int>();
		for (auto *item = obj->get_contains(); item; item = item->get_next_content())
		{
			if (GET_OBJ_VNUM(item) == vnum)
			{
				return item;
			}
		}
		return nullptr;
	}

	if (target.is<std::string>())
	{
		const auto name = target.as<std::string>();
		if (name.empty())
		{
			return nullptr;
		}
		for (auto *item = obj->get_contains(); item; item = item->get_next_content())
		{
			if (isname(name.c_str(), item->get_aliases()))
			{
				return item;
			}
		}
	}
	return nullptr;
}

bool PurgeCharEntity(const LuaEntityHandle &handle, LuaRuntimeContext runtime)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return false;
	}
	if (!ch->IsNpc())
	{
		return LogLuaApiError(runtime, "purge: purging a PC");
	}
	if (ch == runtime.owner)
	{
		// mimic DG: halt the trigger so no further script execution
		if (runtime.trigger) {
			GET_TRIG_DEPTH(runtime.trigger) = 0;
		}
		// cancel any pending waits for this trigger/owner
		LuaScriptEngine::CancelWaitsForTrigger(runtime.trigger);
	}
	if (!ch->followers.empty() || ch->has_master())
	{
		follow::DieFollower(ch);
	}

	character_list.AddToExtractedList(ch);
	return true;
}

bool PurgeObjEntity(const LuaEntityHandle &handle)
{
	auto *obj = ResolveObj(handle);
	if (!obj)
	{
		return false;
	}

	world_objects.AddToExtractedList(obj);
	return true;
}

bool JunkChar(LuaRuntimeContext runtime, const LuaEntityHandle &handle)
{
	auto *ch = ResolveChar(handle);
	if (!ch)
	{
		return false;
	}
	if (!ch->IsNpc())
	{
		return LogLuaApiError(runtime, "ch:junk: allowed for NPC only");
	}
	if (AFF_FLAGGED(ch, EAffect::kCharmed))
	{
		return false;
	}
	for (auto *obj = ch->carrying; obj;)
	{
		auto *next = obj->get_next_content();
		ExtractObjFromWorld(obj);
		obj = next;
	}
	for (int pos = 0; pos < EEquipPos::kNumEquipPos; ++pos)
	{
		auto *obj = GET_EQ(ch, pos);
		if (obj)
		{
			UnequipChar(ch, pos, CharEquipFlags());
			world_objects.AddToExtractedList(obj);
		}
	}
	return true;
}

bool MoveObjToRoom(const LuaEntityHandle &handle, const sol::object &room)
{
	auto *obj = ResolveObj(handle);
	const auto room_rnum = GetRoomFromLua(room);
	if (!obj || !IsValidRoom(MakeLuaRoomView(room_rnum)) || !RemoveObjFromCurrentLocation(obj))
	{
		return false;
	}

	return PlaceObjToRoom(obj, room_rnum);
}

bool MoveObjToTarget(const LuaEntityHandle &handle, const sol::object &target)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !target.valid() || target.get_type() == sol::type::lua_nil)
	{
		return false;
	}
	if (target.is<int>())
	{
		return MoveObjToRoom(handle, target);
	}
	const auto target_handle = GetViewHandle(target);
	if (!target_handle)
	{
		return false;
	}
	if (target_handle->type == LuaEntityHandle::LuaEntityType::Room)
	{
		return MoveObjToRoom(handle, target);
	}
	if (target_handle->type == LuaEntityHandle::LuaEntityType::Char)
	{
		auto *ch = ResolveChar(*target_handle);
		if (!ch)
		{
			return false;
		}
		if (CAN_WEAR(obj, EWearFlag::kTake))
		{
			if (!RemoveObjFromCurrentLocation(obj))
			{
				return false;
			}
			PlaceObjToInventory(obj, ch);
			return true;
		}
		if (!IsValidRoom(MakeLuaRoomView(ch->in_room)))
		{
			return false;
		}
		if (!RemoveObjFromCurrentLocation(obj))
		{
			return false;
		}
		PlaceObjToRoom(obj, ch->in_room);
		return true;
	}
	auto *container = ResolveObj(*target_handle);
	if (!container)
	{
		return false;
	}
	if (container->get_type() == EObjType::kContainer)
	{
		if (obj->get_in_obj() == container)
		{
			return true;
		}
		for (auto *outer = container; outer; outer = outer->get_in_obj())
		{
			if (outer == obj)
			{
				return false;
			}
		}
		if (CheckBagFit(obj, container) == BagFit::kFits)
		{
			if (!RemoveObjFromCurrentLocation(obj))
			{
				return false;
			}
			PlaceObjIntoObj(obj, container);
			return true;
		}
	}
	const auto room_rnum = GetObjListRoomRnum(container);
	if (!IsValidRoom(MakeLuaRoomView(room_rnum)))
	{
		return false;
	}
	if (!RemoveObjFromCurrentLocation(obj))
	{
		return false;
	}
	PlaceObjToRoom(obj, room_rnum);
	return true;
}

// DG otransform: предмет принимает форму прототипа vnum. Место и триггеры swap оставляет предмету,
// а id -- нет, их он меняет местами. Lua держит предметы по id, поэтому id возвращаем: иначе
// представления предмета, его ожидания и выполняющийся на нём триггер остались бы у временной
// формы, которую мы тут же извлекаем. Надетый предмет снимается и надевается обратно, чтобы
// пересчитались аффекты формы.
bool TransformObj(const LuaEntityHandle &handle, const sol::object &vnum)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !vnum.is<int>() || GetObjRnum(vnum.as<int>()) <= 0)
	{
		// rnum 0 -- служебный прототип, из него движок делает трупы и деньги.
		return false;
	}
	const auto form = world_objects.create_from_prototype_by_vnum(vnum.as<int>());
	if (!form)
	{
		return false;
	}

	CharData *wearer = obj->get_worn_by();
	const int position = wearer ? obj->get_worn_on() : -1;
	if (wearer)
	{
		UnequipChar(wearer, position, CharEquipFlags());
	}
	obj->swap(*form);
	// set_id сам правит индекс world_objects по id. Форме сначала даём свежий id,
	// чтобы прежний id предмета освободился в индексе.
	const auto own_id = form->get_uid();
	form->set_uid(max_id.allocate());
	obj->set_uid(own_id);
	if (form->has_flag(EObjFlag::kTicktimer))
	{
		obj->set_extra_flag(EObjFlag::kTicktimer);
	}
	// Таймер после swap посчитан без kTicktimer -- пересчитываем (#3213).
	world_objects.decay_manager().on_timer_changed(obj);
	if (wearer)
	{
		EquipObj(wearer, obj, position, CharEquipFlags());
	}
	world_objects.AddToExtractedList(form.get());
	return true;
}

// DG %obj.owner%/%obj.owner(uid)%: без аргумента -- uid владельца (0 -- нет), с аргументом --
// новый владелец: персонаж или uid, 0 снимает владельца.
int ObjOwner(const LuaEntityHandle &handle, const sol::object &owner)
{
	auto *obj = ResolveObj(handle);
	if (!obj)
	{
		return 0;
	}

	if (owner.is<int>())
	{
		obj->set_owner(owner.as<int>());
	}
	else if (const auto owner_handle = GetViewHandle(owner))
	{
		if (auto *ch = ResolveChar(*owner_handle))
		{
			obj->set_owner(static_cast<int>(ch->get_uid()));
		}
	}
	return obj->get_owner();
}

bool AttachTriggerToObj(const LuaEntityHandle &handle, const sol::object &vnum)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !vnum.is<int>())
	{
		return false;
	}

	const auto result = AttachTriggerToScript(obj->get_script().get(), vnum.as<int>(), OBJ_TRIGGER);
	if (result)
	{
		timechange_register_obj(obj);
		world_objects.update_obj_indices(obj);
	}
	return result;
}

bool DetachTriggerFromObj(const LuaEntityHandle &handle, const sol::object &vnum)
{
	auto *obj = ResolveObj(handle);
	if (!obj || !vnum.is<int>()
		|| !DetachLuaTrigger(obj->get_script().get(), vnum.as<int>()))
	{
		return false;
	}
	if (!IS_SET(obj->get_script()->types, OTRIG_TIMECHANGE))
	{
		timechange_unregister_obj(obj);
	}
	world_objects.update_obj_indices(obj);
	return true;
}

bool ParseLuaDamageType(const sol::object &type, fight::DmgType &damage_type)
{
	if (type.get_type() == sol::type::lua_nil)
	{
		damage_type = fight::kPureDmg;
		return true;
	}
	if (!type.is<std::string>())
	{
		return false;
	}

	const auto name = type.as<std::string>();
	if (name == "physic")
	{
		damage_type = fight::kPhysDmg;
		return true;
	}
	if (name == "magic")
	{
		damage_type = fight::kMagicDmg;
		return true;
	}
	if (name == "poisonous")
	{
		damage_type = fight::kPoisonDmg;
		return true;
	}

	return false;
}

std::string LuaContextValueToString(const sol::object &value)
{
	if (value.is<bool>())
	{
		return value.as<bool>() ? "1" : "0";
	}
	if (value.is<int>())
	{
		return std::to_string(value.as<int>());
	}
	if (value.get_type() == sol::type::number)
	{
		std::ostringstream out;
		out << value.as<double>();
		return out.str();
	}
	if (value.is<std::string>())
	{
		return value.as<std::string>();
	}

	return "";
}

std::string NormalizeScriptContextKey(std::string key)
{
	utils::ConvertToLow(key);
	return key;
}

std::list<TriggerVar>::const_iterator FindScriptContextVar(
	const std::list<TriggerVar> &var_list,
	const std::string &key,
	long context)
{
	const auto normalized_key = NormalizeScriptContextKey(key);
	return std::find_if(var_list.begin(), var_list.end(), [&normalized_key, context](const TriggerVar &var) {
		return var.name == normalized_key && var.context == context;
	});
}

std::list<TriggerVar>::iterator FindScriptContextVar(
	std::list<TriggerVar> &var_list,
	const std::string &key,
	long context)
{
	const auto normalized_key = NormalizeScriptContextKey(key);
	return std::find_if(var_list.begin(), var_list.end(), [&normalized_key, context](const TriggerVar &var) {
		return var.name == normalized_key && var.context == context;
	});
}

sol::object GetScriptContextValue(
	sol::state &lua,
	const Script *script,
	long context,
	const std::string &key,
	const sol::object &default_value)
{
	if (!script || key.empty())
	{
		return default_value.get_type() == sol::type::none
			? sol::make_object(lua, sol::lua_nil)
			: default_value;
	}

	const auto value = FindScriptContextVar(script->global_vars, key, context);
	if (value == script->global_vars.end())
	{
		return default_value.get_type() == sol::type::none
			? sol::make_object(lua, sol::lua_nil)
			: default_value;
	}

	return sol::make_object(lua, value->value);
}

bool SetScriptContextValue(Script *script, long context, const std::string &key, const sol::object &value)
{
	if (!script || key.empty())
	{
		return false;
	}
	if (!value.is<bool>() && !value.is<int>() && value.get_type() != sol::type::number && !value.is<std::string>())
	{
		return false;
	}

	TriggerVar variable;
	variable.name = NormalizeScriptContextKey(key);
	variable.value = LuaContextValueToString(value);
	variable.context = context;

	const auto existing = FindScriptContextVar(script->global_vars, key, context);
	if (existing != script->global_vars.end())
	{
		*existing = variable;
	}
	else
	{
		script->global_vars.push_back(variable);
	}
	return true;
}

bool DeleteScriptContextValue(Script *script, long context, const std::string &key)
{
	return script && !key.empty() && remove_var_cntx(script->global_vars, key, context);
}

bool ApplyDirectTriggerDamage(CharData *victim, int amount)
{
	victim->set_hit(victim->get_hit() - amount);
	update_pos(victim);
	char_dam_message(amount, victim, victim, false);
	if (victim->GetPosition() == EPosition::kDead)
	{
		die(victim, nullptr);
	}
	return true;
}

} // namespace

bool PushLuaLiveCollectionIpairs(lua_State *state)
{
	return PushLuaLiveCollectionIpairsInternal(state);
}

bool MudDamage(
	LuaRuntimeContext runtime,
	const sol::object &victim_object,
	const sol::object &amount_object,
	const sol::object &type_object)
{
	auto *victim = GetLuaCharFromObject(victim_object, runtime);
	if (!victim)
	{
		return LogLuaApiError(runtime, "damage: victim must be a character");
	}
	if (!amount_object.is<int>())
	{
		return LogLuaApiError(runtime, "damage: amount must be an integer");
	}

	const auto amount = amount_object.as<int>();
	if (amount <= 0 || amount > kLuaMaxTriggerDamage)
	{
		return LogLuaApiError(runtime, "damage: amount is out of range");
	}

	fight::DmgType damage_type = fight::kPureDmg;
	if (!ParseLuaDamageType(type_object, damage_type))
	{
		return LogLuaApiError(runtime, "damage: incorrect damage type");
	}

	auto *attacker = runtime.owner;
	if (!attacker || !ResolveChar(MakeCharHandle(attacker)))
	{
		attacker = runtime.owner_obj ? dg_caster_owner_obj(runtime.owner_obj) : nullptr;
		if (!attacker)
		{
			attacker = victim;
		}
	}
	if (victim->in_room == kNowhere || attacker->in_room == kNowhere)
	{
		return LogLuaApiError(runtime, "damage: character is not in room");
	}
	if (attacker->in_room != victim->in_room)
	{
		return LogLuaApiError(runtime, "damage: attacker and victim must be in the same room");
	}
	if (privilege::IsImmortal(victim) && amount > 0)
	{
		return LogLuaApiError(runtime, "damage: immortal victim");
	}
	if (type_object.get_type() == sol::type::lua_nil)
	{
		return ApplyDirectTriggerDamage(victim, amount);
	}

	Damage damage(SimpleDmg(fight::EDamageSource::kTriggerDeath), amount, damage_type);
	return damage.Process(attacker, victim) != 0;
}

// Script владельца ищем заново при каждом обращении: вид могут сохранить в переменную, а за
// mud.wait владелец исчезнет вместе со своим Script.
sol::object BuildScriptContextView(sol::state &lua, std::function<Script *()> resolve_script, long context)
{
	if (!resolve_script())
	{
		return sol::make_object(lua, sol::lua_nil);
	}

	// DG owner context lifetime follows Script::global_vars: it survives mud.wait
	// and trigger reruns for the same owner/context, and survives reboot only when
	// the backing owner/script storage is saved by the world layer. Variable names
	// are DG-style case-insensitive; values keep the Lua-written string case.
	sol::table view = lua.create_table();
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, resolve_script, context](sol::object, const std::string &key) -> sol::object {
		if (key == "get")
		{
			return sol::make_object(lua, sol::as_function([&lua, resolve_script, context](
				sol::object,
				const std::string &name,
				sol::variadic_args args) {
				const sol::object default_value = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return GetScriptContextValue(lua, resolve_script(), context, name, default_value);
			}));
		}
		if (key == "delete")
		{
			return sol::make_object(lua, sol::as_function([resolve_script, context](sol::object, const std::string &name) {
				return DeleteScriptContextValue(resolve_script(), context, name);
			}));
		}

		return GetScriptContextValue(lua, resolve_script(), context, key, sol::make_object(lua, sol::lua_nil));
	};
	metatable[sol::meta_function::new_index] = [resolve_script, context](
		sol::this_state state,
		sol::object,
		const std::string &key,
		sol::object value) {
		Script *script = resolve_script();
		if (!script)
		{
			return luaL_error(state, "context owner no longer exists");
		}
		if (!SetScriptContextValue(script, context, key, value))
		{
			return luaL_error(state, "context supports only string, number and boolean values");
		}
		return 0;
	};
	view[sol::metatable_key] = metatable;

	return sol::make_object(lua, view);
}

sol::object BuildCharView(sol::state &lua, CharData *ch, LuaRuntimeContext runtime, RoomRnum required_room)
{
	if (!ch)
	{
		return sol::make_object(lua, sol::lua_nil);
	}

	auto handle = MakeCharHandle(ch, required_room);
	sol::table view = lua.create_table();
	RegisterViewHandle(view, handle);
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, handle, runtime](sol::object, const std::string &key) -> sol::object {
		if (auto member = CharFieldsMember(lua, runtime, handle, key))
		{
			return *member;
		}
		if (key == "name")
		{
			return sol::make_object(lua, GetCharName(handle));
		}
		if (key == "uid")
		{
			return sol::make_object(lua, GetCharUid(handle));
		}
		if (key == "vnum")
		{
			return sol::make_object(lua, GetCharVnum(handle));
		}
		if (key == "hp")
		{
			return sol::make_object(lua, GetCharHp(handle));
		}
		if (key == "maxHp")
		{
			return sol::make_object(lua, GetCharMaxHp(handle));
		}
		if (key == "mana")
		{
			return sol::make_object(lua, GetCharMana(handle));
		}
		if (key == "move")
		{
			return sol::make_object(lua, GetCharMove(handle));
		}
		if (key == "room")
		{
			auto *ch = ResolveChar(handle);
			return BuildRoomView(lua, ch ? MakeLuaRoomView(ch->in_room) : LuaRoomView{}, runtime);
		}
		if (key == "roomVnum")
		{
			return sol::make_object(lua, GetCharRoomVnum(handle));
		}
		if (key == "leader")
		{
			return BuildCharView(lua, GetCharLeader(handle), runtime);
		}
		if (key == "setLeader")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object,
				sol::object leader) {
				return CharSetLeader(lua, runtime, handle, leader);
			}));
		}
		if (key == "isNpc")
		{
			return sol::make_object(lua, IsCharNpc(handle));
		}
		if (key == "isPc")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object) {
				return IsCharPc(handle);
			}));
		}
		if (key == "isImmortal")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object) {
				return IsCharImmortal(handle);
			}));
		}
		if (key == "position")
		{
			return sol::make_object(lua, sol::as_function([&lua, handle](sol::object, sol::variadic_args args) {
				const sol::object value = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return CharPosition(handle, value);
			}));
		}
		if (key == "currency")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object id,
				sol::variadic_args args) {
				const sol::object delta = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return CharCurrency(lua, runtime, handle, id, delta);
			}));
		}
		if (key == "setHp")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object value) {
				return SetCharHp(handle, value);
			}));
		}
		if (key == "setMove")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object value) {
				return SetCharMove(handle, value);
			}));
		}
		if (key == "exp")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::variadic_args args) {
				const sol::object delta = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return CharExp(runtime, handle, delta);
			}));
		}
		if (key == "class")
		{
			return sol::make_object(lua, GetCharClass(handle));
		}
		if (key == "sex")
		{
			return sol::make_object(lua, GetCharSex(handle));
		}
		if (key == "names")
		{
			return BuildCharNamesView(lua, handle);
		}
		if (key == "hasAffect")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object affect) {
				return CharHasAffect(handle, affect);
			}));
		}
		if (key == "setAffect")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object affect,
				sol::object enabled) {
				return CharSetAffect(runtime, handle, affect, enabled);
			}));
		}
		if (key == "addAffect")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object spec) {
				return CharAddAffect(runtime, handle, spec);
			}));
		}
		if (key == "removeAffect")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object name) {
				return CharRemoveAffect(runtime, handle, name);
			}));
		}
		if (key == "removeApply")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object name) {
				return CharRemoveApply(runtime, handle, name);
			}));
		}
		if (key == "affectedBy")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object name) {
				return CharAffectedBy(lua, runtime, handle, name);
			}));
		}
		if (key == "affectModifier")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object affect,
				sol::object apply) {
				return CharAffectModifier(lua, runtime, handle, affect, apply);
			}));
		}
		if (key == "dispel")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object) {
				return CharDispel(handle);
			}));
		}
		if (key == "canSee")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object target) {
				return CharCanSee(runtime, handle, target);
			}));
		}
		if (key == "canBeSeen")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object,
				sol::variadic_args args) {
				const sol::object viewer = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return CharCanBeSeen(runtime, handle, viewer);
			}));
		}
		if (key == "attack")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object target) {
				return CharAttack(runtime, handle, target);
			}));
		}
		if (key == "loadObj")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object vnum,
				sol::variadic_args args) -> sol::object {
				const sol::object options = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return LoadObjForTarget(lua, runtime, handle, vnum, options);
			}));
		}
		if (key == "loadMob")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object vnum,
				sol::variadic_args args) -> sol::object {
				const sol::object options = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return LoadMobForTarget(lua, runtime, handle, vnum, options);
			}));
		}
		if (key == "enemy")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object) {
				return BuildCharView(lua, GetCharEnemy(handle), runtime);
			}));
		}
		if (key == "nextInRoom")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object) {
				return BuildCharView(lua, GetNextCharInRoom(handle), runtime);
			}));
		}
		if (key == "attackers")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object) {
				return BuildCharAttackers(lua, runtime, handle);
			}));
		}
		if (key == "players" || key == "mobs" || key == "chars" || key == "all")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle, key](sol::object) -> sol::object {
				auto *ch = ResolveChar(handle);
				if (!ch)
				{
					return sol::make_object(lua, lua.create_table());
				}
				const auto mode = key == "players" ? RoomCharListMode::kPlayers
					: key == "mobs" ? RoomCharListMode::kMobs
					: key == "chars" ? RoomCharListMode::kChars
					: RoomCharListMode::kAll;
				return BuildRoomCharList(lua, MakeLuaRoomView(ch->in_room), runtime, mode, ch);
			}));
		}
		if (key == "gold")
		{
			return sol::make_object(lua, sol::as_function([&lua, handle](sol::object, sol::variadic_args args) {
				const sol::object delta = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return CharGold(handle, delta);
			}));
		}
		if (key == "bank")
		{
			return sol::make_object(lua, sol::as_function([&lua, handle](sol::object, sol::variadic_args args) {
				const sol::object delta = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return CharBank(handle, delta);
			}));
		}
		if (key == "teleport")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object room) {
				return TeleportChar(handle, room);
			}));
		}
		if (key == "equipment" || key == "eq")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object position) {
				return BuildObjView(lua, GetCharEquipment(handle, position), runtime);
			}));
		}
		if (key == "haveObj")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object target) {
				return BuildObjView(lua, GetCharInventoryObject(handle, target), runtime);
			}));
		}
		if (key == "lag")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](
				sol::object,
				sol::object value,
				sol::variadic_args args) {
				const sol::object unit = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return CharLag(runtime, handle, value, unit);
			}));
		}
		if (key == "skill")
		{
			return sol::make_object(lua, sol::as_function([&lua, handle](sol::object, sol::object skill, sol::variadic_args args) {
				const sol::object value = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return CharSkill(handle, skill, value);
			}));
		}
		if (key == "skillTurn")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object skill, sol::object value) {
				return CharSkillTurn(runtime, handle, skill, value);
			}));
		}
		if (key == "spellTurn")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object spell, sol::object value) {
				return CharSpellTurn(runtime, handle, spell, value);
			}));
		}
		if (key == "canGetSkill")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object skill) {
				return CharCanGetSkill(handle, skill);
			}));
		}
		if (key == "canGetSpell")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object spell) {
				return CharCanGetSpell(handle, spell);
			}));
		}
		if (key == "canGetFeat")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object feat) {
				return CharCanGetFeat(handle, feat);
			}));
		}
		if (key == "feat")
		{
			return sol::make_object(lua, sol::as_function([&lua, handle](sol::object, sol::object feat, sol::variadic_args args) {
				const sol::object value = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return CharFeat(handle, feat, value);
			}));
		}
		if (key == "attachTrigger")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object vnum) {
				return AttachTriggerToChar(handle, vnum);
			}));
		}
		if (key == "detachTrigger")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object vnum) {
				return DetachTriggerFromChar(handle, vnum);
			}));
		}
		if (key == "context")
		{
			if (!ResolveChar(handle))
			{
				return sol::make_object(lua, sol::lua_nil);
			}
			const auto context = runtime.trigger ? runtime.trigger->context : 0;
			const long uid = handle.char_uid;
			return BuildScriptContextView(lua, [uid]() -> Script * {
				auto *ch = ResolveCharacterByUid(uid);
				return ch ? SCRIPT(ch).get() : nullptr;
			}, context);
		}
		if (key == "isValid")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object) {
				return ResolveChar(handle) != nullptr;
			}));
		}
		if (key == "send")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object message) {
				return SendToChar(handle, message);
			}));
		}
		if (key == "echo")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object message) {
				auto *ch = ResolveChar(handle);
				if (!ch || ch->in_room == kNowhere)
				{
					return false;
				}
				return EchoToRoom(MakeLuaRoomView(ch->in_room), message);
			}));
		}
		if (key == "echoAround")
		{
			return sol::make_object(lua, sol::as_function([runtime](sol::object self, sol::object message) {
				return MudEchoAround(runtime, self, message);
			}));
		}
		if (key == "asound")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object message) {
				auto *ch = ResolveChar(handle);
				if (!ch || ch->in_room == kNowhere)
				{
					return false;
				}
				return AsoundToRoom(MakeLuaRoomView(ch->in_room), message);
			}));
		}
		if (key == "damage")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime](sol::object self, sol::object amount,
				sol::variadic_args args) {
				const sol::object type = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return MudDamage(runtime, self, amount, type);
			}));
		}
		if (key == "force")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object command) {
				return ForceCharCommand(runtime, handle, command);
			}));
		}
		const bool service = key == "service";
		if (service)
		{
			return sol::make_object(lua, sol::as_function([handle, runtime](sol::object, sol::object npc, const std::string& command)
			{
				return msdp::AnnounceService(ResolveChar(handle), GetLuaCharFromObject(npc, runtime), command);
			}));
		}
		const bool quest_journal = key == "journal";
		if (quest_journal)
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, const std::string& command)
			{
				return journal::Apply(ResolveChar(handle), command);
			}));
		}
		if (key == "rewardDailyQuest")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object id) {
				return RewardDailyQuest(handle, id);
			}));
		}
		if (key == "hasQuest")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object id) {
				return HasQuest(handle, id);
			}));
		}
		if (key == "getQuest")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object id) {
				return GetQuest(handle, id);
			}));
		}
		if (key == "setQuest")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object id, sol::object text) {
				return SetQuest(handle, id, text);
			}));
		}
		if (key == "unsetQuest")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object id) {
				return UnsetQuest(handle, id);
			}));
		}
		if (key == "act")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](
				sol::object,
				sol::object message,
				sol::variadic_args args) {
				const sol::object options = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return ActFromChar(runtime, handle, message, options);
			}));
		}
		if (key == "purge")
		{
			return sol::make_object(lua, sol::as_function([handle, runtime](sol::object) {
				return PurgeCharEntity(handle, runtime);
			}));
		}
		if (key == "junk")
		{
			return sol::make_object(lua, sol::as_function([handle, runtime](sol::object) {
				return JunkChar(runtime, handle);
			}));
		}
		if (key == "restore")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object) {
				auto *ch = ResolveChar(handle);
				if (!ch)
				{
					return false;
				}
				auto name = ch->get_name();
				DoRestore(ch, name.data(), 0, kScmdRestoreTrigger);
				return true;
			}));
		}
		if (key == "fullRestore")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object) {
				auto *ch = ResolveChar(handle);
				if (!ch)
				{
					return false;
				}
				auto name = ch->get_name();
				DoArenaRestore(ch, name.data(), 0, kScmdRestoreTrigger);
				return true;
			}));
		}

		return sol::make_object(lua, sol::lua_nil);
	};
	metatable[sol::meta_function::new_index] = [](sol::this_state state) {
		return luaL_error(state, "CharData Lua view is read-only");
	};
	view[sol::metatable_key] = metatable;

	return sol::make_object(lua, view);
}

sol::object BuildObjView(sol::state &lua, const ObjData *obj, LuaRuntimeContext runtime)
{
	if (!obj)
	{
		return sol::make_object(lua, sol::lua_nil);
	}

	auto handle = MakeObjHandle(obj);
	sol::table view = lua.create_table();
	RegisterViewHandle(view, handle);
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, handle, runtime](sol::object, const std::string &key) -> sol::object {
		if (key == "name")
		{
			return sol::make_object(lua, GetObjName(handle));
		}
		if (key == "shortdesc")
		{
			return sol::make_object(lua, GetObjShortDescription(handle));
		}
		if (key == "alias")
		{
			return sol::make_object(lua, GetObjAlias(handle));
		}
		if (key == "names")
		{
			return BuildObjNamesView(lua, handle);
		}
		if (key == "iname" || key == "rname" || key == "dname" || key == "vname" || key == "tname" || key == "pname")
		{
			const auto value = GetObjNamesField(handle, key);
			return value ? sol::make_object(lua, *value) : sol::make_object(lua, sol::lua_nil);
		}
		if (key == "id")
		{
			return sol::make_object(lua, GetObjId(handle));
		}
		if (key == "vnum")
		{
			return sol::make_object(lua, GetObjVnum(handle));
		}
		if (key == "roomVnum")
		{
			return sol::make_object(lua, GetObjRoomVnum(handle));
		}
		if (key == "room")
		{
			auto *obj = ResolveObj(handle);
			return BuildRoomView(lua, MakeLuaRoomView(GetObjRoomFieldRnum(obj)), runtime);
		}
		if (key == "carriedBy")
		{
			auto *obj = ResolveObj(handle);
			return BuildCharView(lua, obj ? obj->get_carried_by() : nullptr, runtime);
		}
		if (key == "wornBy")
		{
			auto *obj = ResolveObj(handle);
			return BuildCharView(lua, obj ? obj->get_worn_by() : nullptr, runtime);
		}
		if (key == "container")
		{
			auto *obj = ResolveObj(handle);
			return BuildObjView(lua, obj ? obj->get_in_obj() : nullptr, runtime);
		}
		if (key == "timer")
		{
			return sol::make_object(lua, GetObjTimer(handle));
		}
		if (key == "setTimer")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object value) {
				return ObjSetTimer(runtime, handle, value);
			}));
		}
		if (key == "type")
		{
			auto *obj = ResolveObj(handle);
			return obj ? sol::make_object(lua, static_cast<int>(obj->get_type())) : sol::make_object(lua, sol::lua_nil);
		}
		if (key == "skill")
		{
			auto *obj = ResolveObj(handle);
			return obj && obj->get_type() == EObjType::kWeapon
				? sol::make_object(lua, obj->get_spec_param())
				: sol::make_object(lua, sol::lua_nil);
		}
		if (key == "getSkill")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object skill) {
				return ObjGetSkill(handle, skill);
			}));
		}
		if (key == "setSkill")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object skill,
				sol::object value) {
				return ObjSetSkill(runtime, handle, skill, value);
			}));
		}
		if (key == "players")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object) {
				return BuildObjCharList(lua, handle, runtime, RoomCharListMode::kPlayers);
			}));
		}
		if (key == "mobs")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object) {
				return BuildObjCharList(lua, handle, runtime, RoomCharListMode::kMobs);
			}));
		}
		if (key == "chars")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object) {
				return BuildObjCharList(lua, handle, runtime, RoomCharListMode::kChars);
			}));
		}
		if (key == "all")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object) {
				return BuildObjCharList(lua, handle, runtime, RoomCharListMode::kAll);
			}));
		}
		if (key == "apply")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object,
				sol::object name, sol::variadic_args args) {
				const sol::object value = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return ObjApply(lua, runtime, handle, name, value);
			}));
		}
		if (key == "hasFlag")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object name) {
				return ObjHasExtraFlag(lua, runtime, handle, name);
			}));
		}
		if (key == "setFlag")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object name,
				sol::object enabled) {
				return ObjSetExtraFlag(runtime, handle, name, enabled);
			}));
		}
		if (key == "hasAffectFlag")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object name) {
				return ObjHasAffectFlag(lua, runtime, handle, name);
			}));
		}
		if (key == "setAffectFlag")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object name,
				sol::object enabled) {
				return ObjSetAffectFlag(runtime, handle, name, enabled);
			}));
		}
		if (key == "cost")
		{
			auto *obj = ResolveObj(handle);
			return obj ? sol::make_object(lua, obj->get_cost()) : sol::make_object(lua, sol::lua_nil);
		}
		if (key == "setCost")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object value) {
				return ObjSetCost(runtime, handle, value);
			}));
		}
		if (key == "rent")
		{
			auto *obj = ResolveObj(handle);
			return obj ? sol::make_object(lua, obj->get_rent_off()) : sol::make_object(lua, sol::lua_nil);
		}
		if (key == "rentEq")
		{
			auto *obj = ResolveObj(handle);
			return obj ? sol::make_object(lua, obj->get_rent_on()) : sol::make_object(lua, sol::lua_nil);
		}
		if (key == "setRent")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object value) {
				return ObjSetRent(runtime, handle, value);
			}));
		}
		if (key == "setRentEq")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object value) {
				return ObjSetRentEq(runtime, handle, value);
			}));
		}
		if (key == "sex")
		{
			auto *obj = ResolveObj(handle);
			return obj ? sol::make_object(lua, static_cast<int>(obj->get_sex())) : sol::make_object(lua, sol::lua_nil);
		}
		if (key == "maker")
		{
			auto *obj = ResolveObj(handle);
			return obj ? sol::make_object(lua, obj->get_crafter_uid()) : sol::make_object(lua, sol::lua_nil);
		}
		if (key == "unique")
		{
			auto *obj = ResolveObj(handle);
			if (!obj)
			{
				return sol::make_object(lua, sol::lua_nil);
			}
			if (!obj->get_unique_id())
			{
				InitUid(obj);
			}
			return sol::make_object(lua, obj->get_unique_id());
		}
		if (key == "currentDurability")
		{
			auto *obj = ResolveObj(handle);
			return obj ? sol::make_object(lua, obj->get_current_durability()) : sol::make_object(lua, sol::lua_nil);
		}
		if (key == "setCurrentDurability")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object value) {
				return ObjSetCurrentDurability(runtime, handle, value);
			}));
		}
		if (key == "maxDurability")
		{
			auto *obj = ResolveObj(handle);
			return obj ? sol::make_object(lua, obj->get_maximum_durability()) : sol::make_object(lua, sol::lua_nil);
		}
		if (key == "canBeSeen")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object,
				sol::variadic_args args) {
				const sol::object viewer = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return ObjCanBeSeen(runtime, handle, viewer);
			}));
		}
		if (key == "owner")
		{
			return sol::make_object(lua, sol::as_function([&lua, handle](sol::object, sol::variadic_args args) {
				const sol::object owner = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return ObjOwner(handle, owner);
			}));
		}
		if (key == "transform")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object vnum) {
				return TransformObj(handle, vnum);
			}));
		}
		if (key == "value")
		{
			return sol::make_object(lua, sol::as_function([&lua, handle](sol::object, sol::object key_name) {
				const auto value = GetObjValue(handle, key_name);
				return value ? sol::make_object(lua, *value) : sol::make_object(lua, sol::lua_nil);
			}));
		}
		if (key == "setValue")
		{
			return sol::make_object(lua, sol::as_function([runtime, handle](sol::object, sol::object key_name,
				sol::object value) {
				return SetObjValue(runtime, handle, key_name, value);
			}));
		}
		if (key == "isValid")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object) {
				return ResolveObj(handle) != nullptr;
			}));
		}
		if (key == "echo")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object message) {
				auto *obj = ResolveObj(handle);
				if (!obj)
				{
					return false;
				}
				return EchoToRoom(MakeLuaRoomView(GetObjRoomFieldRnum(obj)), message);
			}));
		}
		if (key == "damage")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](
				sol::object, sol::object target, sol::object amount, sol::variadic_args args) {
				const sol::object type = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				auto *obj = ResolveObj(handle);
				if (!obj)
				{
					return LogLuaApiError(runtime, "damage: invalid object");
				}
				LuaRuntimeContext object_runtime = runtime;
				object_runtime.owner = nullptr;
				object_runtime.owner_obj = obj;
				return MudDamage(object_runtime, target, amount, type);
			}));
		}
		if (key == "purge")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object) {
				return PurgeObjEntity(handle);
			}));
		}
		if (key == "moveTo")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, const sol::object &target) {
				return MoveObjToTarget(handle, target);
			}));
		}
		if (key == "loadObj")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object vnum,
				sol::variadic_args args) -> sol::object {
				const sol::object options = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return LoadObjForTarget(lua, runtime, handle, vnum, options);
			}));
		}
		if (key == "loadMob")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object vnum,
				sol::variadic_args args) -> sol::object {
				const sol::object options = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return LoadMobForTarget(lua, runtime, handle, vnum, options);
			}));
		}
		if (key == "contains")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object target) {
				return BuildObjView(lua, ObjContains(handle, target), runtime);
			}));
		}
		if (key == "objects")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object) {
				return BuildLiveObjCollection(lua, handle, runtime);
			}));
		}
		if (key == "context")
		{
			const auto context = runtime.trigger ? runtime.trigger->context : 0;
			return BuildScriptContextView(lua, [handle]() -> Script * {
				auto *obj = ResolveObj(handle);
				return obj ? obj->get_script().get() : nullptr;
			}, context);
		}
		if (key == "attachTrigger")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object vnum) {
				return AttachTriggerToObj(handle, vnum);
			}));
		}
		if (key == "detachTrigger")
		{
			return sol::make_object(lua, sol::as_function([handle](sol::object, sol::object vnum) {
				return DetachTriggerFromObj(handle, vnum);
			}));
		}

		return sol::make_object(lua, sol::lua_nil);
	};
	metatable[sol::meta_function::new_index] = [](sol::this_state state) {
		return luaL_error(state, "ObjData Lua view is read-only");
	};
	view[sol::metatable_key] = metatable;

	return sol::make_object(lua, view);
}

// room:hasFlag("мирная"): флаг комнаты по имени из room_bits. Неизвестное имя -- nil и строка
// в лог скрипта.
sol::object RoomHasFlag(sol::state &lua, LuaRuntimeContext runtime, const LuaRoomView &room, const sol::object &name)
{
	const auto nil = sol::make_object(lua, sol::lua_nil);
	if (!name.is<std::string>())
	{
		LogLuaApiError(runtime, "room:hasFlag: flag name must be a string");
		return nil;
	}
	// Имена те же, что показывает OLC и понимает DG %room.flag(...)%: массив room_bits.
	// Сравнение точное, без префиксов: «для» не должно молча означать «для магов».
	const auto flag_name = name.as<std::string>();
	const Bitvector flag = ext_search_block(flag_name.c_str(), room_bits, true);
	if (!flag)
	{
		LogLuaApiError(runtime, ("room:hasFlag: unknown flag '" + flag_name + "'").c_str());
		return nil;
	}
	const auto room_rnum = ResolveLuaRoomRnum(room);
	if (room_rnum == kNowhere)
	{
		return nil;
	}
	return sol::make_object(lua, world[room_rnum]->get_flag(flag));
}

bool RoomSetFlag(LuaRuntimeContext runtime, const LuaRoomView &room, const sol::object &name,
	const sol::object &enabled)
{
	if (!name.is<std::string>())
	{
		LogLuaApiError(runtime, "room:setFlag: flag name must be a string");
		return false;
	}
	if (!enabled.is<bool>())
	{
		LogLuaApiError(runtime, "room:setFlag: flag value must be a boolean");
		return false;
	}
	const auto flag_name = name.as<std::string>();
	const Bitvector flag = ext_search_block(flag_name.c_str(), room_bits, true);
	if (!flag)
	{
		LogLuaApiError(runtime, ("room:setFlag: unknown flag '" + flag_name + "'").c_str());
		return false;
	}
	const auto room_rnum = ResolveLuaRoomRnum(room);
	if (room_rnum == kNowhere)
	{
		return false;
	}
	if (enabled.as<bool>())
	{
		world[room_rnum]->set_flag(flag);
	}
	else
	{
		world[room_rnum]->unset_flag(flag);
	}
	return true;
}

bool RoomSetCapacity(LuaRuntimeContext runtime, const LuaRoomView &room, const sol::object &value)
{
	const auto room_rnum = ResolveLuaRoomRnum(room);
	if (room_rnum == kNowhere || !value.is<int>())
	{
		return LogLuaApiError(runtime, "room:setCapacity: invalid room or value");
	}
	world[room_rnum]->capacity = std::max(RoomData::kRoomCapacityUnlimited, value.as<int>());
	return true;
}

sol::object BuildRoomView(sol::state &lua, const LuaRoomView &room, LuaRuntimeContext runtime)
{
	if (!IsValidRoom(room))
	{
		return sol::make_object(lua, sol::lua_nil);
	}

	sol::table view = lua.create_table();
	LuaEntityHandle handle(LuaEntityHandle::LuaEntityType::Room);
	handle.room_vnum = room.vnum;
	RegisterViewHandle(view, handle);
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, room, runtime, handle](sol::object, const std::string &key) -> sol::object {
		if (key == "vnum")
		{
			return sol::make_object(lua, GetRoomVnum(room));
		}
		if (key == "id")
		{
			return ResolveLuaRoomRnum(room) != kNowhere
				? sol::make_object(lua, kRoomToBase + room.vnum)
				: sol::make_object(lua, 0);
		}
		if (key == "name")
		{
			return sol::make_object(lua, GetRoomName(room));
		}
		if (key == "setName")
		{
			return sol::make_object(lua, sol::as_function([runtime, room](sol::object, sol::object name) {
				return SetRoomName(runtime, room, name);
			}));
		}
		if (key == "sectorType")
		{
			const auto room_rnum = ResolveLuaRoomRnum(room);
			return room_rnum != kNowhere
				? sol::make_object(lua, std::string(GetTypeName(world[room_rnum]->sector_type, sector_types)))
				: sol::make_object(lua, sol::lua_nil);
		}
		if (key == "capacity")
		{
			const auto room_rnum = ResolveLuaRoomRnum(room);
			return room_rnum != kNowhere
				? sol::make_object(lua, room_capacity::Limit(world[room_rnum]))
				: sol::make_object(lua, sol::lua_nil);
		}
		if (key == "setCapacity")
		{
			return sol::make_object(lua, sol::as_function([runtime, room](sol::object, sol::object value) {
				return RoomSetCapacity(runtime, room, value);
			}));
		}
		if (key == "weather")
		{
			return sol::make_object(lua, sol::as_function([&lua, room](sol::object) -> sol::object {
				const auto room_rnum = ResolveLuaRoomRnum(room);
				if (room_rnum == kNowhere)
				{
					return sol::make_object(lua, sol::lua_nil);
				}
				return BuildLuaWeatherInfo(lua, world[room_rnum]);
			}));
		}
		if (key == "setWeather")
		{
			return sol::make_object(lua, sol::as_function([runtime, room](sol::object, sol::object fields) {
				const auto room_rnum = ResolveLuaRoomRnum(room);
				if (room_rnum == kNowhere)
				{
					return false;
				}
				return SetLuaRoomWeather(runtime, room_rnum, fields);
			}));
		}
		if (key == "north")
		{
			return GetRoomExitVnumForField(lua, room, EDirection::kNorth);
		}
		if (key == "east")
		{
			return GetRoomExitVnumForField(lua, room, EDirection::kEast);
		}
		if (key == "south")
		{
			return GetRoomExitVnumForField(lua, room, EDirection::kSouth);
		}
		if (key == "west")
		{
			return GetRoomExitVnumForField(lua, room, EDirection::kWest);
		}
		if (key == "up")
		{
			return GetRoomExitVnumForField(lua, room, EDirection::kUp);
		}
		if (key == "down")
		{
			return GetRoomExitVnumForField(lua, room, EDirection::kDown);
		}
		if (key == "echo")
		{
			return sol::make_object(lua, sol::as_function([room](sol::object, sol::object message) {
				return EchoToRoom(room, message);
			}));
		}
		if (key == "asound")
		{
			return sol::make_object(lua, sol::as_function([room](sol::object, sol::object message) {
				return AsoundToRoom(room, message);
			}));
		}
		if (key == "people")
		{
			return sol::make_object(lua, sol::as_function([&lua, room, runtime](sol::object) {
				return BuildLiveRoomCollection(lua, room, runtime, true);
			}));
		}
		if (key == "peopleCount")
		{
			const auto room_rnum = ResolveLuaRoomRnum(room);
			if (room_rnum == kNowhere)
			{
				return sol::make_object(lua, sol::lua_nil);
			}
			int count = 0;
			for (auto *ch : world[room_rnum]->people)
			{
				if (!GET_INVIS_LEV(ch))
				{
					++count;
				}
			}
			return sol::make_object(lua, count);
		}
		if (key == "players")
		{
			return sol::make_object(lua, sol::as_function([&lua, room, runtime](sol::object) {
				return BuildRoomCharList(lua, room, runtime, RoomCharListMode::kPlayers);
			}));
		}
		if (key == "mobs")
		{
			return sol::make_object(lua, sol::as_function([&lua, room, runtime](sol::object) {
				return BuildRoomCharList(lua, room, runtime, RoomCharListMode::kMobs);
			}));
		}
		if (key == "chars")
		{
			return sol::make_object(lua, sol::as_function([&lua, room, runtime](sol::object) {
				return BuildRoomCharList(lua, room, runtime, RoomCharListMode::kChars);
			}));
		}
		if (key == "all")
		{
			return sol::make_object(lua, sol::as_function([&lua, room, runtime](sol::object) {
				return BuildRoomCharList(lua, room, runtime, RoomCharListMode::kAll);
			}));
		}
		if (key == "objects")
		{
			return sol::make_object(lua, sol::as_function([&lua, room, runtime](sol::object) {
				return BuildLiveRoomCollection(lua, room, runtime, false);
			}));
		}
		if (key == "hasFlag")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, room](sol::object, sol::object name) {
				return RoomHasFlag(lua, runtime, room, name);
			}));
		}
		if (key == "setFlag")
		{
			return sol::make_object(lua, sol::as_function([runtime, room](sol::object, sol::object name,
				sol::object enabled) {
				return RoomSetFlag(runtime, room, name, enabled);
			}));
		}
		if (key == "teleportCharacters")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, room](
				sol::object,
				sol::object target,
				sol::object destination,
				sol::variadic_args args) {
				const sol::object options = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return DgTeleportFromRoom(runtime, room, target, destination, options);
			}));
		}
		if (key == "exit")
		{
			return sol::make_object(lua, sol::as_function([&lua, room, runtime](sol::object, sol::object direction) {
				return BuildRoomView(lua, MakeLuaRoomView(GetRoomExit(room, direction)), runtime);
			}));
		}
		if (key == "direction")
		{
			return sol::make_object(lua, sol::as_function([&lua, room](sol::object, sol::object direction) {
				int dir = 0;
				if (!GetLuaDirection(direction, dir))
				{
					return sol::make_object(lua, sol::lua_nil);
				}
				const auto vnum = GetRoomExitVnum(room, static_cast<EDirection>(dir));
				return vnum != 0 ? sol::make_object(lua, vnum) : sol::make_object(lua, sol::lua_nil);
			}));
		}
		if (key == "runestone")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, room](sol::object,
				sol::variadic_args args) {
				return RoomRunestone(lua, runtime, room, args);
			}));
		}
		if (key == "portal")
		{
			return sol::make_object(lua, sol::as_function([runtime, room](sol::object, sol::object to,
				sol::object minutes) {
				return OpenLuaPortal(runtime, ResolveLuaRoomRnum(room), to, minutes);
			}));
		}
		if (key == "setExit")
		{
			return sol::make_object(lua, sol::as_function([room](sol::object, sol::object direction, sol::object options) {
				return SetRoomExit(room, direction, options);
			}));
		}
		if (key == "purgeExit")
		{
			return sol::make_object(lua, sol::as_function([room](sol::object, sol::object direction) {
				return PurgeRoomExit(room, direction);
			}));
		}
		if (key == "loadObj")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object vnum,
				sol::variadic_args args) -> sol::object {
				const sol::object options = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return LoadObjForTarget(lua, runtime, handle, vnum, options);
			}));
		}
		if (key == "loadMob")
		{
			return sol::make_object(lua, sol::as_function([&lua, runtime, handle](sol::object, sol::object vnum,
				sol::variadic_args args) -> sol::object {
				const sol::object options = args.size() > 0
					? static_cast<sol::object>(args[0])
					: sol::make_object(lua, sol::lua_nil);
				return LoadMobForTarget(lua, runtime, handle, vnum, options);
			}));
		}
		if (key == "context")
		{
			const auto context = runtime.trigger ? runtime.trigger->context : 0;
			return BuildScriptContextView(lua, [room]() -> Script * {
				const auto room_rnum = ResolveLuaRoomRnum(room);
				return room_rnum != kNowhere ? world[room_rnum]->script.get() : nullptr;
			}, context);
		}
		if (key == "attachTrigger")
		{
			return sol::make_object(lua, sol::as_function([room](sol::object, sol::object vnum) {
				return AttachTriggerToRoom(room, vnum);
			}));
		}
		if (key == "detachTrigger")
		{
			return sol::make_object(lua, sol::as_function([room](sol::object, sol::object vnum) {
				return DetachTriggerFromRoom(room, vnum);
			}));
		}

		return sol::make_object(lua, sol::lua_nil);
	};
	metatable[sol::meta_function::new_index] = [](sol::this_state state) {
		return luaL_error(state, "RoomData Lua view is read-only");
	};
	view[sol::metatable_key] = metatable;

	return sol::make_object(lua, view);
}

sol::object BuildRoomView(sol::state &lua, CharData *owner, LuaRuntimeContext runtime)
{
	if (!owner || owner->in_room == kNowhere)
	{
		return sol::make_object(lua, sol::lua_nil);
	}

	return BuildRoomView(lua, MakeLuaRoomView(owner->in_room), runtime);
}

sol::object BuildRoomViewByVnum(sol::state &lua, const sol::object &vnum, LuaRuntimeContext runtime)
{
	if (!vnum.is<int>())
	{
		return sol::make_object(lua, sol::lua_nil);
	}

	return BuildRoomView(lua, LuaRoomView{vnum.as<int>()}, runtime);
}

RoomRnum GetRoomFromLua(const sol::object &room)
{
	if (room.is<int>())
	{
		return GetRoomRnum(room.as<int>());
	}
	if (!room.is<sol::table>())
	{
		return kNowhere;
	}

	sol::table room_table = room;
	const sol::object vnum = room_table["vnum"];
	return vnum.is<int>() ? GetRoomRnum(vnum.as<int>()) : kNowhere;
}

std::optional<LuaTriggerTarget> ResolveLuaTriggerTarget(const sol::object &target)
{
	const auto handle = GetViewHandle(target);
	if (!handle)
	{
		return std::nullopt;
	}

	if (handle->type == LuaEntityHandle::LuaEntityType::Char)
	{
		auto *mob = ResolveChar(*handle);
		auto *script = mob && mob->script ? mob->script.get() : nullptr;
		if (!mob || !script || script->is_purged())
		{
			return std::nullopt;
		}

		LuaTriggerTarget result;
		result.type = LuaTriggerOwnerType::Mob;
		result.mob = mob;
		result.script = script;
		result.mob_uid = mob->get_uid();
		return result;
	}
	if (handle->type == LuaEntityHandle::LuaEntityType::Obj)
	{
		auto *object = ResolveObj(*handle);
		auto *script = object && object->get_script() ? object->get_script().get() : nullptr;
		if (!object || !script || script->is_purged())
		{
			return std::nullopt;
		}

		LuaTriggerTarget result;
		result.type = LuaTriggerOwnerType::Object;
		result.object = object;
		result.script = script;
		result.object_id = object->get_uid();
		return result;
	}
	if (handle->type == LuaEntityHandle::LuaEntityType::Room)
	{
		const auto room_vnum = handle->room_vnum;
		const auto room = GetRoomRnum(room_vnum);
		if (room == kNowhere)
		{
			return std::nullopt;
		}

		auto *script = world[room]->script ? world[room]->script.get() : nullptr;
		if (!script || script->is_purged())
		{
			return std::nullopt;
		}

		LuaTriggerTarget result;
		result.type = LuaTriggerOwnerType::Room;
		result.room = room;
		result.script = script;
		result.room_vnum = room_vnum;
		return result;
	}

	return std::nullopt;
}

} // namespace lua_scripting

#endif // WITH_LUA_SCRIPTING

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
