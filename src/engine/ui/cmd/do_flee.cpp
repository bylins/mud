#include "do_flee.h"
#include "utils/accum_profiler.h"
#include "gameplay/core/experience.h"
#include "administration/privilege.h"
#include "gameplay/mechanics/mount.h"

#include "engine/core/char_movement.h"
#include "engine/entities/char_data.h"
#include "gameplay/core/game_limits.h"

void ReduceExpAfterFlee(CharData *ch, CharData *victim, RoomRnum room) {
	if (CanUseFeat(ch, EFeat::kRetreat) || ROOM_FLAGGED(room, ERoomFlag::kArena)) {
		return;
	}

	const auto loss = std::max(1, victim->get_real_max_hit() - victim->get_hit()) * GetRealLevel(victim);
	experience::EndowExpToChar(ch, -loss);
}

// ********************* FLEE PROCEDURE
void GoFlee(CharData *ch) {
	utils::CAccumScope profile_scope(utils::ViolenceProfiler(), "flee");
	if (AFF_FLAGGED(ch, EAffect::kHold) || ch->get_wait() > 0) {
		return;
	}

	if (AFF_FLAGGED(ch, EAffect::kNoFlee) || ch->add_abils.bind_add > 0 ||
//		AFF_FLAGGED(ch, EAffect::kCombatLuck) ||
		ch->IsFlagged(EPrf::kIronWind)) {
		SendMsgToChar("Невидимые оковы мешают вам сбежать.\r\n", ch);
		return;
	}

	if (ch->GetPosition() < EPosition::kFight) {
		SendMsgToChar("Вы не можете сбежать из этого положения.\r\n", ch);
		return;
	}

	if (!privilege::IsImmortal(ch)) {
		SetBattleLag(ch, 1);
	}

	if (mount::IsOnHorse(ch) && (mount::GetHorse(ch)->GetPosition() < EPosition::kFight ||
		AFF_FLAGGED(mount::GetHorse(ch), EAffect::kHold))) {
		SendMsgToChar("Ваш скакун не в состоянии вынести вас из боя!\r\n", ch);
		return;
	}

	auto direction = SelectRndDirection(ch, CanUseFeat(ch, EFeat::kRetreat) ? 0 : 50);
	if (direction != EDirection::kUndefinedDir) {
		const auto was_fighting = ch->GetEnemy();
		const auto was_in = ch->in_room;

		act("$n запаниковал$g и попытал$u сбежать!", true, ch, nullptr, nullptr, kToRoom | kToArenaListen);
		if (PerformSimpleMove(ch, direction, true, nullptr, EMoveType::kFlee)) {
			if (mount::IsOnHorse(ch)) {
				act("Верн$W $N вынес$Q вас из боя.", false, ch, nullptr, mount::GetHorse(ch), kToChar);
			} else {
				SendMsgToChar("Вы быстро убежали с поля битвы.\r\n", ch);
			}

			if (was_fighting && !ch->IsNpc()) {
				ReduceExpAfterFlee(ch, was_fighting, was_in);
			}
		} else {
			act("Но не смог$q!", false, ch, nullptr, nullptr, kToRoom | kToArenaListen);
			SendMsgToChar("ПАНИКА ОВЛАДЕЛА ВАМИ. Вы не смогли сбежать!\r\n", ch);
		}
	} else {
		act("$n запаниковал$g и попытал$u убежать, но не смог$q!",
			false, ch, nullptr, nullptr, kToRoom | kToArenaListen);
		SendMsgToChar("ПАНИКА ОВЛАДЕЛА ВАМИ. Вы не смогли сбежать!\r\n", ch);
	}
}

void GoDirectFlee(CharData *ch, int direction) {
	if (AFF_FLAGGED(ch, EAffect::kHold) || ch->get_wait() > 0) {
		return;
	}

	if (AFF_FLAGGED(ch, EAffect::kNoFlee) || ch->add_abils.bind_add > 0 ||
//		AFF_FLAGGED(ch, EAffect::kCombatLuck) ||
		ch->IsFlagged(EPrf::kIronWind)) {
		SendMsgToChar("Невидимые оковы мешают вам сбежать.\r\n", ch);
		return;
	}

	if (ch->GetPosition() < EPosition::kFight) {
		SendMsgToChar("Вы не сможете сбежать из этого положения.\r\n", ch);
		return;
	}

	if (IsCorrectDirection(ch, direction, true, false)
		&& !ROOM_FLAGGED(EXIT(ch, direction)->to_room(), ERoomFlag::kDeathTrap)) {
		if (PerformSimpleMove(ch, direction, true, nullptr, EMoveType::kFlee)) {
			const auto was_in = ch->in_room;
			const auto was_fighting = ch->GetEnemy();

			act("$n запаниковал$g и попытал$u убежать.",
				false, ch, nullptr, nullptr, kToRoom | kToArenaListen);
			SendMsgToChar("Вы быстро убежали с поля битвы.\r\n", ch);
			if (was_fighting && !ch->IsNpc()) {
				ReduceExpAfterFlee(ch, was_fighting, was_in);
			}

			if (!privilege::IsImmortal(ch)) {
				SetBattleLag(ch, 1);
			}
			return;
		}
	}
	GoFlee(ch);
}

void DoFlee(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	int direction = -1;
	if (!ch->GetEnemy()) {
		SendMsgToChar("Но вы ведь ни с кем не сражаетесь!\r\n", ch);
		return;
	}
	if (CanUseFeat(ch, EFeat::kCalmness) || GET_GOD_FLAG(ch, EGf::kGodsLike)) {
		char dir_arg[kMaxInputLength];
		one_argument(argument, dir_arg);
		if ((direction = search_block(dir_arg, dirs, false)) >= 0 ||
			(direction = search_block(dir_arg, dirs_rus, false)) >= 0) {
			GoDirectFlee(ch, direction);
			return;
		}
	}
	GoFlee(ch);
}


// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
