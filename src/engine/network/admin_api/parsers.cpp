/**
 \file parsers.cpp
 \brief JSON to Entity parsing implementation
 \authors Bylins team
 \date 2026-02-13
*/

#include "parsers.h"
#include "json_helpers.h"
#include "../../../engine/structs/structs.h"
#include "../../../engine/entities/mob_limits.h"
#include "../../../gameplay/mechanics/dead_load.h"
#include "../../../gameplay/core/constants.h"
#include "../../../engine/entities/obj_values_layout.h"

namespace admin_api::parsers {

using namespace admin_api::json;

// ============================================================================
// Mob Parsing
// ============================================================================

void ParseMobUpdate(CharData* mob, const nlohmann::json& data)
{
	if (!mob)
	{
		return;
	}

	// === NAMES ===
	if (HasObject(data, "names"))
	{
		const auto& names = data["names"];
		if (HasString(names, "aliases"))
		{
			auto aliases = names["aliases"].get<std::string>();
			mob->set_npc_name(aliases);
			mob->SetCharAliases(aliases);
		}
		if (HasString(names, "nominative"))
		{
			mob->player_data.PNames[grammar::ECase::kNom] = names["nominative"].get<std::string>();
		}
		if (HasString(names, "genitive"))
		{
			mob->player_data.PNames[grammar::ECase::kGen] = names["genitive"].get<std::string>();
		}
		if (HasString(names, "dative"))
		{
			mob->player_data.PNames[grammar::ECase::kDat] = names["dative"].get<std::string>();
		}
		if (HasString(names, "accusative"))
		{
			mob->player_data.PNames[grammar::ECase::kAcc] = names["accusative"].get<std::string>();
		}
		if (HasString(names, "instrumental"))
		{
			mob->player_data.PNames[grammar::ECase::kIns] = names["instrumental"].get<std::string>();
		}
		if (HasString(names, "prepositional"))
		{
			mob->player_data.PNames[grammar::ECase::kPre] = names["prepositional"].get<std::string>();
		}
	}

	// === DESCRIPTIONS ===
	if (HasObject(data, "descriptions"))
	{
		const auto& descriptions = data["descriptions"];
		if (HasString(descriptions, "short_desc"))
		{
			// long_descr is the "in room" line; the engine prints it verbatim and
			// relies on a trailing newline (legacy data and convert_to_yaml.py both
			// honour this). Enforce the invariant so API-created mobs don't run their
			// room lines together when several stand in the same room.
			std::string ldesc = descriptions["short_desc"].get<std::string>();
			if (!ldesc.empty() && ldesc.back() != '\n')
			{
				ldesc += '\n';
			}
			mob->player_data.long_descr = ldesc;
		}
		if (HasString(descriptions, "long_desc"))
		{
			mob->player_data.description = descriptions["long_desc"].get<std::string>();
		}
	}

	// === STATS ===
	if (HasObject(data, "stats"))
	{
		const auto& stats = data["stats"];

		if (HasNumber(stats, "level"))
		{
			mob->set_level(stats["level"].get<int>());
		}
		if (HasNumber(stats, "armor"))
		{
			mob->real_abils.armor = mob_limits::kArmorClass.Clamp(stats["armor"].get<int>());
		}
		if (HasNumber(stats, "hitroll_penalty"))
		{
			mob->real_abils.hitroll = mob_limits::kHitroll.Clamp(stats["hitroll_penalty"].get<int>());
		}
		if (HasNumber(stats, "sex"))
		{
			mob->set_sex(static_cast<EGender>(stats["sex"].get<int>()));
		}
		if (HasNumber(stats, "race"))
		{
			mob->set_race(stats["race"].get<int>());
		}
		if (HasNumber(stats, "alignment"))
		{
			mob->char_specials.saved.alignment = stats["alignment"].get<int>();
		}

		// HP (dice format)
		if (HasObject(stats, "hp"))
		{
			const auto& hp = stats["hp"];
			if (HasNumber(hp, "dice_count"))
			{
				mob->mem_queue.total = mob_limits::kHpDiceCount.Clamp(hp["dice_count"].get<int>());
			}
			if (HasNumber(hp, "dice_size"))
			{
				mob->mem_queue.stored = mob_limits::kHpDiceSize.Clamp(hp["dice_size"].get<int>());
			}
			if (HasNumber(hp, "bonus"))
			{
				mob->set_hit(mob_limits::kHpBonus.Clamp(hp["bonus"].get<int>()));
			}
		}

		// Damage (dice format)
		if (HasObject(stats, "damage"))
		{
			const auto& dmg = stats["damage"];
			if (HasNumber(dmg, "dice_count"))
			{
				mob->mob_specials.damnodice = mob_limits::kDamDiceCount.Clamp(dmg["dice_count"].get<int>());
			}
			if (HasNumber(dmg, "dice_size"))
			{
				mob->mob_specials.damsizedice = mob_limits::kDamDiceSize.Clamp(dmg["dice_size"].get<int>());
			}
			if (HasNumber(dmg, "bonus"))
			{
				mob->real_abils.damroll = mob_limits::kDamroll.Clamp(dmg["bonus"].get<int>());
			}
		}
	}

	// === ABILITIES ===
	if (HasObject(data, "abilities"))
	{
		const auto& abilities = data["abilities"];
		if (HasNumber(abilities, "strength"))
		{
			mob->set_str(mob_limits::kBaseStat.Clamp(abilities["strength"].get<int>()));
		}
		if (HasNumber(abilities, "dexterity"))
		{
			mob->set_dex(mob_limits::kBaseStat.Clamp(abilities["dexterity"].get<int>()));
		}
		if (HasNumber(abilities, "constitution"))
		{
			mob->set_con(mob_limits::kBaseStat.Clamp(abilities["constitution"].get<int>()));
		}
		if (HasNumber(abilities, "intelligence"))
		{
			mob->set_int(mob_limits::kBaseStat.Clamp(abilities["intelligence"].get<int>()));
		}
		if (HasNumber(abilities, "wisdom"))
		{
			mob->set_wis(mob_limits::kBaseStat.Clamp(abilities["wisdom"].get<int>()));
		}
		if (HasNumber(abilities, "charisma"))
		{
			mob->set_cha(mob_limits::kBaseStat.Clamp(abilities["charisma"].get<int>()));
		}
	}

	// === PHYSICAL CHARACTERISTICS ===
	if (HasObject(data, "physical"))
	{
		const auto& physical = data["physical"];
		if (HasNumber(physical, "height"))
		{
			GET_HEIGHT(mob) = static_cast<ubyte>(mob_limits::kHeight.Clamp(physical["height"].get<int>()));
		}
		if (HasNumber(physical, "weight"))
		{
			GET_WEIGHT(mob) = static_cast<ubyte>(mob_limits::kWeight.Clamp(physical["weight"].get<int>()));
		}
		if (HasNumber(physical, "size"))
		{
			GET_SIZE(mob) = static_cast<sbyte>(mob_limits::kSize.Clamp(physical["size"].get<int>()));
		}
		if (HasNumber(physical, "extra_attack"))
		{
			mob->mob_specials.extra_attack = mob_limits::kExtraAttack.Clamp(physical["extra_attack"].get<int>());
		}
		if (HasNumber(physical, "like_work"))
		{
			mob->mob_specials.like_work = mob_limits::kLikeWork.Clamp(physical["like_work"].get<int>());
		}
		if (HasNumber(physical, "maxfactor"))
		{
			mob->mob_specials.MaxFactor = mob_limits::kMaxFactor.Clamp(physical["maxfactor"].get<int>());
		}
		if (HasNumber(physical, "remort"))
		{
			mob->set_remort(mob_limits::kRemort.Clamp(physical["remort"].get<int>()));
		}
	}

	// === DEATH LOAD ===
	if (HasArray(data, "death_load"))
	{
		mob->dl_list.clear();
		for (const auto& dl_item : data["death_load"])
		{
			dead_load::LoadingItem item;
			item.obj_vnum = GetField(dl_item, "obj_vnum", 0);
			item.load_prob = GetField(dl_item, "load_prob", 0);
			item.load_type = GetField(dl_item, "load_type", 0);
			item.spec_param = GetField(dl_item, "spec_param", 0);
			if (item.obj_vnum > 0)
			{
				mob->dl_list.push_back(item);
			}
		}
	}

	// === NPC ROLES ===
	if (HasArray(data, "roles"))
	{
		CharData::role_t new_roles;
		for (const auto& role_idx : data["roles"])
		{
			if (role_idx.is_number_unsigned())
			{
				unsigned idx = role_idx.get<unsigned>();
				if (idx < new_roles.size())
				{
					new_roles.set(idx);
				}
			}
		}
		mob->set_role(new_roles);
	}

	// === RESISTANCES ===
	if (HasObject(data, "resistances"))
	{
		const auto& resistances = data["resistances"];
		if (HasNumber(resistances, "fire"))
		{
			mob->add_abils.apply_resistance[to_underlying(EResist::kFire)] = mob_limits::kResistance.Clamp(resistances["fire"].get<int>());
		}
		if (HasNumber(resistances, "air"))
		{
			mob->add_abils.apply_resistance[to_underlying(EResist::kAir)] = mob_limits::kResistance.Clamp(resistances["air"].get<int>());
		}
		if (HasNumber(resistances, "water"))
		{
			mob->add_abils.apply_resistance[to_underlying(EResist::kWater)] = mob_limits::kResistance.Clamp(resistances["water"].get<int>());
		}
		if (HasNumber(resistances, "earth"))
		{
			mob->add_abils.apply_resistance[to_underlying(EResist::kEarth)] = mob_limits::kResistance.Clamp(resistances["earth"].get<int>());
		}
		if (HasNumber(resistances, "vitality"))
		{
			mob->add_abils.apply_resistance[to_underlying(EResist::kVitality)] = mob_limits::kResistance.Clamp(resistances["vitality"].get<int>());
		}
		if (HasNumber(resistances, "mind"))
		{
			mob->add_abils.apply_resistance[to_underlying(EResist::kMind)] = mob_limits::kResistance.Clamp(resistances["mind"].get<int>());
		}
		if (HasNumber(resistances, "immunity"))
		{
			mob->add_abils.apply_resistance[to_underlying(EResist::kImmunity)] = mob_limits::kResistance.Clamp(resistances["immunity"].get<int>());
		}
	}

	// === SAVINGS ===
	if (HasObject(data, "savings"))
	{
		const auto& savings = data["savings"];
		if (HasNumber(savings, "will"))
		{
			mob->add_abils.apply_saving_throw[to_underlying(ESaving::kWill)] = mob_limits::kSaving.Clamp(savings["will"].get<int>());
		}
		if (HasNumber(savings, "stability"))
		{
			mob->add_abils.apply_saving_throw[to_underlying(ESaving::kStability)] = mob_limits::kSaving.Clamp(savings["stability"].get<int>());
		}
		if (HasNumber(savings, "reflex"))
		{
			mob->add_abils.apply_saving_throw[to_underlying(ESaving::kReflex)] = mob_limits::kSaving.Clamp(savings["reflex"].get<int>());
		}
	}

	// === POSITION ===
	if (HasObject(data, "position"))
	{
		const auto& position = data["position"];
		if (HasNumber(position, "default_position"))
		{
			mob->mob_specials.default_pos = static_cast<EPosition>(position["default_position"].get<int>());
		}
		if (HasNumber(position, "load_position"))
		{
			mob->SetPosition(static_cast<EPosition>(position["load_position"].get<int>()));
		}
	}

	// === BEHAVIOR ===
	if (HasObject(data, "behavior"))
	{
		const auto& behavior = data["behavior"];
		if (HasNumber(behavior, "class"))
		{
			mob->set_class(static_cast<ECharClass>(behavior["class"].get<int>()));
		}
		if (HasNumber(behavior, "attack_type"))
		{
			mob->mob_specials.attack_type = mob_limits::kBareHandAttack.Clamp(behavior["attack_type"].get<int>());
		}

		// Gold (dice format)
		if (HasObject(behavior, "gold"))
		{
			const auto& gold = behavior["gold"];
			if (HasNumber(gold, "dice_count"))
			{
				mob->mob_specials.GoldNoDs = gold["dice_count"].get<int>();
			}
			if (HasNumber(gold, "dice_size"))
			{
				mob->mob_specials.GoldSiDs = gold["dice_size"].get<int>();
			}
		}

		// Helpers (array of mob vnums) - not implemented yet
		if (HasArray(behavior, "helpers"))
		{
			// TODO: Parse helpers array and update mob->mob_specials.helper
		}
	}

	// === FLAGS ===
	if (HasObject(data, "flags"))
	{
		const auto& flags = data["flags"];

		// mob_flags array
		ParseFlags<EMobFlag>(flags, "mob_flags", mob->char_specials.saved.mob_flags);

		// npc_flags array
		ParseFlags<ENpcFlag>(flags, "npc_flags", mob->mob_specials.npc_flags);

		// affect_flags array
		// affect_flags: EAffect is renumbered to plain ints, but the JSON still encodes the legacy
		// packed value (plane<<30 | 1<<bit). Convert packed -> flat bit index before setting.
		if (HasArray(flags, "affect_flags")) {
			for (const auto &flag_val : flags["affect_flags"]) {
				if (flag_val.is_number_integer()) {
					mob->char_specials.saved.affected_by.set_index(
						bitset_flags_detail::packed_to_index(static_cast<std::uint32_t>(flag_val.get<int>())));
				}
			}
		}
	}
	// Legacy flat flags array (backward compatibility)
	else if (HasArray(data, "flags"))
	{
		ParseFlags<EMobFlag>(data, "flags", mob->char_specials.saved.mob_flags);
	}

	// Legacy npc_flags array at root level
	if (HasArray(data, "npc_flags"))
	{
		ParseFlags<ENpcFlag>(data, "npc_flags", mob->mob_specials.npc_flags);
	}

	// === TRIGGERS ===
	if (HasArray(data, "triggers"))
	{
		// Allocate proto_script if needed
		if (!mob->proto_script)
		{
			mob->proto_script = std::make_shared<std::list<int>>();
		}
		mob->proto_script->clear();

		for (const auto& trig_vnum : data["triggers"])
		{
			if (trig_vnum.is_number_integer())
			{
				mob->proto_script->push_back(trig_vnum.get<int>());
			}
		}
	}
}

// ============================================================================
// Object Parsing (stub for now)
// ============================================================================

void ParseObjectUpdate(CObjectPrototype* obj, const nlohmann::json& data)
{
	if (!obj)
	{
		return;
	}

	// Basic text fields
	if (HasString(data, "aliases"))
	{
		obj->set_aliases(data["aliases"].get<std::string>());
	}
	if (HasString(data, "short_desc"))
	{
		obj->set_short_description(data["short_desc"].get<std::string>());
	}
	if (HasString(data, "description"))
	{
		obj->set_description(data["description"].get<std::string>());
	}
	if (HasString(data, "action_desc"))
	{
		obj->set_action_description(data["action_desc"].get<std::string>());
	}

	// Grammatical cases (support both "pnames" and "names" keys)
	auto names_data = data.contains("names") ? data["names"] : (data.contains("pnames") ? data["pnames"] : nlohmann::json{});
	if (!names_data.is_null())
	{
		if (names_data.contains("nominative"))
		{
			obj->set_PName(grammar::ECase::kNom, names_data["nominative"].get<std::string>());
		}
		if (names_data.contains("genitive"))
		{
			obj->set_PName(grammar::ECase::kGen, names_data["genitive"].get<std::string>());
		}
		if (names_data.contains("dative"))
		{
			obj->set_PName(grammar::ECase::kDat, names_data["dative"].get<std::string>());
		}
		if (names_data.contains("accusative"))
		{
			obj->set_PName(grammar::ECase::kAcc, names_data["accusative"].get<std::string>());
		}
		if (names_data.contains("instrumental"))
		{
			obj->set_PName(grammar::ECase::kIns, names_data["instrumental"].get<std::string>());
		}
		if (names_data.contains("prepositional"))
		{
			obj->set_PName(grammar::ECase::kPre, names_data["prepositional"].get<std::string>());
		}
	}

	// Numeric properties
	if (data.contains("weight"))
	{
		obj->set_weight(data["weight"].get<int>());
	}
	if (data.contains("cost"))
	{
		obj->set_cost(data["cost"].get<int>());
	}
	if (data.contains("rent_on"))
	{
		obj->set_rent_on(data["rent_on"].get<int>());
	}
	if (data.contains("rent_off"))
	{
		obj->set_rent_off(data["rent_off"].get<int>());
	}

	// Type and material
	if (data.contains("type"))
	{
		obj->set_type(static_cast<EObjType>(data["type"].get<int>()));
	}

	// spec_param: per-type special parameter (loader reads top-level "spec_param",
	// yaml_world_data_source.cpp:2003). For weapons it is the associated ESkill
	// (e.g. kBows for a bow); without it the YAML format/OLC support it but the
	// API did not, so weapon-skill could not be set through the API.
	if (data.contains("spec_param"))
	{
		obj->set_spec_param(data["spec_param"].get<int>());
	}
	if (data.contains("material"))
	{
		obj->set_material(static_cast<EObjMaterial>(data["material"].get<int>()));
	}

	// Sex
	if (data.contains("sex"))
	{
		obj->set_sex(static_cast<EGender>(data["sex"].get<int>()));
	}

	// Level (maps to minimum_remorts to match serializer)
	if (data.contains("level"))
	{
		obj->set_minimum_remorts(data["level"].get<int>());
	}

	// Timer
	if (data.contains("timer"))
	{
		obj->set_timer(data["timer"].get<int>());
	}

	// issue #4489: named values {KEY: n}. A listed key is set; 0 or null removes it; keys not listed
	// stay. A key the object's type does not carry is an error. Keys the type no longer carries
	// (the type changed) are dropped.
	if (data.contains("values"))
	{
		const auto &values = data["values"];
		if (!values.is_object())
		{
			throw std::invalid_argument("values must be an object {KEY: number}");
		}
		for (const auto &[name, value] : values.items())
		{
			const auto key = obj_values::KeyFromName(name);
			if (!key)
			{
				throw std::invalid_argument("unknown value key: " + name);
			}
			if (!obj_values::IsAllowedKey(obj->get_type(), *key))
			{
				throw std::invalid_argument("value key " + name + " is not carried by this object type");
			}
			const int number = value.is_null() ? 0 : value.get<int>();
			if (number != 0)
			{
				obj->SetValue(*key, number);
			}
			else
			{
				obj->RemoveValue(*key);
			}
		}
	}
	obj->remove_incorrect_values_keys(obj->get_type());

	// Extra flags (array of 4 plane values)
	if (data.contains("extra_flags") && data["extra_flags"].is_array())
	{
		BitsetFlags<EObjFlag> flags;
		for (size_t i = 0; i < 4 && i < data["extra_flags"].size(); ++i)
		{
			flags.set_plane(i, data["extra_flags"][i].get<Bitvector>());
		}
		obj->set_extra_flags(flags);
	}

	// Wear flags (single integer bitmask)
	if (data.contains("wear_flags"))
	{
		obj->set_wear_flags(data["wear_flags"].get<int>());
	}

	// Anti flags (array of 4 plane values)
	if (data.contains("anti_flags") && data["anti_flags"].is_array())
	{
		BitsetFlags<EAntiFlag> flags;
		for (size_t i = 0; i < 4 && i < data["anti_flags"].size(); ++i)
		{
			flags.set_plane(i, data["anti_flags"][i].get<Bitvector>());
		}
		obj->set_anti_flags(flags);
	}

	// No flags (array of 4 plane values)
	if (data.contains("no_flags") && data["no_flags"].is_array())
	{
		BitsetFlags<ENoFlag> flags;
		for (size_t i = 0; i < 4 && i < data["no_flags"].size(); ++i)
		{
			flags.set_plane(i, data["no_flags"][i].get<Bitvector>());
		}
		obj->set_no_flags(flags);
	}

	// Affects
	if (data.contains("affects") && data["affects"].is_array())
	{
		size_t idx = 0;
		for (const auto &affect : data["affects"])
		{
			if (idx >= kMaxObjAffect)
			{
				break;
			}
			if (affect.contains("location") && affect.contains("modifier"))
			{
				obj->set_affected(idx,
					static_cast<EApply>(affect["location"].get<int>()),
					affect["modifier"].get<int>());
				++idx;
			}
		}
	}

	// Durability (support both object and separate fields)
	if (data.contains("durability") && data["durability"].is_object())
	{
		auto &dur = data["durability"];
		if (dur.contains("current"))
		{
			obj->set_current_durability(dur["current"].get<int>());
		}
		if (dur.contains("maximum"))
		{
			obj->set_maximum_durability(dur["maximum"].get<int>());
		}
	}
	else
	{
		if (data.contains("current_durability"))
		{
			obj->set_current_durability(data["current_durability"].get<int>());
		}
		if (data.contains("maximum_durability"))
		{
			obj->set_maximum_durability(data["maximum_durability"].get<int>());
		}
	}

	// Extra descriptions
	if (data.contains("extra_descriptions") && data["extra_descriptions"].is_array())
	{
		// Clear existing extra descriptions
		obj->ex_descriptions().clear();

		// Заполняем вектор в порядке массива (push_back)
		for (const auto &ed_data : data["extra_descriptions"])
		{
			if (!ed_data.contains("keywords") || !ed_data.contains("description"))
			{
				continue;
			}

			ExtraDescription ed;
			ed.set_keyword(ed_data["keywords"].get<std::string>());
			ed.set_description(ed_data["description"].get<std::string>());
			obj->ex_descriptions().push_back(std::move(ed));
		}
	}

	// Triggers
	if (data.contains("triggers") && data["triggers"].is_array())
	{
		std::list<int> trigger_list;
		for (const auto &trig_vnum : data["triggers"])
		{
			if (trig_vnum.is_number_integer())
			{
				trigger_list.push_back(trig_vnum.get<int>());
			}
		}
		obj->set_proto_script(trigger_list);
	}
}

// ============================================================================
// Room Parsing (stub for now)
// ============================================================================

void ParseRoomUpdate(RoomData* room, const nlohmann::json& data)
{
	if (!room)
	{
		return;
	}

	if (HasString(data, "name"))
	{
		room->set_name(data["name"].get<std::string>());
	}
	if (data.contains("sector_type"))
	{
		room->sector_type = static_cast<ESector>(data["sector_type"].get<int>());
	}
	if (data.contains("capacity") && data["capacity"].is_number_integer())
	{
		room->capacity = std::max(RoomData::kRoomCapacityUnlimited, data["capacity"].get<int>());
	}
	if (data.contains("room_flags") && data["room_flags"].is_array())
	{
		BitsetFlags<ERoomFlag> flags;
		for (size_t i = 0; i < 4 && i < data["room_flags"].size(); ++i)
		{
			flags.set_plane(i, data["room_flags"][i].get<Bitvector>());
		}
		room->write_flags(flags);
	}

	// Description
	if (HasString(data, "description"))
	{
		if (room->temp_description)
		{
			free(room->temp_description);
		}
		room->temp_description = str_dup(data["description"].get<std::string>().c_str());
	}

	// Exits (array format: [{direction: 0, to_room: 101, ...}, ...])
	if (data.contains("exits") && data["exits"].is_array())
	{
		// Clear all existing exits first
		for (int dir = 0; dir < EDirection::kMaxDirNum; ++dir)
		{
			room->dir_option_proto[dir] = nullptr;
		}

		// Rebuild exits from JSON
		for (const auto &exit_json : data["exits"])
		{
			// Parse direction as number (0-5)
			if (!exit_json.contains("direction")) continue;
			int dir = exit_json["direction"].get<int>();
			if (dir < 0 || dir >= EDirection::kMaxDirNum) continue;

			// Create exit
			room->dir_option_proto[dir] = std::make_shared<ExitData>();
			auto &exit = room->dir_option_proto[dir];

			// Update exit fields
			if (exit_json.contains("to_room"))
			{
				int target_vnum = exit_json["to_room"].get<int>();
				RoomRnum target_rnum = GetRoomRnum(target_vnum);
				exit->to_room(target_rnum);
			}
			if (exit_json.contains("general_description"))
			{
				exit->general_description = exit_json["general_description"].get<std::string>();
			}
			if (exit_json.contains("keyword"))
			{
				// set_keywords (not set_keyword): parses "nominative|accusative"
				// and, when no '|' is given, copies the value into BOTH keyword
				// and vkeyword. find_door (FindDoorDir) requires BOTH to be set,
				// so plain set_keyword left vkeyword null and the door became
				// unopenable by name until the next reload (which uses
				// set_keywords). Mirrors the YAML loader.
				exit->set_keywords(exit_json["keyword"].get<std::string>());
			}
			if (exit_json.contains("exit_info"))
			{
				// Single-plane numeric form, mirrors the serializer and the world loaders.
				exit->exit_info.set_plane(0, exit_json["exit_info"].get<Bitvector>());
			}
			if (exit_json.contains("key"))
			{
				exit->key = exit_json["key"].get<int>();
			}
			if (exit_json.contains("lock_complexity"))
			{
				exit->lock_complexity = exit_json["lock_complexity"].get<int>();
			}
		}
	}

	// Triggers (array of trigger vnums)
	if (data.contains("triggers") && data["triggers"].is_array())
	{
		room->proto_script->clear();
		for (const auto &trigger_vnum : data["triggers"])
		{
			if (trigger_vnum.is_number_integer())
			{
				room->proto_script->push_back(trigger_vnum.get<int>());
			}
		}
	}
}

// ============================================================================
// Zone Parsing (stub for now)
// ============================================================================

void ParseZoneUpdate(ZoneData* zone, const nlohmann::json& data)
{
	if (!zone)
	{
		return;
	}

	if (HasString(data, "name"))
	{
		zone->name = data["name"].get<std::string>();
	}
	if (HasString(data, "comment"))
	{
		zone->comment = data["comment"].get<std::string>();
	}
	if (HasString(data, "author"))
	{
		zone->author = data["author"].get<std::string>();
	}
	if (HasString(data, "location"))
	{
		zone->location = data["location"].get<std::string>();
	}
	if (HasString(data, "description"))
	{
		zone->description = data["description"].get<std::string>();
	}
	if (data.contains("level"))
	{
		zone->level = data["level"].get<int>();
	}
	if (data.contains("type"))
	{
		zone->type = data["type"].get<int>();
	}
	if (data.contains("lifespan"))
	{
		zone->lifespan = data["lifespan"].get<int>();
	}
	if (data.contains("reset_mode"))
	{
		zone->reset_mode = data["reset_mode"].get<int>();
	}
	if (data.contains("reset_idle"))
	{
		zone->reset_idle = data["reset_idle"].get<bool>();
	}
	if (data.contains("autobalance"))
	{
		zone->autobalance = data["autobalance"].get<bool>();
	}
	if (data.contains("autobalance_remort_min"))
	{
		zone->autobalance_remort_min = data["autobalance_remort_min"].get<int>();
	}
	if (data.contains("autobalance_remort_max"))
	{
		zone->autobalance_remort_max = data["autobalance_remort_max"].get<int>();
	}
	if (data.contains("autobalance_remort_min") || data.contains("autobalance_remort_max"))
	{
		NormalizeAutobalanceRemorts(*zone);
	}
	if (data.contains("top"))
	{
		zone->top = data["top"].get<int>();
	}
	if (data.contains("under_construction"))
	{
		zone->under_construction = data["under_construction"].get<int>();
	}
	if (data.contains("group"))
	{
		zone->group = data["group"].get<int>();
	}
	if (data.contains("is_town"))
	{
		zone->is_town = data["is_town"].get<bool>();
	}
	if (data.contains("locked"))
	{
		zone->locked = data["locked"].get<bool>();
	}
}

// ============================================================================
// Trigger Parsing
// ============================================================================

void ParseTriggerUpdate(Trigger* trig, const nlohmann::json& data)
{
	if (!trig)
	{
		return;
	}

	// Basic text fields
	if (HasString(data, "name"))
	{
		trig->set_name(data["name"].get<std::string>());
	}
	if (HasString(data, "arglist"))
	{
		trig->arglist = data["arglist"].get<std::string>();
	}

	// Numeric fields
	if (data.contains("narg"))
	{
		trig->narg = data["narg"].get<int>();
	}
	if (data.contains("trigger_type"))
	{
		trig->set_trigger_type(data["trigger_type"].get<long>());
	}
	if (data.contains("attach_type"))
	{
		trig->set_attach_type(data["attach_type"].get<int>());
	}

	// Boolean flags
	if (data.contains("add_flag"))
	{
		trig->add_flag = data["add_flag"].get<bool>();
	}

	// Note: Script handling is done in the handler via temp_d->olc->storage
	// because it requires OLC-specific processing (cmdlist parsing)
}

}  // namespace admin_api::parsers

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
