#include "engine/scripting/lua/lua_zones.h"

#if defined(WITH_LUA_SCRIPTING)

#include "engine/db/db.h"
#include "engine/db/obj_prototypes.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/room_data.h"
#include "engine/entities/zone.h"
#include "engine/network/descriptor_data.h"
#include "gameplay/mechanics/dungeons.h"
#include "gameplay/classes/recalc_mob_params_by_vnum.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/stable_objs.h"
#include "utils/utils.h"
#include "utils/utils_string.h"

#include <fmt/format.h>

#include <string>
#include <vector>

namespace lua_scripting {

namespace {

bool ZonesApiError(LuaRuntimeContext runtime, const std::string &message)
{
	return LogLuaApiError(runtime, message.c_str());
}

ZoneRnum ZonesFindRnum(ZoneVnum zone_vnum)
{
	const auto rnum = GetZoneRnum(zone_vnum);
	return rnum >= 0 && rnum < static_cast<ZoneRnum>(zone_table.size()) ? rnum : kNoZone;
}

bool ZonesRoomInZone(RoomRnum room, ZoneRnum zone_rnum)
{
	return room != kNowhere && room >= 0 && room <= top_of_world && world[room]->zone_rn == zone_rnum;
}

bool ZonesVnumInZone(int vnum, ZoneRnum zone_rnum)
{
	const auto &zone = zone_table[zone_rnum];
	return vnum >= zone.vnum * 100 && vnum <= zone.top;
}

// Комната, где в итоге лежит предмет: на полу, у персонажа (в инвентаре или надет) или в
// контейнере любой вложенности.
RoomRnum ZonesObjRoom(const ObjData *obj)
{
	while (obj->get_in_obj())
	{
		obj = obj->get_in_obj();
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

// Чистить или удалять зону, к которой относится владелец триггера, нельзя: вместе с зоной уйдут
// владелец и сам выполняющийся триггер. Удаление подземелья забирает не только содержимое его
// комнат, но и мобов и предметы с номерами этой зоны в любом месте мира.
bool ZonesOwnerInZone(LuaRuntimeContext runtime, ZoneRnum zone_rnum)
{
	if (runtime.owner)
	{
		return ZonesRoomInZone(runtime.owner->in_room, zone_rnum)
			|| (runtime.owner->IsNpc() && ZonesVnumInZone(GET_MOB_VNUM(runtime.owner), zone_rnum));
	}
	if (runtime.owner_obj)
	{
		return ZonesRoomInZone(ZonesObjRoom(runtime.owner_obj), zone_rnum)
			|| ZonesVnumInZone(runtime.owner_obj->get_vnum(), zone_rnum);
	}
	return ZonesRoomInZone(runtime.owner_room, zone_rnum);
}

enum class ZoneCharListMode { kChars, kPlayers, kMobs, kAll };

sol::object ZoneCharList(sol::state &lua, LuaRuntimeContext runtime, ZoneVnum zone_vnum, ZoneCharListMode mode)
{
	sol::table result = lua.create_table();
	const auto rnum = ZonesFindRnum(zone_vnum);
	if (rnum == kNoZone)
	{
		return sol::make_object(lua, result);
	}

	int from = 0;
	int to = 0;
	if (!GetZoneRooms(rnum, &from, &to))
	{
		return sol::make_object(lua, result);
	}
	int index = 1;
	if (mode == ZoneCharListMode::kPlayers)
	{
		for (auto *d = descriptor_list; d; d = d->next)
		{
			if (d->state != EConState::kPlaying || !d->character || GET_INVIS_LEV(d->character) > 0)
			{
				continue;
			}
			if (d->character->in_room >= from && d->character->in_room <= to)
			{
				result[index++] = BuildCharView(lua, d->character.get(), runtime);
			}
		}
		return sol::make_object(lua, result);
	}
	for (RoomRnum room = from; room <= to; ++room)
	{
		for (auto *ch : world[room]->people)
		{
			bool include = false;
			if (mode == ZoneCharListMode::kAll)
			{
				include = true;
			}
			else if (mode == ZoneCharListMode::kMobs)
			{
				include = ch->IsNpc() && !IsCharmice(ch);
			}
			else
			{
				include = (!ch->IsNpc() || IsCharmice(ch)) && GET_INVIS_LEV(ch) <= 0;
			}
			if (!include)
			{
				continue;
			}
			result[index++] = BuildCharView(lua, ch, runtime);
		}
	}
	return sol::make_object(lua, result);
}

sol::object ZoneChars(sol::state &lua, LuaRuntimeContext runtime, ZoneVnum zone_vnum)
{
	return ZoneCharList(lua, runtime, zone_vnum, ZoneCharListMode::kChars);
}

bool ZoneRecalc(LuaRuntimeContext runtime, ZoneVnum zone_vnum, const sol::object &remort,
	const sol::object &level, const sol::object &difficulty)
{
	if (!remort.is<int>() || !level.is<int>() || !difficulty.is<int>())
	{
		return ZonesApiError(runtime, "zone:recalc: remort, level and difficulty must be numbers");
	}
	const auto rnum = ZonesFindRnum(zone_vnum);
	if (rnum == kNoZone || zone_table[rnum].vnum < dungeons::kZoneStartDungeons
		|| zone_table[rnum].copy_from_zone <= 0)
	{
		return ZonesApiError(runtime, fmt::format("zone:recalc: zone {} is not a dungeon", zone_vnum));
	}
	if (ZonesOwnerInZone(runtime, rnum))
	{
		return ZonesApiError(runtime, fmt::format("zone:recalc: trigger owner is inside zone {}", zone_vnum));
	}
	log("Lua trigger #%d (%s): пересчитываю зону %d (оригинал %d) %d %d %d",
		GetTriggerVnum(runtime.trigger), GetTriggerName(runtime.trigger), zone_vnum,
		zone_table[rnum].copy_from_zone, remort.as<int>(), level.as<int>(), difficulty.as<int>());
	std::string error;
	if (!RecalcAndResetZone({zone_vnum, remort.as<int>(), level.as<int>(), difficulty.as<int>()}, error))
	{
		return ZonesApiError(runtime, "zone:recalc: " + error);
	}
	return true;
}

bool ZoneDeleteDungeon(LuaRuntimeContext runtime, ZoneVnum zone_vnum)
{
	const auto rnum = ZonesFindRnum(zone_vnum);
	if (rnum == kNoZone || zone_table[rnum].copy_from_zone <= 0)
	{
		return ZonesApiError(runtime, fmt::format("zone:deleteDungeon: zone {} is not a dungeon", zone_vnum));
	}
	if (ZonesOwnerInZone(runtime, rnum))
	{
		return ZonesApiError(runtime, fmt::format("zone:deleteDungeon: trigger owner is inside zone {}", zone_vnum));
	}
	dungeons::DungeonReset(rnum);
	return true;
}

bool ZoneReset(LuaRuntimeContext runtime, ZoneVnum zone_vnum)
{
	const auto rnum = ZonesFindRnum(zone_vnum);
	if (rnum == kNoZone)
	{
		return ZonesApiError(runtime, fmt::format("zone:reset: unknown zone {}", zone_vnum));
	}
	UniqueList<ZoneRnum> zone_repop_list;
	zone_repop_list.push_back(rnum);
	DecayObjectsOnRepop(zone_repop_list);
	ResetZone(rnum);
	return true;
}

} // namespace

void AddZoneDungeonMembers(sol::state &lua, LuaRuntimeContext runtime, sol::table &zone, ZoneVnum zone_vnum)
{
	const auto rnum = ZonesFindRnum(zone_vnum);
	if (rnum == kNoZone)
	{
		return;
	}
	// copyFrom и entrance читаются при каждом обращении: подземелье создают и удаляют, пока
	// представление зоны живёт в переменной.
	sol::table metatable = lua.create_table();
	metatable[sol::meta_function::index] = [&lua, zone_vnum](sol::object, const std::string &key) -> sol::object {
		const auto current = ZonesFindRnum(zone_vnum);
		if (current == kNoZone)
		{
			return sol::make_object(lua, sol::lua_nil);
		}
		if (key == "copyFrom")
		{
			return sol::make_object(lua, zone_table[current].copy_from_zone);
		}
		if (key == "entrance")
		{
			// entrance в zone_table -- vnum комнаты, а не rnum, несмотря на тип поля.
			return sol::make_object(lua, static_cast<int>(zone_table[current].entrance));
		}
		return sol::make_object(lua, sol::lua_nil);
	};
	zone[sol::metatable_key] = metatable;
	zone["chars"] = [&lua, runtime, zone_vnum](sol::object) {
		return ZoneChars(lua, runtime, zone_vnum);
	};
	zone["players"] = [&lua, runtime, zone_vnum](sol::object) {
		return ZoneCharList(lua, runtime, zone_vnum, ZoneCharListMode::kPlayers);
	};
	zone["mobs"] = [&lua, runtime, zone_vnum](sol::object) {
		return ZoneCharList(lua, runtime, zone_vnum, ZoneCharListMode::kMobs);
	};
	zone["all"] = [&lua, runtime, zone_vnum](sol::object) {
		return ZoneCharList(lua, runtime, zone_vnum, ZoneCharListMode::kAll);
	};
	zone["recalc"] = [runtime, zone_vnum](sol::object, const sol::object &remort, const sol::object &level,
		const sol::object &difficulty) {
		return ZoneRecalc(runtime, zone_vnum, remort, level, difficulty);
	};
	zone["deleteDungeon"] = [runtime, zone_vnum](sol::object) {
		return ZoneDeleteDungeon(runtime, zone_vnum);
	};
	zone["reset"] = [runtime, zone_vnum](sol::object) {
		return ZoneReset(runtime, zone_vnum);
	};
}

sol::object LuaCreateDungeon(sol::state &lua, LuaRuntimeContext runtime, const sol::object &zones)
{
	const auto nil = sol::make_object(lua, sol::lua_nil);
	if (zones.is<int>())
	{
		const auto copy = dungeons::ZoneCopy(zones.as<int>());
		if (copy <= 0)
		{
			ZonesApiError(runtime, fmt::format("mud.createDungeon: zone {} was not copied", zones.as<int>()));
			return nil;
		}
		return sol::make_object(lua, zone_table[copy].vnum);
	}
	if (zones.get_type() != sol::type::table)
	{
		ZonesApiError(runtime, "mud.createDungeon: zone vnum or array of zone vnums expected");
		return nil;
	}

	const auto list = zones.as<sol::table>();
	std::vector<std::string> tokens;
	for (std::size_t i = 1; i <= list.size(); ++i)
	{
		const sol::object item = list[i];
		if (!item.is<int>())
		{
			ZonesApiError(runtime, "mud.createDungeon: zone vnums must be numbers");
			return nil;
		}
		tokens.push_back(std::to_string(item.as<int>()));
	}
	if (tokens.empty())
	{
		ZonesApiError(runtime, "mud.createDungeon: empty zone list");
		return nil;
	}

	std::string error;
	const auto created = dungeons::CreateComplexDungeon(tokens, error);
	if (created == "0")
	{
		ZonesApiError(runtime, "mud.createDungeon: " + (error.empty() ? std::string("dungeon was not created") : error));
		return nil;
	}
	sol::table result = lua.create_table();
	int index = 1;
	for (const auto &vnum : utils::Split(created, ' '))
	{
		result[index++] = std::stoi(vnum);
	}
	return sol::make_object(lua, result);
}

bool LuaCanLoadObj(LuaRuntimeContext runtime, const sol::object &vnum)
{
	if (!vnum.is<int>())
	{
		return ZonesApiError(runtime, "mud.canLoadObj: vnum must be a number");
	}
	const auto rnum = GetObjRnum(vnum.as<int>());
	if (rnum == 0)
	{
		// rnum 0 -- служебный прототип, из него движок делает трупы и деньги.
		return ZonesApiError(runtime, fmt::format("mud.canLoadObj: #{} is a service prototype", vnum.as<int>()));
	}
	if (rnum < 0)
	{
		return ZonesApiError(runtime, fmt::format("mud.canLoadObj: no object #{}", vnum.as<int>()));
	}
	// Как DG %world.CanBeLoaded%: без лимита -- всегда можно, иначе по MIW.
	if (stable_objs::IsTimerUnlimited(obj_proto[rnum].get()) || GetObjMIW(rnum) < 0)
	{
		return true;
	}
	return obj_proto.actual_count(rnum) < GetObjMIW(rnum);
}

} // namespace lua_scripting

#endif // WITH_LUA_SCRIPTING

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
