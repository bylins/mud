#include "lua_manual_dispatcher.h"

#include "administration/privilege.h"
#include "engine/core/char_equip_flags.h"
#include "engine/core/char_handler.h"
#include "engine/core/comm.h"
#include "engine/core/config.h"
#include "engine/core/utils_char_obj.inl"
#include "engine/db/db.h"
#include "engine/db/global_objects.h"
#include "engine/db/obj_save.h"
#include "engine/db/world_characters.h"
#include "engine/db/world_objects.h"
#include "engine/scripting/dg_scripts.h"
#include "engine/scripting/lua/lua_script_engine.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/room_data.h"
#include "gameplay/abilities/feats.h"
#include "gameplay/ai/mob_memory.h"
#include "gameplay/clans/house.h"
#include "gameplay/communication/parcel.h"
#include "gameplay/core/constants.h"
#include "gameplay/core/remort.h"
#include "gameplay/fight/pk.h"
#include "gameplay/handlers/spell_handlers.h"
#include "gameplay/magic/magic.h"
#include "gameplay/magic/magic_internal.h"
#include "gameplay/magic/magic_rooms.h"
#include "gameplay/magic/spell_messages.h"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/magic/spells.h"
#include "gameplay/mechanics/condition.h"
#include "gameplay/mechanics/depot.h"
#include "gameplay/mechanics/dungeons.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/follow.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/identify.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/mechanics/liquid.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/mob_races.h"
#include "gameplay/mechanics/mount.h"
#include "gameplay/mechanics/portal.h"
#include "gameplay/mechanics/saving.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/mechanics/stuff.h"
#include "gameplay/mechanics/summon.h"
#include "gameplay/mechanics/weather.h"
#include "gameplay/skills/animal_master.h"
#include "engine/core/target_resolver.h"
#include "engine/ui/cmd/do_flee.h"
#include "engine/ui/cmd_god/do_stat.h"
#include "utils/grammar/gender.h"
#include "utils/logger.h"
#include "utils/random.h"
#include "utils/utils.h"
#include "utils/utils_parse.h"

#include <unordered_map>

#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

extern const char *what_sky_type[];   // defined in magic_utils.cpp (shared with dg scripts)

// Necromancy mob-construction helper (defined in magic.cpp; used to be file-static there,
// un-static'd so the Lua bridge can drive AnimateDead/Resurrection's post-spawn naming). The
// tier-selection formula, pfail roll, damnodice search and feat/wis-conditioned bonuses all live
// in Lua now (SpellAnimateDead.lua / SpellResurrection.lua) -- RenameAsUndead itself is left as
// pure grammar/flag plumbing, not a tunable formula, so it stays a shared atomic primitive.
void RenameAsUndead(CharData *mob);
void SpillCorpseContents(CharData *ch, ObjData *obj);

namespace {

struct LuaManualRuntime {
	ActionContext *context{nullptr};
	// ReadMobile() places the mob into character_list and assigns a real uid immediately, so
	// this is not a workaround for a missing identity -- it is a scratch handle that lets Lua
	// refer to the same freshly-created mob across several primitive calls (protection/charmice
	// checks, finalize) during a single necromancy cast without having to look the uid back up
	// through the caster's surrounding context each time.
	std::unordered_map<std::uint64_t, CharData *> pending_mobs;
	std::uint64_t next_pending_handle{1};
};

CharData *FindRuntimeCharacter(long uid) {
	CharData *result = nullptr;
	character_list.foreach([uid, &result](const CharData::shared_ptr &character) {
		if (!result && character && character->get_uid() == uid && !character->purged()) {
			result = character.get();
		}
	});
	return result;
}

ObjData *FindRuntimeObject(std::uint64_t id) {
	if (id == 0) return nullptr;
	const auto object = world_objects.find_by_id(static_cast<object_id_t>(id));
	return object && !object->get_extracted_list() ? object.get() : nullptr;
}

CharData *FindPendingMob(const std::shared_ptr<LuaManualRuntime> &runtime, std::uint64_t handle) {
	if (handle == 0) return nullptr;
	const auto it = runtime->pending_mobs.find(handle);
	return it != runtime->pending_mobs.end() ? it->second : nullptr;
}

std::optional<ESpellMsg> ParseSpellMessageKey(std::string_view key) {
	try {
		return ITEM_BY_NAME<ESpellMsg>(std::string(key));
	} catch (const std::out_of_range &) {
		return std::nullopt;
	}
}

std::optional<ESpell> ParseSpellIdArgument(std::string_view name) {
	try {
		return ITEM_BY_NAME<ESpell>(std::string(name));
	} catch (const std::out_of_range &) {
		return std::nullopt;
	}
}

// issue.spellhandlers (stage 9): static_cast<int>(double) is undefined behavior when the source
// isn't finite or doesn't fit in an int (NaN, +-inf, math.huge, or an out-of-range magnitude from
// Lua). setMobStat and friends take an arbitrary Lua number, so this must be checked -- an invalid
// value becomes a Lua runtime error (nullopt -> luaL_error at the binding), never UB.
std::optional<int> SafeDoubleToInt(double value) {
	if (!std::isfinite(value)) return std::nullopt;
	if (value < static_cast<double>(std::numeric_limits<int>::min())
			|| value > static_cast<double>(std::numeric_limits<int>::max())) {
		return std::nullopt;
	}
	return static_cast<int>(value);
}

bool EndsWith(std::string_view value, std::string_view suffix) {
	return value.size() >= suffix.size()
			&& value.substr(value.size() - suffix.size()) == suffix;
}

bool IsUsableSpellMessage(const std::string &message) {
	return !message.empty() && message != "ERROR: message not found";
}

class LuaStageTargetGuard {
 public:
	LuaStageTargetGuard(ActionContext &context, CharData *target)
		: context_(context), previous_target_(context.cvict), stage_target_(target), previous_dead_(context.is_vict_dead) {
		context_.cvict = target;
	}

	~LuaStageTargetGuard() {
		context_.cvict = previous_target_;
		if (previous_target_ != stage_target_) {
			context_.is_vict_dead = previous_dead_;
		}
	}

 private:
	ActionContext &context_;
	CharData *previous_target_;
	CharData *stage_target_;
	bool previous_dead_;
};

lua_scripting::ELuaSpellStageResult ToLuaStageResult(EStageResult result) {
	switch (result) {
		case EStageResult::kBreak: return lua_scripting::ELuaSpellStageResult::kBreak;
		case EStageResult::kContinue: return lua_scripting::ELuaSpellStageResult::kContinue;
		case EStageResult::kFail: return lua_scripting::ELuaSpellStageResult::kFail;
		case EStageResult::kSuccess: return lua_scripting::ELuaSpellStageResult::kSuccess;
	}
	return lua_scripting::ELuaSpellStageResult::kFail;
}

std::shared_ptr<lua_scripting::LuaSpellOperations> BuildLuaSpellOperations(
		const std::shared_ptr<LuaManualRuntime> &runtime) {
	auto operations = std::make_shared<lua_scripting::LuaSpellOperations>();
	operations->is_active = [runtime] { return runtime->context != nullptr; };
	operations->send_spell_message = [runtime](std::string_view key, long recipient_uid) {
		if (!runtime->context) return false;
		auto *recipient = FindRuntimeCharacter(recipient_uid);
		const auto message_key = ParseSpellMessageKey(key);
		if (!recipient || !message_key) return false;
		const auto &message = MUD::SpellMessages().GetMessage(runtime->context->spell_id(), *message_key);
		if (!IsUsableSpellMessage(message)) return false;
		SendMsgToChar(message + "\r\n", recipient);
		return true;
	};
	operations->spell_act = [runtime](std::string_view key, long actor_uid, long target_uid,
			std::uint64_t object_id, bool hide_invisible, bool arena_listen, std::string_view recipient_override) {
		if (!runtime->context) return false;
		auto *actor = FindRuntimeCharacter(actor_uid);
		auto *target = FindRuntimeCharacter(target_uid);
		auto *object = FindRuntimeObject(object_id);
		const auto message_key = ParseSpellMessageKey(key);
		if (!actor || !message_key) return false;
		int recipient = 0;
		if (recipient_override == "toRoom") recipient = kToRoom | (arena_listen ? kToArenaListen : 0);
		else if (recipient_override == "toVict") recipient = kToVict;
		else if (recipient_override == "toChar") recipient = kToChar;
		else if (!recipient_override.empty()) return false;
		else if (EndsWith(key, "ToRoom")) recipient = kToRoom | (arena_listen ? kToArenaListen : 0);
		else if (EndsWith(key, "ToVict")) recipient = kToVict;
		else if (EndsWith(key, "ToChar")) recipient = kToChar;
		else return false;
		if (recipient == kToVict && !target) return false;
		const auto &message = MUD::SpellMessages().GetMessage(runtime->context->spell_id(), *message_key);
		if (!IsUsableSpellMessage(message)) return false;
		act(message, hide_invisible, actor, object, target, recipient);
		return true;
	};
	operations->run_stage = [runtime](lua_scripting::ELuaSpellStage stage, long target_uid)
			-> std::optional<lua_scripting::ELuaSpellStageResult> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		LuaStageTargetGuard target_guard(*runtime->context, target);
		EStageResult result = EStageResult::kFail;
		switch (stage) {
			case lua_scripting::ELuaSpellStage::kDamage: result = CastDamage(*runtime->context); break;
			case lua_scripting::ELuaSpellStage::kAffects: result = CastAffect(*runtime->context); break;
			case lua_scripting::ELuaSpellStage::kUnaffects: result = CastUnaffects(*runtime->context); break;
			case lua_scripting::ELuaSpellStage::kPoints: result = CastToPoints(*runtime->context); break;
		}
		return ToLuaStageResult(result);
	};
	operations->saving = [runtime](long target_uid, std::string_view saving_name, int modifier)
			-> std::optional<bool> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		try {
			return CalcGeneralSaving(runtime->context->caster(), target,
					ITEM_BY_NAME<ESaving>(std::string(saving_name)), modifier) != 0;
		} catch (const std::out_of_range &) {
			return std::nullopt;
		}
	};
	operations->pk_action_type = [runtime](long target_uid) -> std::optional<int> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		switch (pk_action_type(runtime->context->caster(), target)) {
			case PK_ACTION_NO: return 0;
			case PK_ACTION_FIGHT: return 1;
			case PK_ACTION_REVENGE: return 2;
			case PK_ACTION_KILL: return 3;
		}
		return std::nullopt;
	};
	operations->pk_agro_action = [runtime](long target_uid) -> std::optional<bool> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		return ::pk_agro_action(runtime->context->caster(), target);
	};
	operations->anti_saving_modifier = [runtime](long target_uid) -> std::optional<int> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *caster = runtime->context->caster();
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		int modifier = 0;
		if (caster != target) {
			modifier = CalcAntiSavings(caster);
			modifier += CalcClassAntiSavingsMod(caster, runtime->context->spell_id());
		}
		if (!caster->IsNpc() && GetRealLevel(caster) > 10) {
			modifier += GetRealLevel(caster) - 10;
		}
		if (caster->IsFlagged(EPrf::kAwake)) {
			modifier -= 50;
		}
		return modifier;
	};
	operations->fear_immune = [runtime](long target_uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		return target->IsFlagged(EMobFlag::kNoFear);
	};
	operations->flee = [runtime](long target_uid) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return false;
		GoFlee(target);
		return true;
	};
	operations->forget_spells = [runtime](long target_uid) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return false;
		for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
			GET_SPELL_MEM(target, spell_id) = 0;
		}
		target->caster_level = 0;
		return true;
	};
	operations->identify_object = [runtime](std::uint64_t object_id, int power) {
		if (!runtime->context || !runtime->context->caster() || power < 0) return false;
		auto *object = FindRuntimeObject(object_id);
		if (!object) return false;
		MortShowObjValues(object, runtime->context->caster(), power);
		return true;
	};
	operations->identify_character = [runtime](long target_uid, int power) {
		if (!runtime->context || !runtime->context->caster() || power < 0) return false;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return false;
		MortShowCharValues(target, runtime->context->caster(), power);
		return true;
	};
	operations->tester_identify_character = [runtime](long target_uid) -> std::optional<bool> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *caster = runtime->context->caster();
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		const bool allowed = caster->in_room != kNowhere
				&& GET_GOD_FLAG(caster, EGf::kAllowTesterMode)
				&& world[caster->in_room]->vnum / 100 >= dungeons::kZoneStartDungeons;
		if (allowed) {
			do_stat_character(caster, target);
		}
		return allowed;
	};
	operations->enter_room_allowed = [runtime](long actor_uid, int room_vnum) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *actor = FindRuntimeCharacter(actor_uid);
		if (!actor) return std::nullopt;
		const RoomRnum room = GetRoomRnum(static_cast<RoomVnum>(room_vnum));
		if (room == kNowhere) return std::nullopt;
		return enter_wtrigger(world[room], actor, -1) != 0;
	};
	operations->move_character = [runtime](long target_uid, int room_vnum) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		const RoomRnum room = GetRoomRnum(static_cast<RoomVnum>(room_vnum));
		if (room == kNowhere) return std::nullopt;
		RemoveCharFromRoom(target);
		PlaceCharToRoom(target, room);
		mount::Dismount(target);
		return true;
	};
	operations->look_at_room = [runtime](long target_uid) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return false;
		sight::look_at_room(target, 0);
		return true;
	};
	operations->run_greet_triggers = [runtime](long target_uid) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return false;
		greet_mtrigger(target, -1);
		greet_otrigger(target, -1);
		return true;
	};
	operations->random_zone_room = [runtime](long target_uid, int room_vnum) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		const RoomRnum zone_room = GetRoomRnum(static_cast<RoomVnum>(room_vnum));
		if (zone_room == kNowhere) return std::nullopt;
		const RoomRnum found = target_resolver::GetRandomTeleportTargetInZone(target, zone_room);
		if (found == kNowhere) return std::nullopt;
		return static_cast<int>(world[found]->vnum);
	};
	operations->close_rent_room = [runtime](int room_vnum) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		const RoomRnum room = GetRoomRnum(static_cast<RoomVnum>(room_vnum));
		if (room == kNowhere) return std::nullopt;
		const RoomRnum result = Clan::CloseRent(room);
		if (result == kNowhere) return std::nullopt;
		return static_cast<int>(world[result]->vnum);
	};
	operations->recall_load_room = [runtime](long target_uid) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		RoomRnum to_room = GetRoomRnum(GET_LOADROOM(target));
		if (to_room == kNowhere) {
			to_room = GetRoomRnum(calc_loadroom(target));
		}
		if (to_room == kNowhere) return std::nullopt;
		return static_cast<int>(world[to_room]->vnum);
	};
	operations->relocate_target_room = [runtime](long target_uid) -> std::optional<int> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *caster = runtime->context->caster();
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return std::nullopt;
		const RoomRnum to_room = target->in_room;
		if (to_room == kNowhere) return std::nullopt;
		RoomRnum fnd_room;
		if (!Clan::MayEnter(caster, to_room, kHousePortal)) {
			fnd_room = Clan::CloseRent(to_room);
		} else {
			fnd_room = to_room;
		}
		if (fnd_room != to_room && !privilege::IsGod(caster)) return std::nullopt;
		if (!privilege::IsGod(caster) &&
				(SECT(fnd_room) == ESector::kSecret ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kDeathTrap) ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kSlowDeathTrap) ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kTunnel) ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kNoRelocateIn) ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kIceTrap) ||
					(ROOM_FLAGGED(fnd_room, ERoomFlag::kGodsRoom) && !privilege::IsImmortal(caster)))) {
			return std::nullopt;
		}
		return static_cast<int>(world[fnd_room]->vnum);
	};
	operations->same_group = [runtime](long a_uid, long b_uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *a = FindRuntimeCharacter(a_uid);
		auto *b = FindRuntimeCharacter(b_uid);
		if (!a || !b) return std::nullopt;
		return group::same_group(a, b);
	};
	operations->recall_enemy_agro_allowed = [runtime](long victim_uid) -> std::optional<bool> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *caster = runtime->context->caster();
		auto *victim = FindRuntimeCharacter(victim_uid);
		if (!victim) return std::nullopt;
		if (victim == caster) return true;
		auto *enemy = victim->GetEnemy();
		if (!enemy) return true;
		return ::pk_agro_action(caster, enemy);
	};
	operations->set_battle_lag = [runtime](long target_uid, int pulses) {
		if (!runtime->context || pulses < 0) return false;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target) return false;
		SetBattleLag(target, static_cast<unsigned>(pulses));
		return true;
	};
	operations->is_autonomous_npc = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		if (!target->IsNpc()) return false;
		if (target->has_master() && !target->get_master()->IsNpc()) return false;
		return true;
	};
	operations->is_at_least_immortal_level = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return GetRealLevel(target) >= kLvlImmortal;
	};
	operations->roll = [](int from, int to) {
		return number(from, to);
	};
	operations->current_month = [] {
		return static_cast<int>(time_info.month) + 1;
	};
	operations->current_temperature = [] {
		return weather_info.temperature;
	};
	operations->resolve_sky_argument = [runtime](std::string_view argument) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		if (!argument.empty()) {
			const int idx = search_block(std::string(argument), what_sky_type, false);
			if (idx < 0) return std::nullopt;
			what_sky = idx >> 1;
		}
		if (what_sky > kSkyLightning) {
			what_sky = kSkyLightning;
		}
		return what_sky;
	};
	operations->roll_precipitation = [](std::string_view flag_name, int chance1, int chance2, int chance3) {
		int base_flag = 0;
		if (flag_name == "kWeatherLightrain") base_flag = kWeatherLightrain;
		else if (flag_name == "kWeatherLightsnow") base_flag = kWeatherLightsnow;
		else return 0;
		int result = 0;
		SetPrecipitations(&result, base_flag, chance1, chance2, chance3);
		return result;
	};
	operations->apply_zone_weather = [runtime](
			int sky_type, int weather_type, int duration, std::string_view message) {
		if (!runtime->context || !runtime->context->caster()) return false;
		auto *caster = runtime->context->caster();
		if (caster->in_room == kNowhere) return false;
		const auto zone = world[caster->in_room]->zone_rn;
		const std::string text(message);
		for (int i = kFirstRoom; i <= top_of_world; i++) {
			if (world[i]->zone_rn == zone && SECT(i) != ESector::kInside && SECT(i) != ESector::kCity) {
				world[i]->weather.sky = sky_type;
				world[i]->weather.weather_type = weather_type;
				world[i]->weather.duration = duration;
				if (world[i]->first_character() && !text.empty()) {
					act(text, false, world[i]->first_character(), nullptr, nullptr, kToRoom | kToArenaListen);
					act(text, false, world[i]->first_character(), nullptr, nullptr, kToChar);
				}
			}
		}
		return true;
	};
	operations->cast_self_spell = [runtime](std::string_view spell_name, int level) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *caster = runtime->context->caster();
		if (!caster) return std::nullopt;
		const auto spell_id = ParseSpellIdArgument(spell_name);
		if (!spell_id) return std::nullopt;
		// issue.spellhandlers (stage 10): runtime->context->casting is the CURRENT manual handler's
		// own cast chain (seeded with its own spell_id by BuildActionContext, exactly like
		// CastSideSpell's ctx.casting). Checking it here -- and passing it down as ancestor_casting --
		// makes a Lua-driven nested cast subject to the same loop guard as an ordinary <side_spell>:
		// A calling itself is refused immediately (its own id is already in its own chain), and
		// A -> B -> A is refused when B (having inherited A's chain) tries to re-enter A.
		if (runtime->context->casting.count(*spell_id) > 0) {
			err_log("Lua manual handler: nested cast loop -- %s already in chain; aborted.",
					std::string(spell_name).c_str());
			return false;
		}
		cast_argument[0] = '\0';   // programmatic cast: the nested handler must not parse a stale argument
		return CallMagic(caster, nullptr, nullptr, nullptr, *spell_id, level, -1.0f,
				std::numeric_limits<double>::quiet_NaN(), -1, -1, std::string_view{},
				runtime->context->casting) != ECastResult::kNotCast;
	};
	operations->cast_area_in_room = [runtime](std::string_view spell_name, int level) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *caster = runtime->context->caster();
		if (!caster) return std::nullopt;
		const auto spell_id = ParseSpellIdArgument(spell_name);
		if (!spell_id) return std::nullopt;
		if (runtime->context->casting.count(*spell_id) > 0) {
			err_log("Lua manual handler: nested cast loop -- %s already in chain; aborted.",
					std::string(spell_name).c_str());
			return false;
		}
		return CastAreaInRoom(caster, *spell_id, level, runtime->context->casting) != ECastResult::kNotCast;
	};
	operations->send_room_affect_message = [runtime](
			std::string_view spell_name, std::string_view key) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *caster = runtime->context->caster();
		if (!caster) return std::nullopt;
		const auto spell_id = ParseSpellIdArgument(spell_name);
		const auto message_key = ParseSpellMessageKey(key);
		if (!spell_id || !message_key) return std::nullopt;
		const auto &message = MUD::SpellMessages().GetMessage(*spell_id, *message_key);
		if (!IsUsableSpellMessage(message)) return false;
		act(message, false, caster, nullptr, nullptr, kToRoom | kToChar | kToArenaListen);
		return true;
	};
	operations->set_sky = [](int value) {
		what_sky = value;
		if (what_sky > kSkyLightning) {
			what_sky = kSkyLightning;
		}
		if (what_sky < kSkyCloudless) {
			what_sky = kSkyCloudless;
		}
		return true;
	};
	operations->is_summonable = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return target->IsFlagged(EPrf::KSummonable);
	};
	operations->is_godscursed = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return static_cast<bool>(GET_GOD_FLAG(target, EGf::kGodscurse));
	};
	operations->is_charmice = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return IsCharmice(target);
	};
	operations->remort = [runtime](long uid) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return remort::GetRealRemort(target);
	};
	operations->portal_target_room = [runtime](long uid) -> std::optional<int> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *caster = runtime->context->caster();
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		const RoomRnum fnd_room = target->in_room;
		if (fnd_room == kNowhere) return std::nullopt;
		if (!privilege::IsGod(caster) &&
				(SECT(fnd_room) == ESector::kSecret ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kDeathTrap) ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kSlowDeathTrap) ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kIceTrap) ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kTunnel) ||
					ROOM_FLAGGED(fnd_room, ERoomFlag::kGodsRoom))) {
			return std::nullopt;
		}
		return static_cast<int>(world[fnd_room]->vnum);
	};
	operations->pk_action_type_summon = [runtime](long uid) -> std::optional<std::string> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		switch (::pk_action_type_summon(runtime->context->caster(), target)) {
			case PK_ACTION_NO: return std::string("none");
			case PK_ACTION_FIGHT: return std::string("fight");
			case PK_ACTION_REVENGE: return std::string("revenge");
			case PK_ACTION_KILL: return std::string("kill");
		}
		return std::string("none");
	};
	operations->increment_pk_revenge = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return ::pk_increment_revenge(runtime->context->caster(), target) != 0;
	};
	operations->is_arena_master_here = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *caster = FindRuntimeCharacter(uid);
		if (!caster || caster->in_room == kNowhere) return std::nullopt;
		return privilege::CheckFlag(caster, privilege::kArenaMaster)
				&& ROOM_FLAGGED(caster->in_room, ERoomFlag::kArena);
	};
	operations->open_portal = [runtime](long uid, bool pk_portal) -> std::optional<bool> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *caster = runtime->context->caster();
		auto *target = FindRuntimeCharacter(uid);
		if (!target || caster->in_room == kNowhere || target->in_room == kNowhere) return std::nullopt;
		const RoomRnum fnd_room = target->in_room;
		const long pk_unique = pk_portal ? caster->get_uid() : 0;
		if (room_spells::RoomHasPortal(world[caster->in_room])) {
			bool remove = false;
			for (const auto &aff : world[caster->in_room]->affected) {
				if (room_spells::IsPortalAffect(aff->affect_type)) {
					if (aff->caster_id == caster->get_uid() && aff->modifier == fnd_room) {
						remove = true;
						break;
					}
				}
			}
			if (remove) {
				RemovePortalGate(caster->in_room);
			}
		}
		AddPortalTimer(caster, world[fnd_room], caster->in_room, 29, pk_unique);
		const auto &dest_pentagram = MUD::SpellMessages().GetMessage(
				runtime->context->spell_id(), pk_portal ? ESpellMsg::kCustomMsgTwo : ESpellMsg::kCustomMsgOne);
		act(dest_pentagram, false, world[fnd_room]->first_character(), nullptr, nullptr, kToChar);
		act(dest_pentagram, false, world[fnd_room]->first_character(), nullptr, nullptr, kToRoom);
		CheckAutoNosummon(target);
		if (privilege::CheckFlag(caster, privilege::kArenaMaster) && ROOM_FLAGGED(caster->in_room, ERoomFlag::kArena)) {
			return true;
		}
		AddPortalTimer(caster, world[caster->in_room], fnd_room, 29, pk_unique);
		const auto &caster_pentagram = MUD::SpellMessages().GetMessage(
				runtime->context->spell_id(), pk_portal ? ESpellMsg::kCustomMsgTwo : ESpellMsg::kCustomMsgOne);
		act(caster_pentagram, false, world[caster->in_room]->first_character(), nullptr, nullptr, kToChar);
		act(caster_pentagram, false, world[caster->in_room]->first_character(), nullptr, nullptr, kToRoom);
		return true;
	};
	operations->send_raw_text = [runtime](std::string_view text, long recipient_uid) {
		if (!runtime->context || text.empty()) return false;
		auto *recipient = FindRuntimeCharacter(recipient_uid);
		if (!recipient) return false;
		SendMsgToChar(std::string(text), recipient);
		return true;
	};
	operations->has_descriptor = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return target->desc != nullptr;
	};
	operations->master_uid = [runtime](long uid) -> std::optional<long> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target || !target->has_master()) return std::nullopt;
		return target->get_master()->get_uid();
	};
	operations->is_no_rentable = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return NORENTABLE(target) != 0;
	};
	operations->has_enemy = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return target->GetEnemy() != nullptr;
	};
	operations->get_wait = [runtime](long uid) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return target->get_wait();
	};
	operations->summon_rooms_check = [runtime](long caster_uid, long target_uid) -> std::optional<std::string> {
		if (!runtime->context) return std::nullopt;
		auto *caster = FindRuntimeCharacter(caster_uid);
		auto *target = FindRuntimeCharacter(target_uid);
		if (!caster || !target) return std::nullopt;
		const RoomRnum ch_room = caster->in_room;
		const RoomRnum vic_room = target->in_room;
		if (ch_room == kNowhere || vic_room == kNowhere) return std::nullopt;
		const bool grouped = group::same_group(caster, target);
		if (ROOM_FLAGGED(ch_room, ERoomFlag::kNoSummonOut)
				|| ROOM_FLAGGED(ch_room, ERoomFlag::kDeathTrap)
				|| ROOM_FLAGGED(ch_room, ERoomFlag::kSlowDeathTrap)
				|| ROOM_FLAGGED(ch_room, ERoomFlag::kTunnel)
				|| ROOM_FLAGGED(ch_room, ERoomFlag::kNoBattle)
				|| ROOM_FLAGGED(ch_room, ERoomFlag::kGodsRoom)
				|| SECT(ch_room) == ESector::kSecret
				|| (!grouped && (ROOM_FLAGGED(ch_room, ERoomFlag::kPeaceful) || ROOM_FLAGGED(ch_room, ERoomFlag::kArena)))) {
			return std::string("blocked");
		}
		if (!Clan::MayEnter(target, ch_room, kHousePortal) && !target->has_master() && target->get_master() != caster) {
			return std::string("blocked");
		}
		if (!caster->IsNpc()) {
			if (ROOM_FLAGGED(vic_room, ERoomFlag::kNoSummonOut)
					|| ROOM_FLAGGED(vic_room, ERoomFlag::kGodsRoom)
					|| !Clan::MayEnter(caster, vic_room, kHousePortal)
					|| AFF_FLAGGED(target, EAffect::kNoTeleport)
					|| (!grouped && (ROOM_FLAGGED(vic_room, ERoomFlag::kTunnel) || ROOM_FLAGGED(vic_room, ERoomFlag::kArena)))) {
				return std::string("blocked");
			}
		} else {
			if (ROOM_FLAGGED(vic_room, ERoomFlag::kNoSummonOut) || AFF_FLAGGED(target, EAffect::kNoTeleport)) {
				return std::string("notice");
			}
		}
		return std::string("ok");
	};
	operations->prepare_summon_arrival = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		CheckAutoNosummon(target);
		target->SetPosition(EPosition::kStand);
		return true;
	};
	operations->finish_summon_arrival = [runtime](long uid, int old_room_vnum) -> std::optional<bool> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *caster = runtime->context->caster();
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		mount::Dismount(target);
		sight::look_at_room(target, 0);
		const RoomRnum vic_room = GetRoomRnum(static_cast<RoomVnum>(old_room_vnum));
		const RoomRnum ch_room = target->in_room;
		if (vic_room != kNowhere) {
			for (auto *k : target->followers) {
				if (k->in_room == vic_room && AFF_FLAGGED(k, EAffect::kCharmed) && !k->GetEnemy()) {
					act(MUD::SpellMessages().GetMessage(runtime->context->spell_id(), ESpellMsg::kCastDisappearToRoom),
							true, k, nullptr, nullptr, kToRoom | kToArenaListen);
					RemoveCharFromRoom(k);
					PlaceCharToRoom(k, ch_room);
					act(MUD::SpellMessages().GetMessage(runtime->context->spell_id(), ESpellMsg::kCustomMsgThree),
							true, k, nullptr, nullptr, kToRoom | kToArenaListen);
					act(MUD::SpellMessages().GetMessage(runtime->context->spell_id(), ESpellMsg::kCustomMsgTwo),
							false, caster, nullptr, k, kToVict);
				}
			}
		}
		return true;
	};
	operations->has_valid_room = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return target->in_room != kNowhere;
	};
	// The roll happens inside this primitive, before any other check, matching the C++
	// fallback's find_if_and_dec_number iteration order (spell_locate_object.cpp:43) exactly --
	// including its early stop once `budget` matches have been found. `chance` and `budget` are
	// computed in Lua from the caster's stats (the formula stays in Lua); only the walk over
	// world_objects -- which only C++ can do in the fallback's exact order/short-circuit shape --
	// lives here. This keeps a controlled/seeded RNG in parity with the fallback.
	operations->locate_object_candidates = [runtime](std::string_view name, int chance, int budget)
			-> std::optional<lua_scripting::LuaLocateObjectResult> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *ch = runtime->context->caster();
		const std::string name_str(name);
		const bool is_god = privilege::IsGod(ch);
		lua_scripting::LuaLocateObjectResult out;
		int found = 0;
		for (const auto &obj_ptr : world_objects) {
			if (found >= budget) break;
			auto *i = obj_ptr.get();
			if (!i) continue;
			const bool is_corpse = IS_CORPSE(i);
			bool bloody_corpse = false;
			if (!is_god) {
				if (number(1, 100) > chance) continue;
				if (is_corpse) {
					bloody_corpse = bloody::CatchBloodyCorpse(i);
					if (!bloody_corpse) continue;
				}
			}
			if (i->has_flag(EObjFlag::kNolocate) && i->get_carried_by() != ch) continue;
			if (SECT(i->get_in_room()) == ESector::kSecret) continue;
			if (i->get_carried_by()) {
				auto *carried_by = i->get_carried_by();
				if (!character_list.get_character_by_address(carried_by)) continue;
				if (!ValidRnum(carried_by->in_room)) continue;
				if (SECT(carried_by->in_room) == ESector::kSecret || privilege::IsImmortal(carried_by)) continue;
			}
			if (!isname(name_str, i->get_aliases())) continue;

			std::string message;
			if (i->get_carried_by()) {
				auto *carried_by = i->get_carried_by();
				const bool same_zone = world[ch->in_room]->zone_rn == world[carried_by->in_room]->zone_rn;
				if (!carried_by->IsNpc() || same_zone || bloody_corpse) {
					sprintf(buf, "%s наход%sся у %s в инвентаре.\r\n", i->get_short_description().c_str(),
							grammar::ObjPluralVerbEnding(i->get_sex()), sight::PersonName(carried_by, ch, 1));
					message = buf;
				} else {
					continue;
				}
			} else if (i->get_in_room() != kNowhere && i->get_in_room()) {
				const auto room = i->get_in_room();
				const bool same_zone = world[ch->in_room]->zone_rn == world[room]->zone_rn;
				if (same_zone) {
					sprintf(buf, "%s наход%sся в комнате '%s'\r\n", i->get_short_description().c_str(),
							grammar::ObjPluralVerbEnding(i->get_sex()), world[room]->name);
					message = buf;
				} else {
					continue;
				}
			} else if (i->get_in_obj()) {
				if (Clan::is_clan_chest(i->get_in_obj())) {
					continue;
				}
				if (!is_god) {
					if (i->get_in_obj()->get_carried_by()) {
						if (i->get_in_obj()->get_carried_by()->IsNpc() && i->has_flag(EObjFlag::kNolocate)) {
							continue;
						}
					}
					if (i->get_in_obj()->get_in_room() != kNowhere && i->get_in_obj()->get_in_room()) {
						if (i->has_flag(EObjFlag::kNolocate) && !bloody_corpse) {
							continue;
						}
					}
					if (i->get_in_obj()->get_worn_by()) {
						auto *worn_by = i->get_in_obj()->get_worn_by();
						if (worn_by->IsNpc() && i->has_flag(EObjFlag::kNolocate) && !bloody_corpse) {
							continue;
						}
					}
				}
				sprintf(buf, "%s наход%sся в %s.\r\n", i->get_short_description().c_str(),
						grammar::ObjPluralVerbEnding(i->get_sex()),
						i->get_in_obj()->get_PName(grammar::ECase::kPre).c_str());
				message = buf;
			} else if (i->get_worn_by()) {
				auto *worn_by = i->get_worn_by();
				const bool same_zone = world[ch->in_room]->zone_rn == world[worn_by->in_room]->zone_rn;
				if (!worn_by->IsNpc() || same_zone || bloody_corpse) {
					sprintf(buf, "%s надет%s на %s.\r\n", i->get_short_description().c_str(),
							grammar::ObjSexEnding(i->get_sex(), 6), sight::PersonName(worn_by, ch, 3));
					message = buf;
				} else {
					continue;
				}
			} else {
				std::string locate_msg = Depot::PrintSpellLocateObject(ch, i);
				if (!locate_msg.empty()) {
					message = locate_msg;
				} else {
					locate_msg = Parcel::PrintSpellLocateObject(ch, i);
					if (!locate_msg.empty()) {
						message = locate_msg;
					} else {
						sprintf(buf, "Местоположение %s неопределимо.\r\n", OBJN(i, ch, grammar::ECase::kGen));
						message = buf;
					}
				}
			}
			out.candidates.push_back({message, is_corpse, bloody_corpse});
			++found;
		}
		// Legacy quirk (world_objects.cpp:279, find_if_and_dec_number): the decrement loop's
		// `number > 1` guard means the caller's count bottoms out at 1, not 0, once the walk
		// finds exactly `budget` matches -- so spell_locate_object.cpp:172 (`if (j > 0)`) still
		// probes the clan chests once more even after the world quota is fully spent. Only when
		// the walk runs out of matches before reaching budget does the leftover equal the plain
		// `budget - found`. Replicated here (rather than a flat `budget - found`) so a
		// controlled/seeded RNG stays in parity with the fallback in this branch too.
		out.remaining_budget = (found < budget) ? (budget - found) : (budget > 0 ? 1 : 0);
		return out;
	};
	// Same budget/order-parity approach as locate_object_candidates above: the fallback's
	// clan-chest walk (house.cpp, Clan::print_spell_locate_object) rolls the identical chance
	// formula per-item, before the name/kNolocate filters, and shares the caster's leftover
	// find-budget with the world-object walk. `chance` is passed in from Lua rather than
	// recomputed here so the formula itself still lives in exactly one place (Lua), matching
	// the plan's note that the C++ fallback duplicates this formula across three call sites.
	operations->locate_clan_chest_candidates = [runtime](std::string_view name, int chance, int budget)
			-> std::optional<lua_scripting::LuaLocateChestResult> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *ch = runtime->context->caster();
		const std::string name_str(name);
		const bool is_god = privilege::IsGod(ch);
		const bool grgod = privilege::IsGrGod(ch);
		lua_scripting::LuaLocateChestResult out;
		out.remaining_budget = budget;
		for (const auto &clan : Clan::ClanList) {
			if (out.remaining_budget <= 0) break;
			const RoomRnum chest_room_rnum = GetRoomRnum(static_cast<RoomVnum>(clan->get_chest_room()));
			if (chest_room_rnum == kNowhere) continue;
			for (auto *chest : world[chest_room_rnum]->contents) {
				if (!Clan::is_clan_chest(chest)) continue;
				for (auto *temp = chest->get_contains(); temp; temp = temp->get_next_content()) {
					if (out.remaining_budget <= 0) break;
					if (!is_god) {
						if (number(1, 100) > chance) continue;
						if (temp->has_flag(EObjFlag::kNolocate)) continue;
					}
					if (!isname(name_str, temp->get_aliases())) continue;
					sprintf(buf, "%s наход%sся в хранилище дружины '%s'.",
							temp->get_short_description().c_str(),
							grammar::ObjPluralVerbEnding(temp->get_sex()), clan->GetAbbrev());
					if (grgod) {
						sprintf(buf2, " Vnum предмета: %d", GET_OBJ_VNUM(temp));
						strcat(buf, buf2);
					}
					strcat(buf, "\r\n");
					out.candidates.emplace_back(buf);
					--out.remaining_budget;
				}
				break;
			}
		}
		return out;
	};
	operations->is_corpse = [runtime](std::uint64_t object_id) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *object = FindRuntimeObject(object_id);
		if (!object) return std::nullopt;
		return IS_CORPSE(object);
	};
	operations->corpse_mob_vnum = [runtime](std::uint64_t object_id) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		auto *object = FindRuntimeObject(object_id);
		if (!object) return std::nullopt;
		return GET_OBJ_VAL(object, 2);
	};
	operations->mob_prototype_stats = [runtime](int vnum) -> std::optional<lua_scripting::LuaMobPrototypeStats> {
		if (!runtime->context) return std::nullopt;
		const auto rnum = GetMobRnum(vnum);
		if (rnum < 0) return std::nullopt;
		CharData *proto = mob_proto + rnum;
		return lua_scripting::LuaMobPrototypeStats{GetRealLevel(proto), proto->get_con()};
	};
	operations->cast_success = [runtime](long uid) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return GET_CAST_SUCCESS(target);
	};
	operations->has_feat = [runtime](long uid, std::string_view name) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		try {
			return CanUseFeat(target, ITEM_BY_NAME<EFeat>(std::string(name)));
		} catch (const std::out_of_range &) {
			return std::nullopt;
		}
	};
	operations->create_necro_mob = [runtime](int vnum) -> std::optional<std::uint64_t> {
		if (!runtime->context) return std::nullopt;
		CharData *mob = ReadMobile(-vnum, kVirtual);
		if (!mob) return std::nullopt;
		const auto handle = runtime->next_pending_handle++;
		runtime->pending_mobs[handle] = mob;
		return handle;
	};
	operations->extract_corpse_object = [runtime](std::uint64_t object_id) {
		if (!runtime->context) return false;
		auto *object = FindRuntimeObject(object_id);
		if (!object) return false;
		ExtractObjFromWorld(object);
		return true;
	};
	operations->rename_as_undead = [runtime](std::uint64_t handle) {
		if (!runtime->context) return false;
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return false;
		RenameAsUndead(mob);
		return true;
	};
	operations->check_summon_protection = [runtime](std::uint64_t handle) -> std::optional<bool> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		const bool protected_target = IsSummonTargetProtected(
				runtime->context->caster(), mob, runtime->context->spell_id());
		if (protected_target) {
			// IsSummonTargetProtected already extracted the mob on a protected hit -- drop the
			// handle now so the Run() safety net does not try to extract it a second time.
			runtime->pending_mobs.erase(handle);
		}
		return protected_target;
	};
	// issue.spellhandlers: charm-point budget primitives for AnimateDead's damnodice search (Lua
	// now runs the search loop itself; these two just expose the existing generic CalcCharmPoint/
	// GetReformedCharmiceHp formulas, already shared with CheckCharmices, per live mob state).
	operations->charm_point_budget = [runtime](long caster_uid) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		auto *caster = FindRuntimeCharacter(caster_uid);
		if (!caster) return std::nullopt;
		return CalcCharmPoint(caster, runtime->context->spell_id());
	};
	operations->reformed_charmice_hp = [runtime](std::uint64_t handle) -> std::optional<int> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		return GetReformedCharmiceHp(runtime->context->caster(), mob, runtime->context->spell_id());
	};
	operations->check_charmice_limit = [runtime](std::uint64_t handle) -> std::optional<bool> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		return CheckCharmices(runtime->context->caster(), mob, runtime->context->spell_id()) != 0;
	};
	operations->abort_necro_mob = [runtime](std::uint64_t handle, std::uint64_t object_id) {
		if (!runtime->context) return false;
		auto *mob = FindPendingMob(runtime, handle);
		auto *object = FindRuntimeObject(object_id);
		if (!mob || !object) return false;
		ExtractCharFromWorld(mob, false);
		ExtractObjFromWorld(object);
		runtime->pending_mobs.erase(handle);
		return true;
	};
	operations->finalize_necro_mob = [runtime](std::uint64_t handle) -> std::optional<int> {
		if (!runtime->context || !runtime->context->caster()) return std::nullopt;
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		return FinalizeSummonedMob(runtime->context->caster(), mob, runtime->context->spell_id(), false);
	};
	operations->finish_necro_mob = [runtime](std::uint64_t handle, std::uint64_t object_id) {
		if (!runtime->context || !runtime->context->caster()) return false;
		auto *caster = runtime->context->caster();
		auto *mob = FindPendingMob(runtime, handle);
		auto *object = FindRuntimeObject(object_id);
		if (!mob || !object) return false;
		mob->SetFlag(EMobFlag::kNoSkillTrain);
		SpillCorpseContents(caster, object);
		mob->char_specials.saved.alignment = caster->char_specials.saved.alignment;
		runtime->pending_mobs.erase(handle);
		return true;
	};
	// issue.spellhandlers: room-wide raw broadcast used by AnimateDead's damnodice outcome message
	// (matches the original C++ SendMsgToRoom(text, ch->in_room, 0) -- connected PCs, no act()
	// hide_invisible/arena-listen semantics -- so behavior is unchanged now that the "did we hit
	// the 255-dice cap" branch decides the text in Lua).
	operations->send_room_text = [runtime](long actor_uid, std::string_view text) {
		if (!runtime->context) return false;
		auto *actor = FindRuntimeCharacter(actor_uid);
		if (!actor || actor->in_room == kNowhere) return false;
		SendMsgToRoom(std::string(text).c_str(), actor->in_room, 0);
		return true;
	};
	operations->drink_container = [runtime](std::uint64_t object_id)
			-> std::optional<lua_scripting::LuaDrinkContainerState> {
		if (!runtime->context) return std::nullopt;
		auto *object = FindRuntimeObject(object_id);
		if (!object || object->get_type() != EObjType::kLiquidContainer) return std::nullopt;
		return lua_scripting::LuaDrinkContainerState{
			object->get_val(0), object->get_val(1), object->get_val(2), object->get_val(2) == LIQ_WATER};
	};
	operations->fill_drink_container = [runtime](
			std::uint64_t object_id, std::string_view liquid, int amount) {
		if (!runtime->context || liquid != "water" || amount <= 0) return false;
		auto *object = FindRuntimeObject(object_id);
		if (!object || object->get_type() != EObjType::kLiquidContainer) return false;
		const int current = object->get_val(1);
		const int capacity = object->get_val(0);
		const long long resulting_amount = static_cast<long long>(current) + amount;
		if ((current != 0 && object->get_val(2) != LIQ_WATER)
				|| resulting_amount < 0 || resulting_amount > capacity) {
			return false;
		}
		if (current >= 0) {
			name_from_drinkcon(object);
		}
		object->set_val(2, LIQ_WATER);
		object->add_val(1, amount);
		name_to_drinkcon(object, LIQ_WATER);
		weight_change_object(object, amount);
		return true;
	};
	operations->set_thirst = [runtime](long target_uid, int value) {
		if (!runtime->context || value < 0 || value > kMaxCondition) return false;
		auto *target = FindRuntimeCharacter(target_uid);
		if (!target || target->IsNpc() || privilege::IsImmortal(target)) return false;
		GET_COND(target, condition::kThirst) = value;
		return true;
	};
	// --- issue.spellhandlers (stage 9): SpellHolystrike, SpellMentalShadow, SummonTutelar,
	// SpellCharm primitives. ---------------------------------------------------------------------
	operations->effective_int = [runtime](long uid) -> std::optional<double> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return static_cast<double>(get_effective_int(target));
	};
	operations->effective_cha = [runtime](long uid) -> std::optional<double> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return static_cast<double>(get_effective_cha(target));
	};
	operations->effective_wis = [runtime](long uid) -> std::optional<double> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return static_cast<double>(CalcEffectiveWis(target, runtime->context->spell_id()));
	};
	operations->real_int = [runtime](long uid) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return GetRealInt(target);
	};
	operations->real_cha = [runtime](long uid) -> std::optional<int> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return GetRealCha(target);
	};
	operations->is_female = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return IsFemale(target);
	};
	operations->has_mob_flag = [runtime](long uid, std::string_view flag_name) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		try {
			return target->IsFlagged(ITEM_BY_NAME<EMobFlag>(std::string(flag_name)));
		} catch (const std::out_of_range &) {
			return std::nullopt;
		}
	};
	operations->is_horse = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return mount::IsHorse(target);
	};
	operations->circle_follow = [runtime](long victim_uid, long leader_uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *victim = FindRuntimeCharacter(victim_uid);
		auto *leader = FindRuntimeCharacter(leader_uid);
		if (!victim || !leader) return std::nullopt;
		return follow::CircleFollow(victim, leader);
	};
	operations->unset_mob_flag = [runtime](long uid, std::string_view flag_name) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return false;
		try {
			target->UnsetFlag(ITEM_BY_NAME<EMobFlag>(std::string(flag_name)));
		} catch (const std::out_of_range &) {
			return false;
		}
		return true;
	};
	operations->npc_race_name = [runtime](long uid) -> std::optional<std::string> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return NAME_BY_ITEM<ENpcRace>(static_cast<ENpcRace>(GET_RACE(target)));
	};
	operations->charmice_limit_ok = [runtime](long caster_uid, long target_uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *caster = FindRuntimeCharacter(caster_uid);
		auto *target = FindRuntimeCharacter(target_uid);
		if (!caster || !target) return std::nullopt;
		return CheckCharmices(caster, target, runtime->context->spell_id()) != 0;
	};
	operations->stop_followers_with_flag = [runtime](
			long caster_uid, std::string_view flag_name, std::string_view mode_name) {
		if (!runtime->context) return false;
		auto *caster = FindRuntimeCharacter(caster_uid);
		if (!caster) return false;
		EMobFlag flag;
		try {
			flag = ITEM_BY_NAME<EMobFlag>(std::string(flag_name));
		} catch (const std::out_of_range &) {
			return false;
		}
		int mode = 0;
		if (mode_name == "none") mode = 0;
		else if (mode_name == "charmlost") mode = follow::kSfCharmlost;
		else if (mode_name == "masterdie") mode = follow::kSfMasterdie;
		else if (mode_name == "silence") mode = follow::kSfSilence;
		else if (mode_name == "empty") mode = follow::kSfEmpty;
		else return false;
		auto followers_copy = caster->followers;
		for (auto *k : followers_copy) {
			if (k->IsFlagged(flag)) {
				follow::StopFollower(k, mode);
			}
		}
		return true;
	};
	operations->calc_duration = [runtime](long uid, int base) -> std::optional<double> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		return static_cast<double>(CalcDuration(target, target, ESkill::kUndefined, base, 0, 0, 0));
	};
	// --- SpellCharm: one atomic primitive per mechanical step of the success path; the
	// gating/branching (charmice limit, master-release, int-vs-int, isNpc) stays in Lua. ----------
	operations->release_previous_master = [runtime](long uid) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		if (target->has_master() && follow::StopFollower(target, follow::kSfMasterdie)) {
			return false;  // victim was extracted by StopFollower; caller must abort.
		}
		return true;
	};
	operations->remember_caster_if_visible = [runtime](long target_uid, long caster_uid) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(target_uid);
		auto *caster = FindRuntimeCharacter(caster_uid);
		if (!target || !caster) return false;
		if (sight::CanSee(target, caster)) {
			mob_ai::mobRemember(target, caster);
		}
		return true;
	};
	operations->remove_charm_bond = [runtime](long uid) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return false;
		RemoveCharmBond(target);
		return true;
	};
	operations->clear_summon_helpers = [runtime](long uid) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return false;
		target->summon_helpers.clear();
		return true;
	};
	operations->mark_as_companion = [runtime](long uid) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return false;
		target->SetFlag(EMobFlag::kCompanion);
		target->UnsetFlag(EMobFlag::kAgressive);
		target->UnsetFlag(EMobFlag::kSpec);
		target->UnsetFlag(EPrf::kPunctual);
		target->SetFlag(EMobFlag::kNoSkillTrain);
		return true;
	};
	operations->setup_charmee_equipment = [runtime](long uid) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return false;
		if (target->get_type_charmice() == 0) {
			for (int i = 0; i < EEquipPos::kNumEquipPos; i++) {
				if (GET_EQ(target, i)) {
					if (!remove_otrigger(GET_EQ(target, i), target)) {
						continue;
					}
					act("$n п©я─п╣п╨я─п╟я┌п╦п╩$g п╦я│п©п╬п╩я▄п╥п╬п╡п╟я┌я▄ $o3.", true, target, GET_EQ(target, i), nullptr, kToRoom);
					PlaceObjToInventory(UnequipChar(target, i, CharEquipFlag::show_msg), target);
				}
			}
		} else {
			target->UnsetFlag(ENpcFlag::kWielding);
			target->UnsetFlag(ENpcFlag::kArmoring);
		}
		return true;
	};
	operations->record_charmee_and_save = [runtime](long caster_uid, long target_uid) {
		if (!runtime->context) return false;
		auto *caster = FindRuntimeCharacter(caster_uid);
		auto *target = FindRuntimeCharacter(target_uid);
		if (!caster || !target) return false;
		if (!NPC_FLAGGED(target, ENpcFlag::kNoMercList)) {
			MobVnum mvn = GET_MOB_VNUM(target);
			if (mvn / 100 >= dungeons::kZoneStartDungeons) {
				mvn = zone_table[GetZoneRnum(mvn / 100)].copy_from_zone * 100 + mvn % 100;
			}
			caster->updateCharmee(mvn, 0);
		}
		Crash_crashsave(caster);
		caster->save_char();
		return true;
	};
	operations->add_charmed_affect = [runtime](long uid, int duration) {
		if (!runtime->context) return false;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return false;
		Affect<EApply> af;
		af.duration = duration;
		af.modifier = 0;
		af.location = EApply::kNone;
		af.battleflag = kAfCharmBond;
		af.affect_type = EAffect::kCharmed;
		affect_to_char(target, af);
		return true;
	};
	operations->add_follower = [runtime](long leader_uid, long follower_uid) {
		if (!runtime->context) return false;
		auto *leader = FindRuntimeCharacter(leader_uid);
		auto *follower = FindRuntimeCharacter(follower_uid);
		if (!leader || !follower) return false;
		follow::AddFollower(leader, follower);
		return true;
	};
	operations->apply_animal_master_if_eligible = [runtime](long caster_uid, long target_uid, int duration)
			-> std::optional<lua_scripting::LuaAnimalMasterResult> {
		if (!runtime->context) return std::nullopt;
		auto *caster = FindRuntimeCharacter(caster_uid);
		auto *target = FindRuntimeCharacter(target_uid);
		if (!caster || !target) return std::nullopt;
		lua_scripting::LuaAnimalMasterResult result;
		if (CanUseFeat(caster, EFeat::kAnimalMaster) && GET_RACE(target) == ENpcRace::kAnimal) {
			// Matches spell_charm.cpp's scratch `af` exactly: ApplyAnimalMaster reuses af.duration
			// for the affects it applies (kFly, kInfravision, shields, ...), so modifier/location/
			// battleflag must be set here too, or those affects lose kAfCharmBond.
			Affect<EApply> af;
			af.duration = duration;
			af.modifier = 0;
			af.location = EApply::kNone;
			af.battleflag = kAfCharmBond;
			int k_skills = 0;
			ESkill skill_id = ESkill::kUndefined;
			ApplyAnimalMaster(caster, target, af, k_skills, skill_id);
			result.applied = true;
			result.skill_name = NAME_BY_ITEM<ESkill>(skill_id);
			result.percent = k_skills;
		} else {
			result.applied = false;
			result.skill_name = NAME_BY_ITEM<ESkill>(ESkill::kUndefined);
			result.percent = 0;
		}
		return result;
	};
	// Mirrors SpellCharm's trailing `if (victim->get_type_charmice() != 0) create_charmice_stuff(...)`,
	// which fires after every branch of the reject/success chain (not just on success) -- reject
	// branches call this with skill_name="kUndefined"/percent=0, matching the function-level
	// skill_id/k_skills locals those branches never touch.
	operations->refresh_charmice_stuff = [runtime](
			long uid, std::string_view skill_name, int percent) -> std::optional<bool> {
		if (!runtime->context) return std::nullopt;
		auto *target = FindRuntimeCharacter(uid);
		if (!target) return std::nullopt;
		if (target->get_type_charmice() != 0) {
			try {
				create_charmice_stuff(target, ITEM_BY_NAME<ESkill>(std::string(skill_name)), percent);
			} catch (const std::out_of_range &) {
				return std::nullopt;
			}
		}
		return true;
	};
	// --- SpellHolystrike: room enumeration + one atomic per-target hit primitive; the eligibility
	// loop is Lua-driven (see lib.template/cfg/spells/lua/SpellHolystrike.lua). -------------------
	operations->room_character_uids = [runtime](long uid) -> std::optional<std::vector<long>> {
		if (!runtime->context) return std::nullopt;
		auto *actor = FindRuntimeCharacter(uid);
		if (!actor || actor->in_room == kNowhere) return std::nullopt;
		std::vector<long> uids;
		for (const auto tch : world[actor->in_room]->people) {
			uids.push_back(tch->get_uid());
		}
		return uids;
	};
	operations->extract_corpses_in_room = [runtime](long uid) {
		if (!runtime->context) return false;
		auto *actor = FindRuntimeCharacter(uid);
		if (!actor || actor->in_room == kNowhere) return false;
		handlers::ExtractCorpsesFromRoom(world[actor->in_room]);
		return true;
	};
	operations->run_holystrike_hit = [runtime](long caster_uid, long target_uid) {
		if (!runtime->context) return false;
		auto *caster = FindRuntimeCharacter(caster_uid);
		auto *target = FindRuntimeCharacter(target_uid);
		// Room co-location is re-checked here (not just trusted from the caller's room walk) --
		// this primitive is reachable with any live uid Lua supplies, so it independently enforces
		// that a hit can only land on someone actually in the caster's room right now.
		if (!caster || !target || caster->in_room == kNowhere || target->in_room != caster->in_room) {
			return false;
		}
		handlers::ApplyHolystrikeHit(caster, target);
		return true;
	};
	// --- SpellMentalShadow / SummonTutelar: generic, name-dispatched configuration primitives for
	// a mob created via create_summoned_mob(). Each write is atomic; formulas/branch choices that
	// decide *what* to write stay in Lua (see lib.template/cfg/spells/lua/SpellMentalShadow.lua and
	// SummonTutelar.lua). -------------------------------------------------------------------------
	operations->create_summoned_mob = [runtime](int vnum) -> std::optional<std::uint64_t> {
		if (!runtime->context) return std::nullopt;
		CharData *mob = ReadMobile(vnum, kVirtual);
		if (!mob) return std::nullopt;
		const auto handle = runtime->next_pending_handle++;
		runtime->pending_mobs[handle] = mob;
		return handle;
	};
	operations->clear_minion_talents = [runtime](std::uint64_t handle) {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return false;
		ClearMinionTalents(mob);
		return true;
	};
	operations->zero_summoned_mob_resources = [runtime](std::uint64_t handle) {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return false;
		ZeroSummonedMobResources(mob);
		return true;
	};
	operations->set_mob_stat = [runtime](
			std::uint64_t handle, std::string_view name, double value) -> std::optional<bool> {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		const auto safe_value = SafeDoubleToInt(value);
		if (!safe_value) return std::nullopt;
		const int int_value = *safe_value;
		if (name == "hp") { mob->set_max_hit(int_value); mob->set_hit(mob->get_max_hit()); }
		else if (name == "ac") { GET_AC(mob) = int_value; }
		else if (name == "dr") { GET_DR(mob) = int_value; }
		else if (name == "armour") { GET_ARMOUR(mob) = int_value; }
		else if (name == "hr") { GET_HR(mob) = int_value; }
		else if (name == "str") { mob->set_str(int_value); }
		else if (name == "dex") { mob->set_dex(int_value); }
		else if (name == "con") { mob->set_con(int_value); }
		else if (name == "intel") { mob->set_int(int_value); }
		else if (name == "wis") { mob->set_wis(int_value); }
		else if (name == "cha") { mob->set_cha(int_value); }
		else if (name == "weight") { GET_WEIGHT(mob) = int_value; }
		else if (name == "height") { GET_HEIGHT(mob) = int_value; }
		else if (name == "size") { GET_SIZE(mob) = int_value; }
		else if (name == "likes") { GET_LIKES(mob) = int_value; }
		else if (name == "level") { mob->set_level(int_value); }
		else if (name == "exp") { mob->set_exp(int_value); }
		// issue.spellhandlers: AnimateDead's damnodice search (formerly BoostNecroDamage) writes
		// this on every iteration; damsizedice/extra_attack are left at the prototype default.
		else if (name == "damnodice") { mob->mob_specials.damnodice = int_value; }
		else return std::nullopt;
		return true;
	};
	// issue.spellhandlers: read-back counterpart of set_mob_stat, same field names. Needed by
	// SpellResurrection's kFuryOfDarkness bonus (formerly hidden in RenameAsUndead), which scales
	// the mob's own already-set dr/hp/hr rather than writing a formula constant.
	operations->get_mob_stat = [runtime](std::uint64_t handle, std::string_view name) -> std::optional<double> {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		if (name == "hp") return static_cast<double>(mob->get_max_hit());
		if (name == "ac") return static_cast<double>(GET_AC(mob));
		if (name == "dr") return static_cast<double>(GET_DR(mob));
		if (name == "armour") return static_cast<double>(GET_ARMOUR(mob));
		if (name == "hr") return static_cast<double>(GET_HR(mob));
		if (name == "str") return static_cast<double>(mob->get_str());
		if (name == "dex") return static_cast<double>(mob->get_dex());
		if (name == "con") return static_cast<double>(mob->get_con());
		if (name == "intel") return static_cast<double>(mob->get_int());
		if (name == "wis") return static_cast<double>(mob->get_wis());
		if (name == "cha") return static_cast<double>(mob->get_cha());
		if (name == "weight") return static_cast<double>(GET_WEIGHT(mob));
		if (name == "height") return static_cast<double>(GET_HEIGHT(mob));
		if (name == "size") return static_cast<double>(GET_SIZE(mob));
		if (name == "likes") return static_cast<double>(GET_LIKES(mob));
		if (name == "level") return static_cast<double>(GetRealLevel(mob));
		if (name == "exp") return static_cast<double>(mob->get_exp());
		if (name == "damnodice") return static_cast<double>(mob->mob_specials.damnodice);
		return std::nullopt;
	};
	operations->add_mob_affect = [runtime](
			std::uint64_t handle, std::string_view affect_name, int duration,
			bool charm_bonded) -> std::optional<bool> {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		try {
			Affect<EApply> af;
			af.duration = duration;
			af.modifier = 0;
			af.location = EApply::kNone;
			af.battleflag = 0;
			if (charm_bonded) {
				af.battleflag = kAfCharmBond;
			}
			af.affect_type = ITEM_BY_NAME<EAffect>(std::string(affect_name));
			affect_to_char(mob, af);
		} catch (const std::out_of_range &) {
			return std::nullopt;
		}
		return true;
	};
	operations->set_mob_flag = [runtime](std::uint64_t handle, std::string_view flag_name) -> std::optional<bool> {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		try {
			mob->SetFlag(ITEM_BY_NAME<EMobFlag>(std::string(flag_name)));
		} catch (const std::out_of_range &) {
			return std::nullopt;
		}
		return true;
	};
	operations->set_mob_skill = [runtime](
			std::uint64_t handle, std::string_view skill_name, int value) -> std::optional<bool> {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		try {
			SetSkill(mob, ITEM_BY_NAME<ESkill>(std::string(skill_name)), value);
		} catch (const std::out_of_range &) {
			return std::nullopt;
		}
		return true;
	};
	operations->set_mob_spell_memory = [runtime](
			std::uint64_t handle, std::string_view spell_name, int value) -> std::optional<bool> {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		try {
			const auto spell = ITEM_BY_NAME<ESpell>(std::string(spell_name));
			SET_SPELL_MEM(mob, spell, value);
		} catch (const std::out_of_range &) {
			return std::nullopt;
		}
		return true;
	};
	operations->set_mob_have_spell = [runtime](std::uint64_t handle) {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return false;
		mob->mob_specials.have_spell = true;
		return true;
	};
	operations->sync_awake_preference = [runtime](std::uint64_t handle) {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return false;
		if (GetSkill(mob, ESkill::kAwake)) {
			mob->SetFlag(EPrf::kAwake);
		}
		return true;
	};
	operations->set_mob_damage_dice = [runtime](
			std::uint64_t handle, int num_dice, int size_dice, int extra_attacks) {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return false;
		mob->mob_specials.damnodice = num_dice;
		mob->mob_specials.damsizedice = size_dice;
		mob->mob_specials.extra_attack = extra_attacks;
		return true;
	};
	operations->set_mob_standing_position = [runtime](std::uint64_t handle) {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return false;
		mob->SetPosition(EPosition::kStand);
		GET_DEFAULT_POS(mob) = EPosition::kStand;
		return true;
	};
	operations->set_mob_identity = [runtime](std::uint64_t handle, const lua_scripting::LuaMobIdentity &identity) {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return false;
		if (identity.sex != "male" && identity.sex != "female") return false;
		if (identity.aliases.empty() || identity.nominative.empty() || identity.genitive.empty()
				|| identity.dative.empty() || identity.accusative.empty() || identity.instrumental.empty()
				|| identity.prepositional.empty() || identity.npc_name.empty() || identity.long_descr.empty()
				|| identity.description.empty()) {
			return false;
		}
		mob->set_sex(identity.sex == "male" ? EGender::kMale : EGender::kFemale);
		mob->SetCharAliases(identity.aliases);
		mob->player_data.PNames[grammar::ECase::kNom] = identity.nominative;
		mob->player_data.PNames[grammar::ECase::kGen] = identity.genitive;
		mob->player_data.PNames[grammar::ECase::kDat] = identity.dative;
		mob->player_data.PNames[grammar::ECase::kAcc] = identity.accusative;
		mob->player_data.PNames[grammar::ECase::kIns] = identity.instrumental;
		mob->player_data.PNames[grammar::ECase::kPre] = identity.prepositional;
		mob->set_npc_name(identity.npc_name);
		mob->player_data.long_descr = identity.long_descr;
		mob->player_data.description = identity.description;
		return true;
	};
	operations->set_mob_protecting = [runtime](std::uint64_t handle, long caster_uid) {
		auto *mob = FindPendingMob(runtime, handle);
		auto *caster = FindRuntimeCharacter(caster_uid);
		if (!mob || !caster) return false;
		mob->set_protecting(caster);
		return true;
	};
	operations->place_summoned_mob = [runtime](std::uint64_t handle, long caster_uid) {
		auto *mob = FindPendingMob(runtime, handle);
		auto *caster = FindRuntimeCharacter(caster_uid);
		if (!mob || !caster) return false;
		PlaceCharToRoom(mob, caster->in_room);
		follow::AddFollower(caster, mob);
		return true;
	};
	operations->mob_spell_act = [runtime](std::uint64_t handle, std::string_view key, bool hide, bool arena) {
		if (!runtime->context) return false;
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return false;
		const auto message_key = ParseSpellMessageKey(key);
		if (!message_key) return false;
		const auto &message = MUD::SpellMessages().GetMessage(runtime->context->spell_id(), *message_key);
		if (!IsUsableSpellMessage(message)) return false;
		act(message, hide, mob, nullptr, nullptr, kToRoom | (arena ? kToArenaListen : 0));
		return true;
	};
	operations->finish_summoned_mob = [runtime](std::uint64_t handle) {
		if (!FindPendingMob(runtime, handle)) return false;
		runtime->pending_mobs.erase(handle);
		return true;
	};
	operations->calc_mob_duration = [runtime](std::uint64_t handle, int base) -> std::optional<double> {
		auto *mob = FindPendingMob(runtime, handle);
		if (!mob) return std::nullopt;
		return static_cast<double>(CalcDuration(mob, mob, ESkill::kUndefined, base, 0, 0, 0));
	};
	return operations;
}

lua_scripting::LuaSpellContext BuildLuaSpellContext(
		const ActionContext &ctx,
		const std::shared_ptr<LuaManualRuntime> &runtime) {
	lua_scripting::LuaSpellContext result;
	result.caster_uid = ctx.caster() ? ctx.caster()->get_uid() : 0;
	result.cvict_uid = ctx.cvict ? ctx.cvict->get_uid() : 0;
	result.ovict_id = ctx.ovict ? static_cast<std::uint64_t>(ctx.ovict->get_id()) : 0;
	result.rvict_vnum = ctx.rvict ? static_cast<int>(ctx.rvict->vnum) : -1;
	result.spell_id = static_cast<int>(ctx.spell_id());
	result.level = ctx.level;
	result.base_level = ctx.base_level();
	result.argument = ctx.argument();
	result.potency = CalcCastPotency(ctx.potency());
	result.area_coefficient = ctx.area_coeff;
	result.is_entry_action = ctx.is_entry_action;
	result.tick_duration = ctx.GetTickDuration();
	result.trigger_return = ctx.GetTriggerReturn();
	result.operations = BuildLuaSpellOperations(runtime);

	const auto &event = ctx.Event();
	result.event.valid = event.valid();
	result.event.trigger = static_cast<int>(event.trigger);
	result.event.amount = event.amount;
	result.event.weapon_id = event.weapon ? static_cast<std::uint64_t>(event.weapon->get_id()) : 0;
	result.event.skill = static_cast<int>(event.skill);
	result.event.actor_uid = event.actor ? event.actor->get_uid() : 0;
	result.event.points_category = event.points_category;
	return result;
}

void ApplyLuaSpellOutputs(ActionContext &ctx, const lua_scripting::LuaSpellHandlerResult &result) {
	ctx.SetTickDuration(result.tick_duration);
	if (result.trigger_return) {
		ctx.SetTriggerReturn(*result.trigger_return);
	} else {
		ctx.ClearTriggerReturn();
	}
}

} // namespace

LuaManualResult LuaManualDispatcher::Run(std::string_view handler_name, ActionContext &ctx) {
	auto runtime = std::make_shared<LuaManualRuntime>();
	runtime->context = &ctx;
	const auto spell_ctx = BuildLuaSpellContext(ctx, runtime);
	const auto result = lua_scripting::LuaScriptEngine::RunSpellHandler(handler_name, spell_ctx);
	runtime->context = nullptr;

	// Safety net: a Lua runtime error (or a buggy script) between createNecroMob and its
	// matching abortNecroMob/finishNecroMob leaves a mob in character_list (ReadMobile
	// registers it immediately) with no owner and no room. Extract anything still pending
	// rather than leak it into the world permanently.
	if (!runtime->pending_mobs.empty()) {
		err_log("Lua manual handler '%s' left %zu necro mob(s) unfinished; extracting",
				std::string(handler_name).c_str(), runtime->pending_mobs.size());
		for (auto &entry : runtime->pending_mobs) {
			if (entry.second) {
				ExtractCharFromWorld(entry.second, false);
			}
		}
		runtime->pending_mobs.clear();
	}

	switch (result.status) {
		case lua_scripting::ELuaSpellHandlerStatus::kExecuted:
			ApplyLuaSpellOutputs(ctx, result);
			return {ELuaManualStatus::kExecuted,
					result.success ? EStageResult::kSuccess : EStageResult::kBreak};
		case lua_scripting::ELuaSpellHandlerStatus::kNotFound:
			return {ELuaManualStatus::kNotFound, EStageResult::kSuccess};
		case lua_scripting::ELuaSpellHandlerStatus::kUnavailable:
			return {ELuaManualStatus::kUnavailable, EStageResult::kSuccess};
		case lua_scripting::ELuaSpellHandlerStatus::kRuntimeError:
			return {ELuaManualStatus::kRuntimeError, EStageResult::kSuccess};
	}

	return {ELuaManualStatus::kRuntimeError, EStageResult::kSuccess};
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
