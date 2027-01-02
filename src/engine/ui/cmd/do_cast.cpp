#include "engine/network/msdp/msdp_actions.h"
#include <fmt/format.h>

#include "do_cast.h"
#include "administration/privilege.h"

#include <string>

#include "engine/entities/char_data.h"
#include "utils/utils_string.h"
#include "gameplay/magic/magic_utils.h"
#include "gameplay/classes/classes_spell_slots.h"
#include "gameplay/magic/spells_info.h"
#include "engine/ui/color.h"
#include "engine/db/global_objects.h"
#include "gameplay/core/remort.h"

ESpell FindSubstituteSpellId(CharData* ch, ESpell spell_id)
{
	static const std::set<ESpell> healing_spells{
		ESpell::kCureLight,
		ESpell::kCureSerious,
		ESpell::kCureCritic,
		ESpell::kHeal};

	auto subst_spell_id{ESpell::kUndefined};
	if (CanUseFeat(ch, EFeat::kSpellSubstitute) && healing_spells.contains(spell_id)) {
		for (const auto &test_spell : MUD::Class(ch->GetClass()).spells) {
			auto test_spell_id = test_spell.GetId();
			if (GET_SPELL_MEM(ch, test_spell_id) &&
				MUD::Class(ch->GetClass()).spells[test_spell_id].GetCircle() ==
					MUD::Class(ch->GetClass()).spells[spell_id].GetCircle()) {
				subst_spell_id = test_spell_id;
				break;
			}
		}
	}

	return subst_spell_id;
}


/*
 * do_cast is the entry point for PC-casted spells.  It parses the arguments,
 * determines the spell number and finds a target, throws the die to see if
 * the spell can be cast, checks for sufficient mana and subtracts it, and
 * passes control to CastSpell().
 */
void DoCast(CharData *ch, char *argument, int/* cmd*/, int /*subcmd*/) {
	if (ch->IsNpc() && AFF_FLAGGED(ch, EAffect::kCharmed))
		return;
	// The kSilence gate moved below FixNameAndFindSpellId so that we can
	// consult the resolved spell's verbal component (issue.spellcomponents):
	// non-verbal spells are castable under kSilence, verbal ones still fizzle.
	if (ch->Skills().HasActiveCooldown(ESkill::kGlobalCooldown)) {
		msdp::ActionRefused(ch, "COOLDOWN");
		SendMsgToChar("Вам нужно набраться сил.\r\n", ch);
		return;
	}
	if (!ch->affected.empty()) {
		for (const auto &aff : ch->affected) {
			if (aff->location == EApply::kPlague && number(1, 100) < 10) { // лихорадка 10% фэйл закла
				SendMsgToChar("Вас трясет лихорадка, вы не смогли сконцентрироваться на произнесении заклинания.\r\n",
							 ch);
				return;
			}
			if (aff->location == EApply::kMadness && number(1, 100) < 20) { // безумие 20% фэйл закла
				SendMsgToChar("Начав безумно кричать, вы забыли, что хотели произнести.\r\n", ch);
				return;
			}
		}
	}
	if (!*argument) {
		SendMsgToChar("ЧТО вы хотите колдовать?\r\n", ch);
		return;
	}
	std::string arg_str(argument);
	auto quote1 = arg_str.find_first_of("'*!");
	if (quote1 == std::string::npos) {
		SendMsgToChar("Название заклинания должно быть заключено в символы : * или !\r\n", ch);
		return;
	}
	auto quote2 = arg_str.find_first_of("'*!", quote1 + 1);
	std::string spell_name_str;
	if (quote2 != std::string::npos) {
		spell_name_str = arg_str.substr(quote1 + 1, quote2 - quote1 - 1);
	} else {
		spell_name_str = arg_str.substr(quote1 + 1);
	}
	const auto spell_id = FixNameAndFindSpellId(spell_name_str);
	if (spell_id == ESpell::kUndefined) {
		SendMsgToChar("И откуда вы набрались таких выражений?\r\n", ch);
		return;
	}
	// Verbal-component gate (issue.spellcomponents): spell_id is now known,
	// so we can refuse only verbal spells while leaving non-verbal ones
	// castable under kSilence. Message comes from the spell's sheaf (with
	// kDefault fallback supplying the generic "Вы не смогли вымолвить...").
	if (MUD::Spell(spell_id).IsVerbal() && AFF_FLAGGED(ch, EAffect::kSilence)) {
		msdp::ActionRefused(ch, "SILENCE");
		SendMsgToChar(MUD::SpellMessages().GetMessage(spell_id, ESpellMsg::kCantCastSilenced) + "\r\n", ch);
		return;
	}
	if (const auto spell = MUD::Class(ch->GetClass()).spells[spell_id];
		(!IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kTemp | ESpellType::kKnow) ||
		remort::GetRealRemort(ch) < spell.GetMinRemort()) &&
		(GetRealLevel(ch) < kLvlGreatGod) && !ch->IsNpc()) {
		if (GetRealLevel(ch) < CalcMinSpellLvl(ch, spell_id)
			|| classes::CalcCircleSlotsAmount(ch, spell.GetCircle()) <= 0) {
			SendMsgToChar("Рано еще вам бросаться такими словами!\r\n", ch);
			return;
		} else {
			SendMsgToChar("Было бы неплохо изучить, для начала, это заклинание...\r\n", ch);
			return;
		}
	}

	auto substitute_spell_id{ESpell::kUndefined};
	if (!GET_SPELL_MEM(ch, spell_id) && !privilege::IsImmortal(ch)) {
		substitute_spell_id = FindSubstituteSpellId(ch, spell_id);
		if (substitute_spell_id == ESpell::kUndefined) {
			msdp::ActionRefused(ch, "NO_CASTS");
			SendMsgToChar("Вы совершенно не помните, как произносится это заклинание...\r\n", ch);
			return;
		}
	} else {
		substitute_spell_id = spell_id;
	}


	// issue #4000, #2689: every word after the spell's name goes to the spell; the first one is also
	// tried as the target, and FindCastTarget tells whether it was one (CastArgs::target_words).
	CastArgs cast_args;
	std::string target_arg;
	if (quote2 != std::string::npos && quote2 + 1 < arg_str.size()) {
		std::string target_str = arg_str.substr(quote2 + 1);
		utils::TrimLeft(target_str);
		std::string rest;
		target_arg = utils::ExtractFirstArgumentLower(target_str, rest);
		for (const auto &word : utils::Split(target_str, ' ')) {
			if (!word.empty()) {
				cast_args.words.push_back(word);
			}
		}
	}

	CharData *tch;
	ObjData *tobj;
	RoomData *troom;
	int dir = -1;   // issue.room-affect-trigger-improve: kTarDirection casts carry the parsed direction
	bool target_word_used = false;
	auto target = FindCastTarget(spell_id, target_arg.c_str(), ch, &tch, &tobj, &troom, &dir, &target_word_used);
	cast_args.target_words = target_word_used ? 1 : 0;
	if (target && !msdp::MatchesActionCast(ch, tch, to_underlying(spell_id)))
	{
		msdp::ActionRefused(ch, "INVALID_TARGET");
		SendMsgToChar("Это заклинание нельзя направить на указанную цель.\r\n", ch);
		return;
	}
	if (target && (tch == ch) && MUD::Spell(spell_id).IsViolent()) {
		SendMsgToChar("Лекари не рекомендуют использовать ЭТО на себя!\r\n", ch);
		return;
	}
	if (!target) {
		SendMsgToChar("Тяжеловато найти цель вашего заклинания!\r\n", ch);
		return;
	}
	if (!IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kTemp) &&
		ROOM_FLAGGED(ch->in_room, ERoomFlag::kDominationArena)) {
		msdp::ActionRefused(ch, "REQUIREMENTS");
		SendMsgToChar("На данной арене вы можете колдовать только временные заклинания!\r\n", ch);
		return;
	}

	ch->SetCast(ESpell::kUndefined, ESpell::kUndefined, nullptr, nullptr, nullptr);
	if (!CalcCastSuccess(ch, tch, ESaving::kStability, spell_id)) {
		if (!(privilege::IsImmortal(ch) || GET_GOD_FLAG(ch, EGf::kGodsLike)))
			SetBattleLag(ch, 1);
		if (GET_SPELL_MEM(ch, substitute_spell_id)) {
			GET_SPELL_MEM(ch, substitute_spell_id)--;
			msdp::ActionSpent(ch);
		}
		msdp::CastOutcome(ch, false);
		if (!ch->IsNpc() && !privilege::IsImmortal(ch) && ch->IsFlagged(EPrf::kAutomem)) {
			MemQ_remember(ch, substitute_spell_id);
		}
		affect_total(ch);
		if (!tch || !SendSkillMessages(0, ch, tch, spell_id)) {
			SendMsgToChar("Вы не смогли сосредоточиться!\r\n", ch);
		}
	} else {
		if (ch->GetEnemy() && !privilege::IsImpl(ch)) {
			ch->SetCast(spell_id, substitute_spell_id, tch, tobj, troom, cast_args);
			msdp::ActionPrepared(ch);
			act(fmt::format("Вы приготовились применить заклинание {}'{}'{}{}.\r\n",
							kColorCyn, MUD::Spell(spell_id).GetCName(), kColorNrm,
							tch == ch ? " на себя" : tch ? " на $N3" : tobj ? " на $o3" : troom ? " на всех" : ""),
				false, ch, tobj, tch, kToChar);
		} else if (CastSpell(ch, tch, tobj, troom, spell_id, substitute_spell_id, dir, cast_args)
			!= ECastResult::kTargetDied) {
			if (!(privilege::IsImmortal(ch) || ch->get_wait() > 0))
				SetBattleLag(ch, 1);
		} else if (ch->get_wait() == 0)
			SetWaitState(ch, 1);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
