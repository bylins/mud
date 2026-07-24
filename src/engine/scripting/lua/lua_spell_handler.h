#ifndef BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_HANDLER_H_
#define BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_HANDLER_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lua_scripting {

enum class ELuaSpellStage {
	kDamage,
	kAffects,
	kUnaffects,
	kPoints
};

enum class ELuaSpellStageResult {
	kBreak,
	kContinue,
	kFail,
	kSuccess
};

struct LuaDrinkContainerState {
	int capacity{0};
	int amount{0};
	int liquid{0};
	bool is_water{false};
};

struct LuaLocateObjectCandidate {
	std::string message;
	bool is_corpse{false};
	bool bloody{false};
};

struct LuaLocateObjectResult {
	std::vector<LuaLocateObjectCandidate> candidates;
	int remaining_budget{0};
};

struct LuaLocateChestResult {
	std::vector<std::string> candidates;
	int remaining_budget{0};
};

struct LuaMobPrototypeStats {
	int level{0};
	int con{0};
};

// issue.spellhandlers (stage 9): free-form identity fields for a freshly created summoned mob
// (SummonTutelar's two guardian templates). The lore text itself is data supplied by Lua, not a
// tunable formula, but the C++ side still owns the mechanics of writing it onto a CharData.
struct LuaMobIdentity {
	std::string sex;  // "male" or "female"
	std::string aliases;
	std::string nominative;
	std::string genitive;
	std::string dative;
	std::string accusative;
	std::string instrumental;
	std::string prepositional;
	std::string npc_name;
	std::string long_descr;
	std::string description;
};

// issue.spellhandlers (stage 9): SpellCharm's AnimalMaster transformation output. `skill_name`
// is "kUndefined" and `percent` is 0 when AnimalMaster did not apply (not a CanUseFeat(kAnimalMaster)
// kAnimal victim) -- callers pass these straight through to refresh_charmice_stuff unconditionally,
// matching the C++ fallback's skill_id/k_skills locals defaulting the same way.
struct LuaAnimalMasterResult {
	bool applied{false};
	std::string skill_name;
	int percent{0};
};

struct LuaSpellOperations {
	std::function<bool()> is_active;
	std::function<bool(std::string_view, long)> send_spell_message;
	std::function<bool(std::string_view, long, long, std::uint64_t, bool, bool, std::string_view)> spell_act;
	std::function<std::optional<ELuaSpellStageResult>(ELuaSpellStage, long)> run_stage;
	std::function<std::optional<bool>(long, std::string_view, int)> saving;
	std::function<std::optional<int>(long)> pk_action_type;
	std::function<std::optional<bool>(long)> pk_agro_action;
	std::function<std::optional<int>(long)> anti_saving_modifier;
	std::function<std::optional<bool>(long)> fear_immune;
	std::function<bool(long)> flee;
	std::function<bool(long)> forget_spells;
	std::function<bool(std::uint64_t, int)> identify_object;
	std::function<bool(long, int)> identify_character;
	std::function<std::optional<bool>(long)> tester_identify_character;
	std::function<std::optional<LuaDrinkContainerState>(std::uint64_t)> drink_container;
	std::function<bool(std::uint64_t, std::string_view, int)> fill_drink_container;
	std::function<bool(long, int)> set_thirst;
	std::function<std::optional<bool>(long, int)> enter_room_allowed;
	std::function<std::optional<bool>(long, int)> move_character;
	std::function<bool(long)> look_at_room;
	std::function<bool(long)> run_greet_triggers;
	std::function<std::optional<int>(long, int)> random_zone_room;
	std::function<std::optional<int>(int)> close_rent_room;
	std::function<std::optional<int>(long)> recall_load_room;
	std::function<std::optional<int>(long)> relocate_target_room;
	std::function<std::optional<bool>(long, long)> same_group;
	std::function<std::optional<bool>(long)> recall_enemy_agro_allowed;
	std::function<bool(long, int)> set_battle_lag;
	std::function<std::optional<bool>(long)> is_autonomous_npc;
	std::function<std::optional<bool>(long)> is_at_least_immortal_level;
	std::function<int(int, int)> roll;
	std::function<int()> current_month;
	std::function<int()> current_temperature;
	std::function<std::optional<int>(std::string_view)> resolve_sky_argument;
	std::function<int(std::string_view, int, int, int)> roll_precipitation;
	std::function<bool(int, int, int, std::string_view)> apply_zone_weather;

	// issue.spellhandlers (stage 10): nested-cast primitives for HandleThunderstormTick, the room-
	// affect manual handler. Both are guarded by the CURRENT manual handler's own ActionContext::casting
	// (the same cast-chain set CastSideSpell already uses for <side_spell>, seeded with the handler's
	// own spell_id by BuildActionContext) -- so a Lua handler casting itself is refused immediately, and
	// an A -> B -> A cycle is refused when B (having inherited A's chain) tries to re-enter A. The
	// ancestry is passed down to the nested CallMagic/CastAreaInRoom call so a THIRD level sees it too.
	// nullopt means an unknown spell name (a Lua bug -> caller raises luaL_error); the bool payload
	// is the real ECastResult (false = kNotCast, a normal "fizzled/blocked" outcome for Lua to handle).
	std::function<std::optional<bool>(std::string_view, int)> cast_self_spell;
	std::function<std::optional<bool>(std::string_view, int)> cast_area_in_room;
	// A room-affect tick's ActionContext carries spell_id() == kUndefined (it is not itself a spell
	// cast), so the generic sendSpellMessage/spellAct primitives -- which key off ctx.spellId -- can't
	// reach a room-affect's own message sheaf (e.g. kThunderstorm's spell_msg.xml entries). This takes
	// an explicit spell name instead, and broadcasts kToRoom|kToChar|kToArenaListen like the original
	// EmitThunderstormMsg helper.
	std::function<std::optional<bool>(std::string_view, std::string_view)> send_room_affect_message;
	// Raw write of the global `what_sky` (HandleThunderstormTick's clear-sky / storm-cloud edges),
	// clamped to the valid kSkyCloudless..kSkyLightning range.
	std::function<bool(int)> set_sky;
	std::function<std::optional<bool>(long)> is_summonable;
	std::function<std::optional<bool>(long)> is_godscursed;
	std::function<std::optional<bool>(long)> is_charmice;
	std::function<std::optional<int>(long)> remort;
	std::function<std::optional<int>(long)> portal_target_room;
	std::function<std::optional<std::string>(long)> pk_action_type_summon;
	std::function<std::optional<bool>(long)> increment_pk_revenge;
	std::function<std::optional<bool>(long)> is_arena_master_here;
	std::function<std::optional<bool>(long, bool)> open_portal;
	std::function<bool(std::string_view, long)> send_raw_text;
	std::function<std::optional<bool>(long)> has_descriptor;
	std::function<std::optional<long>(long)> master_uid;
	std::function<std::optional<bool>(long)> is_no_rentable;
	std::function<std::optional<bool>(long)> has_enemy;
	std::function<std::optional<int>(long)> get_wait;
	std::function<std::optional<std::string>(long, long)> summon_rooms_check;
	std::function<std::optional<bool>(long)> prepare_summon_arrival;
	std::function<std::optional<bool>(long, int)> finish_summon_arrival;
	std::function<std::optional<bool>(long)> has_valid_room;
	std::function<std::optional<LuaLocateObjectResult>(std::string_view, int, int)> locate_object_candidates;
	std::function<std::optional<LuaLocateChestResult>(std::string_view, int, int)> locate_clan_chest_candidates;
	std::function<std::optional<bool>(std::uint64_t)> is_corpse;
	std::function<std::optional<int>(std::uint64_t)> corpse_mob_vnum;
	std::function<std::optional<LuaMobPrototypeStats>(int)> mob_prototype_stats;
	std::function<std::optional<int>(long)> cast_success;
	std::function<std::optional<bool>(long, std::string_view)> has_feat;
	std::function<std::optional<std::uint64_t>(int)> create_necro_mob;
	std::function<bool(std::uint64_t)> extract_corpse_object;
	std::function<bool(std::uint64_t)> rename_as_undead;
	std::function<std::optional<bool>(std::uint64_t)> check_summon_protection;
	// issue.spellhandlers: charm-point budget primitives for the AnimateDead damnodice search
	// (formerly hidden inside the C++-only BoostNecroDamage). Both key off the current cast's
	// spell_id, like CalcCharmPoint/GetReformedCharmiceHp themselves.
	std::function<std::optional<int>(long)> charm_point_budget;
	std::function<std::optional<int>(std::uint64_t)> reformed_charmice_hp;
	std::function<std::optional<bool>(std::uint64_t)> check_charmice_limit;
	std::function<bool(std::uint64_t, std::uint64_t)> abort_necro_mob;
	std::function<std::optional<int>(std::uint64_t)> finalize_necro_mob;
	std::function<bool(std::uint64_t, std::uint64_t)> finish_necro_mob;
	// issue.spellhandlers: room-wide raw broadcast (SendMsgToRoom semantics -- connected PCs only,
	// no act()-style hide_invisible/arena-listen), used by AnimateDead's damnodice outcome message.
	std::function<bool(long, std::string_view)> send_room_text;

	// issue.spellhandlers (stage 9): universal atomic accessors, shared across SpellHolystrike,
	// SpellMentalShadow, SummonTutelar and SpellCharm's manual-cast handlers.
	std::function<std::optional<double>(long)> effective_int;
	std::function<std::optional<double>(long)> effective_cha;
	// issue.spellhandlers: wis-based counterpart of effective_int/effective_cha, keyed off the
	// current cast's spell_id like CalcEffectiveWis itself (kResurrection/kAnimateDead only --
	// zero for every other spell). Shared by SpellAnimateDead/SpellResurrection's Lua handlers.
	std::function<std::optional<double>(long)> effective_wis;
	std::function<std::optional<int>(long)> real_int;
	std::function<std::optional<int>(long)> real_cha;
	std::function<std::optional<bool>(long)> is_female;
	std::function<std::optional<bool>(long, std::string_view)> has_mob_flag;
	std::function<bool(long, std::string_view)> unset_mob_flag;
	std::function<std::optional<std::string>(long)> npc_race_name;
	std::function<std::optional<bool>(long)> is_horse;
	std::function<std::optional<bool>(long, long)> circle_follow;
	std::function<std::optional<bool>(long, long)> charmice_limit_ok;
	std::function<bool(long, std::string_view, std::string_view)> stop_followers_with_flag;
	std::function<std::optional<double>(long, int)> calc_duration;
	std::function<std::optional<bool>(long)> release_previous_master;
	std::function<bool(long, long)> remember_caster_if_visible;
	std::function<bool(long)> remove_charm_bond;
	std::function<bool(long)> clear_summon_helpers;
	std::function<bool(long)> mark_as_companion;
	std::function<bool(long)> setup_charmee_equipment;
	std::function<bool(long, long)> record_charmee_and_save;
	std::function<bool(long, int)> add_charmed_affect;
	std::function<bool(long, long)> add_follower;
	std::function<std::optional<LuaAnimalMasterResult>(long, long, int)> apply_animal_master_if_eligible;
	std::function<std::optional<bool>(long, std::string_view, int)> refresh_charmice_stuff;

	// issue.spellhandlers (stage 9): SpellHolystrike -- room enumeration + one atomic per-target
	// hit primitive; the eligibility loop itself is Lua-driven (see lib.template's SpellHolystrike.lua).
	std::function<std::optional<std::vector<long>>(long)> room_character_uids;
	std::function<bool(long)> extract_corpses_in_room;
	std::function<bool(long, long)> run_holystrike_hit;

	// issue.spellhandlers (stage 9): SpellMentalShadow / SummonTutelar -- generic, name-dispatched
	// summoned-mob configuration primitives operating on a create_summoned_mob() handle. Each is a
	// single atomic write; the formulas/branch choices that decide what to write stay in Lua.
	std::function<std::optional<std::uint64_t>(int)> create_summoned_mob;
	std::function<bool(std::uint64_t)> clear_minion_talents;
	std::function<bool(std::uint64_t)> zero_summoned_mob_resources;
	std::function<std::optional<bool>(std::uint64_t, std::string_view, double)> set_mob_stat;
	// issue.spellhandlers: read-back counterpart of set_mob_stat (same field names), needed by
	// SpellResurrection's kFuryOfDarkness bonus, which scales the mob's own already-set dr/hp/hr.
	std::function<std::optional<double>(std::uint64_t, std::string_view)> get_mob_stat;
	// charm_bonded selects af.battleflag: true = kAfCharmBond (every existing summon affect),
	// false = 0 (SpellAnimateDead's kIceShield, which must not unravel when the charm bond breaks).
	std::function<std::optional<bool>(std::uint64_t, std::string_view, int, bool)> add_mob_affect;
	std::function<std::optional<bool>(std::uint64_t, std::string_view)> set_mob_flag;
	std::function<std::optional<bool>(std::uint64_t, std::string_view, int)> set_mob_skill;
	std::function<std::optional<bool>(std::uint64_t, std::string_view, int)> set_mob_spell_memory;
	std::function<bool(std::uint64_t)> set_mob_have_spell;
	std::function<bool(std::uint64_t)> sync_awake_preference;
	std::function<bool(std::uint64_t, int, int, int)> set_mob_damage_dice;
	std::function<bool(std::uint64_t)> set_mob_standing_position;
	std::function<bool(std::uint64_t, const LuaMobIdentity &)> set_mob_identity;
	std::function<bool(std::uint64_t, long)> set_mob_protecting;
	std::function<bool(std::uint64_t, long)> place_summoned_mob;
	std::function<bool(std::uint64_t, std::string_view, bool, bool)> mob_spell_act;
	std::function<bool(std::uint64_t)> finish_summoned_mob;
	std::function<std::optional<double>(std::uint64_t, int)> calc_mob_duration;
};

struct LuaSpellEventContext {
	bool valid{false};
	int trigger{0};
	int amount{0};
	std::uint64_t weapon_id{0};
	int skill{0};
	long actor_uid{0};
	int points_category{-1};
};

// Safe spell-specific projection. It contains stable entity identities and scalar
// values only; ActionContext and raw game pointers never cross the Lua boundary.
struct LuaSpellContext {
	long caster_uid{0};
	long cvict_uid{0};
	std::uint64_t ovict_id{0};
	int rvict_vnum{-1};
	int spell_id{0};
	int level{0};
	int base_level{0};
	std::string argument;
	double potency{0.0};
	double area_coefficient{1.0};
	bool is_entry_action{true};
	LuaSpellEventContext event;
	int tick_duration{-1};
	std::optional<int> trigger_return;
	std::shared_ptr<LuaSpellOperations> operations;
	bool stage_success{true};
};

enum class ELuaSpellHandlerStatus {
	kExecuted,
	kNotFound,
	kUnavailable,
	kRuntimeError
};

struct LuaSpellHandlerResult {
	ELuaSpellHandlerStatus status;
	bool success;
	int tick_duration{-1};
	std::optional<int> trigger_return;
};

class LuaSpellRegistryCandidate {
 public:
	LuaSpellRegistryCandidate() = default;

 private:
	friend class LuaScriptEngine;
	std::shared_ptr<void> storage_;
};

struct LuaSpellRegistryLoadResult {
	bool success{false};
	std::string error;
	std::vector<std::string> handler_names;
	LuaSpellRegistryCandidate candidate;
};

// issue.lua-spells-admin: result of validating a single handler's source text (e.g. from an
// in-game editor) against the same compile+entrypoint checks BuildSpellHandlerRegistry runs,
// without touching the live registry.
struct LuaSpellHandlerValidationResult {
	bool success{false};
	std::string error;
};

} // namespace lua_scripting

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_HANDLER_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
