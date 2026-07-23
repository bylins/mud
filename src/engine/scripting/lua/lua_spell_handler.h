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
	std::function<bool(std::uint64_t)> boost_necro_damage;
	std::function<std::optional<bool>(std::uint64_t)> check_charmice_limit;
	std::function<bool(std::uint64_t, std::uint64_t)> abort_necro_mob;
	std::function<std::optional<int>(std::uint64_t)> finalize_necro_mob;
	std::function<bool(std::uint64_t, int, int)> enhance_animate_dead;
	std::function<bool(std::uint64_t, std::uint64_t)> finish_necro_mob;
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

} // namespace lua_scripting

#endif // BYLINS_SRC_ENGINE_SCRIPTING_LUA_LUA_SPELL_HANDLER_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
