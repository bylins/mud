#include "lua_manual_dispatcher.h"

#include "administration/privilege.h"
#include "engine/core/comm.h"
#include "engine/core/utils_char_obj.inl"
#include "engine/db/global_objects.h"
#include "engine/db/world_characters.h"
#include "engine/db/world_objects.h"
#include "engine/scripting/lua/lua_script_engine.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/room_data.h"
#include "gameplay/fight/pk.h"
#include "gameplay/magic/magic.h"
#include "gameplay/magic/magic_internal.h"
#include "gameplay/magic/spell_messages.h"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/mechanics/condition.h"
#include "gameplay/mechanics/dungeons.h"
#include "gameplay/mechanics/identify.h"
#include "gameplay/mechanics/liquid.h"
#include "gameplay/mechanics/saving.h"
#include "engine/ui/cmd/do_flee.h"
#include "engine/ui/cmd_god/do_stat.h"
#include "utils/utils.h"

#include <memory>
#include <optional>

namespace {

struct LuaManualRuntime {
	ActionContext *context{nullptr};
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

std::optional<ESpellMsg> ParseSpellMessageKey(std::string_view key) {
	try {
		return ITEM_BY_NAME<ESpellMsg>(std::string(key));
	} catch (const std::out_of_range &) {
		return std::nullopt;
	}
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
	operations->spell_act = [runtime](std::string_view key, long actor_uid, long target_uid, std::uint64_t object_id) {
		if (!runtime->context) return false;
		auto *actor = FindRuntimeCharacter(actor_uid);
		auto *target = FindRuntimeCharacter(target_uid);
		auto *object = FindRuntimeObject(object_id);
		const auto message_key = ParseSpellMessageKey(key);
		if (!actor || !message_key) return false;
		int recipient = 0;
		if (EndsWith(key, "ToRoom")) recipient = kToRoom | kToArenaListen;
		else if (EndsWith(key, "ToVict")) recipient = kToVict;
		else if (EndsWith(key, "ToChar")) recipient = kToChar;
		else return false;
		if (recipient == kToVict && !target) return false;
		const auto &message = MUD::SpellMessages().GetMessage(runtime->context->spell_id(), *message_key);
		if (!IsUsableSpellMessage(message)) return false;
		act(message, false, actor, object, target, recipient);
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
