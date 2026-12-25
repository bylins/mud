/* ************************************************************************
*   File: act.movement.cpp                              Part of Bylins    *
*  Usage: movement commands, door handling, & sleep/rest/etc state        *
*                                                                         *
*  All rights reserved.  See license.doc for complete information.        *
*                                                                         *
*  Copyright (C) 1993, 94 by the Trustees of the Johns Hopkins University *
*  CircleMUD is based on DikuMUD, Copyright (C) 1990, 1991.               *
*                                                                         *
*  $Author$                                                        *
*  $Date$                                           *
*  $Revision$                                                       *
************************************************************************ */
#include "char_movement.h"
#include "utils/accum_profiler.h"
#include "administration/privilege.h"
#include "gameplay/mechanics/condition.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/mount.h"

#include "gameplay/mechanics/deathtrap.h"
#include "gameplay/mechanics/hide.h"
#include "engine/entities/entities_constants.h"
#include "gameplay/fight/fight.h"
#include "gameplay/fight/pk.h"
#include "gameplay/ai/mobact.h"
#include "engine/core/char_handler.h"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/illumination.h"
#include "gameplay/clans/house.h"
#include "gameplay/mechanics/named_stuff.h"
#include "engine/db/obj_prototypes.h"
#include "gameplay/skills/track.h"
#include "utils/random.h"
#include "engine/db/global_objects.h"
#include "gameplay/mechanics/liquid.h"
#include "engine/core/utils_char_obj.inl"
#include "gameplay/mechanics/sight.h"
#include "gameplay/mechanics/awake.h"
#include "gameplay/mechanics/boat.h"
#include "gameplay/affects/room_affects.h"
#include "engine/ui/color.h"
#include "gameplay/mechanics/cities.h"
#include "utils/backtrace.h"

void FleeToRoom(CharData *ch, RoomRnum room);

// external functs
void SetWait(CharData *ch, int waittime, int victim_in_room);
int find_eq_pos(CharData *ch, ObjData *obj, char *local_arg);
const int Reverse[EDirection::kMaxDirNum] = {2, 3, 0, 1, 5, 4};

inline int GetForestPathsSect(int sect) {
	switch (sect) {
		case ESector::kForest:		return ESector::kField;
		case ESector::kForestSnow:	return ESector::kFieldSnow;
		case ESector::kForestRain:	return ESector::kFieldRain;
		default:					return sect;
	}
}

inline int GetMountainsPathsSect(int sect) {
	switch (sect) {
		case ESector::kHills:			[[fallthrough]];
		case ESector::kMountain:		return ESector::kField;
		case ESector::kHillsRain:		return ESector::kFieldRain;
		case ESector::kHillsSnow:		[[fallthrough]];
		case ESector::kMountainSnow:	return ESector::kFieldSnow;
		default: return sect;
	}
}

int CalcMoveCost(CharData *ch, int dir) {
	// move points needed is avg. move loss for src and destination sect type
	auto ch_inroom = real_sector(ch->in_room);
	auto ch_toroom = real_sector(EXIT(ch, dir)->to_room());

	if (CanUseFeat(ch, EFeat::kForestPath)) {
		ch_inroom = GetForestPathsSect(ch_inroom);
		ch_toroom = GetForestPathsSect(ch_toroom);
	}

	if (CanUseFeat(ch, EFeat::kMountainPath)) {
		ch_inroom = GetMountainsPathsSect(ch_inroom);
		ch_toroom = GetMountainsPathsSect(ch_toroom);
	}

	int need_movement = (AFF_FLAGGED(ch, EAffect::kFly) || mount::IsOnHorse(ch)) ? 1 :
						(movement_loss[ch_inroom] + movement_loss[ch_toroom]) / 2;

	if (privilege::IsImmortal(ch))
		need_movement = 0;
	else if (IsAffectedFlagOnly(ch, EAffect::kDisguise))
		need_movement += kCamouflageMoves;
	else if (IsAffectedFlagOnly(ch, EAffect::kSneak))
		need_movement += kSneakMoves;

	return need_movement;
}

bool IsCorrectDirection(CharData *ch, int dir, bool check_specials, bool show_msg) {
	if (dir == EDirection::kUndefinedDir) {
		return false;
	}
	// спецпроцедурам движение передаётся без аргумента команды
	char no_argument[kMaxInputLength] = "";
	if (check_specials && special(ch, dir + 1, no_argument, 1)) {
		return false;
	}

	// если нпц идет по маршруту - пропускаем проверку дверей
	const bool npc_roamer = ch->IsNpc() && (GET_DEST(ch) != kNowhere) && (EXIT(ch, dir) && EXIT(ch, dir)->to_room() != kNowhere);
	if (!npc_roamer) {
		if (!CAN_GO(ch, dir)) {
			return false;
		}
	}

	if (deathtrap::check_tunnel_death(ch, EXIT(ch, dir)->to_room())) {
		if (show_msg) {
			SendMsgToChar("В связи с боевыми действиями эвакуация временно прекращена.\r\n", ch);
		}
		return false;
	}

	// charmed
	if (IsCharmice(ch) && ch->has_master() && ch->in_room == ch->get_master()->in_room) {
		if (show_msg) {
			SendMsgToChar("Вы не можете покинуть свой идеал.\r\n", ch);
			act("$N попытал$U покинуть вас.", false, ch->get_master(), nullptr, ch, kToChar);
		}
		return false;
	}

	// check NPC's
	if (ch->IsNpc()) {
		if (GET_DEST(ch) != kNowhere) {
			return true;
		}

		if (IsCharNeedBoatToMove(ch, dir)) {
			return false;
		}

		// Добавляем проверку на то что моб может вскрыть дверь
		if (EXIT_FLAGGED(EXIT(ch, dir), EExitFlag::kClosed) &&
			!ch->IsFlagged(EMobFlag::kOpensDoor))
			return false;

		if (!ch->IsFlagged(EMobFlag::kFlying) &&
			!AFF_FLAGGED(ch, EAffect::kFly) && SECT(EXIT(ch, dir)->to_room()) == ESector::kOnlyFlying)
			return false;

		if (ch->IsFlagged(EMobFlag::kOnlySwimming) &&
			!(real_sector(EXIT(ch, dir)->to_room()) == ESector::kWaterSwim ||
				real_sector(EXIT(ch, dir)->to_room()) == ESector::kWaterNoswim ||
				real_sector(EXIT(ch, dir)->to_room()) == ESector::kUnderwater))
			return false;

		if (ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kNoEntryMob) &&
			!mount::IsHorse(ch) &&
			!ch->IsFlagged(EMobFlag::kCompanion)
			&& !ch->IsFlagged(EMobFlag::kIgnoresNoMob))
			return false;

		if (ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kDeathTrap) && !mount::IsHorse(ch))
			return false;

		if (ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kGodsRoom))
			return false;

		if (ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kNohorse) && mount::IsHorse(ch))
			return false;
	} else {
		//Вход в замок
		if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kHouseEntry)) {
			if (!Clan::MayEnter(ch, EXIT(ch, dir)->to_room(), kHouseAtrium)) {
				if (show_msg)
					SendMsgToChar("Частная собственность! Вход воспрещен!\r\n", ch);
				return false;
			}
		}

		if (IsCharNeedBoatToMove(ch, dir)) {
			if (show_msg) {
				SendMsgToChar("Вам нужна лодка, чтобы попасть туда.\r\n", ch);
			}
			return false;
		}
		if (real_sector(EXIT(ch, dir)->to_room()) == ESector::kOnlyFlying
			&& !privilege::IsGod(ch)
			&& !AFF_FLAGGED(ch, EAffect::kFly)) {
			if (show_msg) {
				SendMsgToChar("Туда можно только влететь.\r\n", ch);
			}
			return false;
		}

		if (ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kDeathTrap) && mount::IsOnHorse(ch)) {
			if (show_msg) {
				SendMsgToChar("Ваш скакун артачится и боится идти туда.\r\n", ch);
			}
			return false;
		}

		const auto need_movement = CalcMoveCost(ch, dir);
		if (ch->get_move() < need_movement) {
			if (check_specials
				&& ch->has_master()) {
				if (show_msg) {
					SendMsgToChar("Вы слишком устали, чтобы следовать туда.\r\n", ch);
				}
			} else {
				if (show_msg) {
					SendMsgToChar("Вы слишком устали.\r\n", ch);
				}
			}
			return false;
		}
		//Вход в замок
		if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kHouseEntry)) {
			if (!Clan::MayEnter(ch, EXIT(ch, dir)->to_room(), kHouseAtrium)) {
				if (show_msg)
					SendMsgToChar("Частная собственность! Вход воспрещен!\r\n", ch);
				return (false);
			}
		}

		//чтобы конь не лез в комнату с флагом !лошадь
		if (mount::IsOnHorse(ch) && !IsCorrectDirection(mount::GetHorse(ch), dir, check_specials, false)) {
			if (show_msg) {
				act("$Z $N отказывается туда идти, и вам пришлось соскочить.",
					false, ch, nullptr, mount::GetHorse(ch), kToChar);
				mount::Dismount(ch);
			}
		}
		//проверка на ванрум: скидываем игрока с коня, если там незанято
		if (ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kTunnel) &&
			(num_pc_in_room((world[EXIT(ch, dir)->to_room()])) > 0)) {
			if (show_msg)
				SendMsgToChar("Слишком мало места.\r\n", ch);
			return (false);
		}

		if (mount::IsOnHorse(ch) && GET_HORSESTATE(mount::GetHorse(ch)) <= 0) {
			if (show_msg)
				act("$Z $N загнан$G настолько, что не может нести вас на себе.",
					false, ch, nullptr, mount::GetHorse(ch), kToChar);
			return false;
		}

		if (mount::IsOnHorse(ch)
			&& (AFF_FLAGGED(mount::GetHorse(ch), EAffect::kHold)
				|| AFF_FLAGGED(mount::GetHorse(ch), EAffect::kSleep))) {
			if (show_msg)
				act("$Z $N не в состоянии нести вас на себе.\r\n", false, ch, nullptr, mount::GetHorse(ch), kToChar);
			return false;
		}

		if (mount::IsOnHorse(ch)
			&& (ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kTunnel)
				|| ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kNohorse))) {
			if (show_msg)
				act("$Z $N не в состоянии пройти туда.\r\n", false, ch, nullptr, mount::GetHorse(ch), kToChar);
			return false;
		}

		if (ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kGodsRoom) && !privilege::IsGrGod(ch)) {
			if (show_msg)
				SendMsgToChar("Вы не столь Божественны, как вам кажется!\r\n", ch);
			return false;
		}

		for (const auto tch : world[ch->in_room]->people) {
			if (!tch->IsNpc())
				continue;
			if (NPC_FLAGGED(tch, 1 << dir)
				&& AWAKE(tch)
				&& tch->GetPosition() > EPosition::kSleep
				&& sight::CanSee(tch, ch)
				&& !AFF_FLAGGED(tch, EAffect::kCharmed)
				&& !AFF_FLAGGED(tch, EAffect::kHold)) {
				if (show_msg) {
					act("$N преградил$G вам путь.", false, ch, nullptr, tch, kToChar);
				}
				if (privilege::IsGrGod(ch) || InTestZone(ch)) {
					act("Но уважительно пропустил$G дальше.", false, ch, nullptr, tch, kToChar);
					return true;
				}
				return false;
			}
		}
	}

	return true;
}

const int kMaxDrunkSong{6};
const int kMaxDrunkVoice{5};
void PerformDunkSong(CharData *ch) {
	const char *drunk_songs[kMaxDrunkSong] = {"\"Шумел камыш, и-к-к..., деревья гнулися\"",
											  "\"Куда ты, тропинка, меня завела\"",
											  "\"Пабабам, пара пабабам\"",
											  "\"А мне любое море по колено\"",
											  "\"Не жди меня мама, хорошего сына\"",
											  "\"Бываааали дниии, весеееелыя\"",
	};
	const char *drunk_voice[kMaxDrunkVoice] = {" - затянул$g $n",
											   " - запел$g $n.",
											   " - прохрипел$g $n.",
											   " - зычно заревел$g $n.",
											   " - разухабисто протянул$g $n.",
	};
	// орем песни
	if (!ch->GetEnemy() && number(10, 24) < GET_COND(ch, condition::kDrunk)) {
		std::string song = drunk_songs[number(0, kMaxDrunkSong - 1)];
		SendMsgToChar(song, ch);
		SendMsgToChar("\r\n", ch);
		song += drunk_voice[number(0, kMaxDrunkVoice - 1)];
		act(song.c_str(), false, ch, nullptr, nullptr, kToRoom | kToNotDeaf);
		RemoveAffectFromChar(ch, EAffect::kHide);
		RemoveAffectFromChar(ch, EAffect::kSneak);
		RemoveAffectFromChar(ch, EAffect::kDisguise);
		AFF_FLAGS(ch).unset(EAffect::kHide);
		AFF_FLAGS(ch).unset(EAffect::kSneak);
		AFF_FLAGS(ch).unset(EAffect::kDisguise);
	}
}

/**
 * Выбор случайной комнаты из списка выходов комнаты, в которой находится персонаж.
 * @param ch - персонаж, для которого производится выбор.
 * @param fail_chance - шанс не найти выход. Сравнивается со случайным числом от 1 до 100 + 25*число выходов.
 * @return Выбранное направление. Может быть kUndefinedDir в случае неудачи.
 */
EDirection SelectRndDirection(CharData *ch, int fail_chance) {
	std::vector<EDirection> directions;
	for (auto dir = EDirection::kFirstDir; dir <= EDirection::kLastDir; ++dir) {
		if (IsCorrectDirection(ch, dir, true, false) &&
			!ROOM_FLAGGED(EXIT(ch, dir)->to_room(), ERoomFlag::kDeathTrap)) {
			directions.push_back(dir);
		}
	}

	if (directions.empty() || number(1, 100 + 25 * static_cast<int>(directions.size())) < fail_chance) {
		return EDirection::kUndefinedDir;
	}
	return directions[number(0, static_cast<int>(directions.size()) - 1)];
}

int SelectDrunkDirection(CharData *ch, int direction) {
	auto drunk_dir{direction};
	if (!ch->IsNpc() && GET_COND(ch, condition::kDrunk) >= kMortallyDrunked &&
		!mount::IsOnHorse(ch) && GET_COND(ch, condition::kDrunk) >= number(kDrunked, 50)) {
		drunk_dir = SelectRndDirection(ch, 60);
	}

	if (direction != drunk_dir) {
		SendMsgToChar("Ваши ноги не хотят слушаться вас...\r\n", ch);
	}
	return drunk_dir;
}

bool PerformSimpleMove(CharData *ch, int dir, int following, CharData *leader, EMoveType move_type) {
	struct TrackData *track;
	RoomRnum was_in, go_to;
	int i, invis = 0, use_horse = 0, is_horse = 0;
	int mob_rnum = -1;
	CharData *horse = nullptr;

	if (ch->purged()) {
		return false;
	}
	// если не моб и не ведут за ручку - проверка на пьяные выкрутасы
	if (!ch->IsNpc() && !leader) {
		dir = SelectDrunkDirection(ch, dir);
	}
	PerformDunkSong(ch);

	if (!IsCorrectDirection(ch, dir, following, true)) {
		return false;
	}
	if (!entry_mtrigger(ch)) {
		return false;
	}
	if (!enter_wtrigger(world[EXIT(ch, dir)->to_room()], ch, dir)) {
		return false;
	}
	// issue.room-affect-trigger-improve: a blocking on-entry room affect (a kEnter/kEnterPC action with
	// return=0) can refuse this voluntary move, like a DGScript ENTER trigger. Only blocking-capable
	// actions run here (before placement); the rest fire after arrival (kEffectsNonBlocking, below) so
	// non-blocking effects keep their destination-room context.
	if (!room_affects::RunRoomEntryTriggers(ch, world[EXIT(ch, dir)->to_room()],
			room_affects::EEntryTriggerPhase::kBlockCheck)) {
		return false;
	}
	// issue.room-affect-trigger-improve (door affects): a PASSAGE affect can also react to simply moving
	// through this exit -- its kEnter/kEnterPC/kEnterNPC action fires now (actor still in the source room,
	// so the effect plays out in the doorway), and return=0 refuses the move. Reverse-resolved, so a trap
	// on either side of the passage triggers.
	if (!room_affects::RunDoorTriggers(ch, world[ch->in_room], dir, talents_actions::EActionTrigger::kEnter)) {
		return false;
	}

	// Now we know we're allowed to go into the room.
	if (!privilege::IsImmortal(ch) && !ch->IsNpc())
		ch->set_move(ch->get_move() - CalcMoveCost(ch, dir));

	i = MUD::Skill(ESkill::kSneak).difficulty;
	if (AFF_FLAGGED(ch, EAffect::kSneak) && move_type != EMoveType::kFlee) {
		if (ch->IsNpc())
			invis = 1;
		else if (awake_sneak(ch)) {
			RemoveAffectFromChar(ch, EAffect::kSneak);
			AFF_FLAGS(ch).unset(EAffect::kSneak);
		} else if (!IsAffectedFlagOnly(ch, EAffect::kSneak) || CalcCurrentSkill(ch, ESkill::kSneak, nullptr) >= number(1, i))
			invis = 1;
	}

	i = MUD::Skill(ESkill::kDisguise).difficulty;
	if (AFF_FLAGGED(ch, EAffect::kDisguise) && move_type != EMoveType::kFlee) {
		if (ch->IsNpc())
			invis = 1;
		else if (awake_camouflage(ch)) {
			RemoveAffectFromChar(ch, EAffect::kDisguise);
			AFF_FLAGS(ch).unset(EAffect::kDisguise);
		} else if (!IsAffectedFlagOnly(ch, EAffect::kDisguise) ||
		CalcCurrentSkill(ch, ESkill::kDisguise, nullptr) >= number(1, i))
			invis = 1;
	}

	if (move_type == EMoveType::kDefault) {
		act(fmt::format("Вы поплелись {}{}.", leader ? "следом за $N4 " : "", DirsTo[dir]).c_str(),
			false, ch, nullptr, leader, kToChar);
	}
	if (move_type == EMoveType::kThrowOut) {
		act(fmt::format("Вы со свистом улетели {}.", DirsTo[dir]).c_str(),
			false, ch, nullptr, leader, kToChar);
	}
	if (ch->IsNpc() && ch->IsFlagged(EMobFlag::kSentinel) &&
	!IsCharmice(ch) && ROOM_FLAGGED(ch->in_room, ERoomFlag::kArena))
		return false;
	was_in = ch->in_room;
	go_to = world[was_in]->dir_option[dir]->to_room();
	use_horse = mount::IsOnHorse(ch) && mount::HasHorse(ch, false)
		&& (mount::GetHorse(ch)->in_room == was_in || mount::GetHorse(ch)->in_room == go_to);
	is_horse = mount::IsHorse(ch)
		&& ch->has_master()
		&& !AFF_FLAGGED(ch->get_master(), EAffect::kInvisible)
		&& (ch->get_master()->in_room == was_in
			|| ch->get_master()->in_room == go_to);

	if (!invis && !is_horse) {
		std::string verb;
		if (move_type == EMoveType::kFlee)
			verb = "сбежал$g";
		else if (move_type == EMoveType::kThrowOut)
			verb = "со свистом полетел$g";
		else if (ch->IsNpc() && NPC_FLAGGED(ch, ENpcFlag::kMoveRun))
			verb = "убежал$g";
		else if ((!use_horse && AFF_FLAGGED(ch, EAffect::kFly))
			|| (ch->IsNpc() && NPC_FLAGGED(ch, ENpcFlag::kMoveFly))) {
			verb = "улетел$g";
		} else if (ch->IsNpc()
			&& NPC_FLAGGED(ch, ENpcFlag::kMoveSwim)
			&& (real_sector(was_in) == ESector::kWaterSwim
				|| real_sector(was_in) == ESector::kWaterNoswim
				|| real_sector(was_in) == ESector::kUnderwater)) {
			verb = "уплыл$g";
		} else if (ch->IsNpc() && NPC_FLAGGED(ch, ENpcFlag::kMoveJump))
			verb = "ускакал$g";
		else if (ch->IsNpc() && NPC_FLAGGED(ch, ENpcFlag::kMoveCreep))
			verb = "уполз$q";
		else if (real_sector(was_in) == ESector::kWaterSwim
			|| real_sector(was_in) == ESector::kWaterNoswim
			|| real_sector(was_in) == ESector::kUnderwater) {
			verb = "уплыл$g";
		} else if (use_horse) {
			horse = mount::GetHorse(ch);
			if (horse && AFF_FLAGGED(horse, EAffect::kFly))
				verb = "улетел$g";
			else
				verb = "уехал$g";
		} else
			verb = "уш$y";

		const std::string leave_msg =
			(move_type == EMoveType::kFlee && !ch->IsNpc() && CanUseFeat(ch, EFeat::kWriggler))
			? fmt::format("$n {}.", verb)
			: fmt::format("$n {} {}.", verb, DirsTo[dir]);
		act(leave_msg.c_str(), true, ch, nullptr, nullptr, kToRoom);
	}

	if (invis && !is_horse) {
		act("Кто-то тихо удалился отсюда.", true, ch, nullptr, nullptr, kToRoomSensors);
	}

	if (mount::IsOnHorse(ch))
		horse = mount::GetHorse(ch);

	// Если сбежали, и по противнику никто не бьет, то убираем с него аттаку
	if (move_type == EMoveType::kFlee) {
		stop_fighting(ch, true);
	}

	if (!ch->IsNpc() && IS_SET(ch->track_dirs, 1 << dir)) {
		SendMsgToChar("Вы двинулись по следу.\r\n", ch);
		ImproveSkill(ch, ESkill::kTrack, true, nullptr);
	}

	RemoveCharFromRoom(ch);
	//затычка для бегства. чтоьы не отрабатывал MSDP протокол
	if (move_type == EMoveType::kFlee && !ch->IsNpc() && !CanUseFeat(ch, EFeat::kCalmness))
		FleeToRoom(ch, go_to);
	else
		// Defer on-entry room affects (e.g. kHypnoticPattern) until AFTER the arrival message
		// below, so a walking NPC is announced before the room reacts to it.
		PlaceCharToRoom(ch, go_to, false);
	if (horse) {
		GET_HORSESTATE(horse) -= 1;
		RemoveCharFromRoom(horse);
		PlaceCharToRoom(horse, go_to);
	}

	if (ch->IsFlagged(EPrf::kBlindMode)) {
		for (int i = 0; i < EDirection::kMaxDirNum; i++) {
			if (CAN_GO(ch, i)
				|| (EXIT(ch, i)
					&& EXIT(ch, i)->to_room() != kNowhere)) {
				const auto &rdata = EXIT(ch, i);
				if (ROOM_FLAGGED(rdata->to_room(), ERoomFlag::kDeathTrap)) {
					SendMsgToChar("\007 Внимание, рядом гиблое место!\r\n", ch);
				}
			}
		}
	}

	if (!invis && !is_horse) {
		std::string verb;
		if (move_type == EMoveType::kFlee
			|| (ch->IsNpc()
				&& NPC_FLAGGED(ch, ENpcFlag::kMoveRun))) {
			verb = "прибежал$g";
		} else if (move_type == EMoveType::kThrowOut)
			verb = "со свистом прилетел$g";
		else if ((!use_horse && AFF_FLAGGED(ch, EAffect::kFly))
			|| (ch->IsNpc() && NPC_FLAGGED(ch, ENpcFlag::kMoveFly))) {
			verb = "прилетел$g";
		} else if (ch->IsNpc() && NPC_FLAGGED(ch, ENpcFlag::kMoveSwim)
			&& (real_sector(go_to) == ESector::kWaterSwim
				|| real_sector(go_to) == ESector::kWaterNoswim
				|| real_sector(go_to) == ESector::kUnderwater)) {
			verb = "приплыл$g";
		} else if (ch->IsNpc() && NPC_FLAGGED(ch, ENpcFlag::kMoveJump))
			verb = "прискакал$g";
		else if (ch->IsNpc() && NPC_FLAGGED(ch, ENpcFlag::kMoveCreep))
			verb = "приполз$q";
		else if (real_sector(go_to) == ESector::kWaterSwim
			|| real_sector(go_to) == ESector::kWaterNoswim
			|| real_sector(go_to) == ESector::kUnderwater) {
			verb = "приплыл$g";
		} else if (use_horse) {
			horse = mount::GetHorse(ch);
			if (horse && AFF_FLAGGED(horse, EAffect::kFly)) {
				verb = "прилетел$g";
			} else {
				verb = "приехал$g";
			}

		} else
			verb = "приш$y";

		act(fmt::format("$n {} {}.", verb, DirsFrom[dir]).c_str(), true, ch, nullptr, nullptr, kToRoom);
	};

	if (invis && !is_horse) {
		act("Кто-то тихо подкрался сюда.", true, ch, nullptr, nullptr, kToRoomSensors);
	}

	if (ch->desc != nullptr)
		sight::look_at_room(ch, 0);

	// issue.room-affect-trigger-improve: AFTER placement on the walk path -- run the non-blocking
	// on-entry effects (e.g. kHypnoticPattern's sleep) in the destination room. The blocking-capable
	// actions already ran (and possibly refused the move) before placement, above.
	// Result is intentionally ignored here: only non-blocking on-entry effects
	// run (the blocking pass already decided the move above). See room_affects.cpp
	// for the same (void) pattern.
	(void) room_affects::RunRoomEntryTriggers(ch, world[ch->in_room],
			room_affects::EEntryTriggerPhase::kEffectsNonBlocking);

	if (deathtrap::check_death_trap(ch)) {
		if (horse) {
			ExtractCharFromWorld(horse, false);
		}
		return false;
	}

	if (deathtrap::CheckIceDeathTrap(go_to, ch)) {
		return false;
	}

	if (deathtrap::tunnel_damage(ch)) {
		return false;
	}

	greet_mtrigger(ch, dir);
	greet_otrigger(ch, dir);

	// add track info
	if (!AFF_FLAGGED(ch, EAffect::kNoTrack)
		&& (!ch->IsNpc()
			|| (mob_rnum = ch->get_rnum()) >= 0)) {
		for (track = world[go_to]->track; track; track = track->next) {
			if ((ch->IsNpc() && IS_SET(track->track_info, TRACK_NPC) && track->who == mob_rnum)
				|| (!ch->IsNpc() && !IS_SET(track->track_info, TRACK_NPC) && track->who == ch->get_uid())) {
				break;
			}
		}

		if (!track && !ROOM_FLAGGED(go_to, ERoomFlag::kNoTrack)) {
			CREATE(track, 1);
			track->track_info = ch->IsNpc() ? TRACK_NPC : 0;
			track->who = ch->IsNpc() ? mob_rnum : ch->get_uid();
			track->next = world[go_to]->track;
			world[go_to]->track = track;
		}

		if (track) {
			SET_BIT(track->time_income[Reverse[dir]], 1);
			if (IsAffectedFlagOnly(ch, EAffect::kLightWalk) && !mount::IsOnHorse(ch))
				track->time_income[Reverse[dir]] <<= number(15, 30);
			REMOVE_BIT(track->track_info, TRACK_HIDE);
		}

		for (track = world[was_in]->track; track; track = track->next)
			if ((ch->IsNpc() && IS_SET(track->track_info, TRACK_NPC)
				&& track->who == mob_rnum) || (!ch->IsNpc()
				&& !IS_SET(track->track_info, TRACK_NPC)
				&& track->who == ch->get_uid()))
				break;

		if (!track && !ROOM_FLAGGED(was_in, ERoomFlag::kNoTrack)) {
			CREATE(track, 1);
			track->track_info = ch->IsNpc() ? TRACK_NPC : 0;
			track->who = ch->IsNpc() ? mob_rnum : ch->get_uid();
			track->next = world[was_in]->track;
			world[was_in]->track = track;
		}
		if (track) {
			SET_BIT(track->time_outgone[dir], 1);
			if (IsAffectedFlagOnly(ch, EAffect::kLightWalk) && !mount::IsOnHorse(ch))
				track->time_outgone[dir] <<= number(15, 30);
			REMOVE_BIT(track->track_info, TRACK_HIDE);
		}
	}

	// hide improovment
	if (ch->IsNpc()) {
		for (const auto vict : world[ch->in_room]->people) {
			if (!vict->IsNpc()) {
				SkipHiding(vict, ch);
			}
		}
	}

	income_mtrigger(ch, dir);

	if (ch->purged())
		return false;

	// char income, go mobs action
	if (!ch->IsNpc()) {
		for (const auto vict : world[ch->in_room]->people) {
			if (!vict->IsNpc()) {
				continue;
			}

			if (!sight::CanSee(vict, ch)
				|| AFF_FLAGGED(ch, EAffect::kSneak)
				|| AFF_FLAGGED(ch, EAffect::kDisguise)
				|| vict->GetEnemy()
				|| vict->GetPosition() < EPosition::kRest) {
				continue;
			}

			// AWARE mobs
			if (vict->IsFlagged(EMobFlag::kAware)
				&& vict->GetPosition() < EPosition::kFight
				&& !AFF_FLAGGED(vict, EAffect::kHold)
				&& vict->GetPosition() > EPosition::kSleep) {
				act("$n поднял$u.", false, vict, nullptr, nullptr, kToRoom | kToArenaListen);
				vict->SetPosition(EPosition::kStand);
			}
		}
	}

	if (!ch->IsNpc() && move_type == EMoveType::kFlee) {
		mob_ai::do_aggressive_room(ch, false);
	}

	return true;
}

bool PerformMove(CharData *ch, int dir, int need_specials_check, int checkmob, CharData *master) {
	utils::CAccumScope profile_scope(utils::ViolenceProfiler(), "move");
	if (AFF_FLAGGED(ch, EAffect::kBandage)) {
		SendMsgToChar("Перевязка была прервана!\r\n", ch);
		RemoveAffectFromChar(ch, EAffect::kBandage);
		AFF_FLAGS(ch).unset(EAffect::kBandage);
	}
	ch->set_motion(true);

	RoomRnum was_in;
/*
	if (!ch->IsNpc() || IsCharmice(ch)) {
		std::ostringstream out;
		out << "Двигаемся по направлению: " << dir << "\r\n";
		mudlog(out.str());
	}
*/
	if (ch == nullptr || dir < EDirection::kFirstDir || dir > EDirection::kLastDir || ch->GetEnemy())
		return false;
	else if (!EXIT(ch, dir) || EXIT(ch, dir)->to_room() == kNowhere)
		SendMsgToChar("Вы не сможете туда пройти...\r\n", ch);
	else if (EXIT_FLAGGED(EXIT(ch, dir), EExitFlag::kClosed)) {
		if (EXIT(ch, dir)->keyword) {
			SendMsgToChar(fmt::format("Закрыто ({}).\r\n", EXIT(ch, dir)->keyword), ch);
		} else
			SendMsgToChar("Закрыто.\r\n", ch);
	} else {
		if (ch->followers.empty()) {
			if (!PerformSimpleMove(ch, dir, need_specials_check, master, EMoveType::kDefault))
				return false;
		} else {
			was_in = ch->in_room;
			// When leader mortally drunked - he changes direction
			// So returned value set to false or DIR + 1
			if (!PerformSimpleMove(ch, dir, need_specials_check, master, EMoveType::kDefault)) {
				return false;
			}
			for (auto *k : ch->followers) {
				if (!k->get_master())
					continue;
				if (k->in_room == was_in
					&& !k->GetEnemy()
					&& HERE(k)
					&& !(AFF_FLAGGED(k, EAffect::kHold)
							|| AFF_FLAGGED(k, EAffect::kStopFight)
							|| AFF_FLAGGED(k, EAffect::kMagicStopFight))
					&& AWAKE(k)
					&& (k->IsNpc()
						|| (!k->IsFlagged(EPlrFlag::kMailing)
							&& !k->IsFlagged(EPlrFlag::kWriting)))
					&& (!mount::IsHorse(k)
						|| !AFF_FLAGGED(k, EAffect::kTethered))) {
					if (k->GetPosition() < EPosition::kStand) {
						if (k->IsNpc()
							&& k->get_master()->IsNpc()
							&& k->GetPosition() > EPosition::kSleep
							&& !k->get_wait()) {
							act("$n поднял$u.", false, k, nullptr, nullptr, kToRoom | kToArenaListen);
							k->SetPosition(EPosition::kStand);
						} else {
							continue;
						}
					}
					PerformMove(k, dir, 1, false, ch);
				}
			}
		}
		if (checkmob) {
			// Группа вошла (ведущий шагает после последователей): лишние мобы на товарищах сразу
			// ищут новую цель, до проверки агро свободных мобов.
			mob_ai::OnGroupEnter(ch);
			mob_ai::do_aggressive_room(ch, true);
		}
		return true;
	}
	return false;
}

void FleeToRoom(CharData *ch, RoomRnum room) {
	if (ch == nullptr || room < kNowhere + 1 || room > top_of_world) {
		debug::backtrace(runtime_config.logs(ERRLOG).handle());
		log("SYSERR: Illegal value(s) passed to char_to_room. (Room: %d/%d Ch: %p", room, top_of_world, static_cast<void *>(ch));
		return;
	}

	if (!ch->IsNpc() && !Clan::MayEnter(ch, room, kHousePortal)) {
		room = ch->get_from_room();
	}

	if (!ch->IsNpc() && NORENTABLE(ch) && ROOM_FLAGGED(room, ERoomFlag::kArena) && !privilege::IsImmortal(ch)) {
		SendMsgToChar("Вы не можете попасть на арену в состоянии боевых действий!\r\n", ch);
		room = ch->get_from_room();
	}
	world[room]->people.push_front(ch);

	ch->in_room = room;
	CheckLight(ch, kLightNo, kLightNo, kLightNo, kLightNo, 1);
	ch->Temporary.unset(ECharExtraFlag::kFailHide);
	ch->Temporary.unset(ECharExtraFlag::kFailSneak);
	ch->Temporary.unset(ECharExtraFlag::kFailCamouflage);
	// Новая комната -- новая сверка скрытности, значит про удачу можно сказать снова.
	ch->Temporary.unset(ECharExtraFlag::kToldHide);
	ch->Temporary.unset(ECharExtraFlag::kToldSneak);
	ch->Temporary.unset(ECharExtraFlag::kToldCamouflage);
	if (ch->IsFlagged(EPrf::kCoderinfo)) {
		// Значения под метками "Солнце" и "Небо" стоят наоборот -- так было и с printf,
		// поведение не меняю.
		SendMsgToChar(fmt::format("&wКомната=&K{} &rСвет=&R{} &gОсвещ=&G{} &yКостер=&Y{} &yЛед=&Y{} "
								  "&bТьма=&B{} &mСолнце=&C{} &WНебо=&K{} &yЛуна=&Y{}&w.\r\n",
								  room,
								  world[room]->light,
								  world[room]->glight,
								  world[room]->fires,
								  world[room]->ices,
								  world[room]->gdark,
								  weather_info.sky,
								  weather_info.sunlight,
								  weather_info.moon_day),
					  ch);
	}
	// Stop fighting now, if we left.
	if (ch->GetEnemy() && ch->in_room != ch->GetEnemy()->in_room) {
		stop_fighting(ch->GetEnemy(), false);
		stop_fighting(ch, true);
	}

	if (!ch->IsNpc()) {
		MarkZoneUsed(world[room]->zone_rn);   // wake the zone (materializes flag-only NPC buffs on the edge)
		zone_table[world[room]->zone_rn].activity++;
	} else {
		//sventovit: здесь обрабатываются только неписи, чтобы игрок успел увидеть комнату
		room_affects::ProcessRoomAffectsOnEntry(ch, ch->in_room);
	}

	cities::CheckCityVisit(ch, room);
}


// issue.handler-cleaning: room occupancy / move energy / effective sector (moved from handler).
int num_pc_in_room(RoomData *room) {
	int i = 0;
	for (const auto ch : room->people) {
		if (!ch->IsNpc()) {
			i++;
		}
	}

	return i;
}

int check_moves(CharData *ch, int how_moves) {
	if (privilege::IsImmortal(ch) || ch->IsNpc())
		return (true);
	if (ch->get_move() < how_moves) {
		SendMsgToChar("Вы слишком устали.\r\n", ch);
		return (false);
	}
	ch->set_move(ch->get_move() - how_moves);
	return (true);
}

int real_sector(int room) {
	int sector = SECT(room);

	if (ROOM_FLAGGED(room, ERoomFlag::kNoWeather))
		return sector;
	switch (sector) {
		case ESector::kInside:
		case ESector::kCity:
		case ESector::kOnlyFlying:
		case ESector::kUnderwater:
		case ESector::kSecret:
		case ESector::kStoneroad:
		case ESector::kRoad:
		case ESector::kWildroad: return sector;
			break;
		case ESector::kField:
			if (world[room]->weather.snowlevel > 20)
				return ESector::kFieldSnow;
			else if (world[room]->weather.rainlevel > 20)
				return ESector::kFieldRain;
			else
				return ESector::kField;
			break;
		case ESector::kForest:
			if (world[room]->weather.snowlevel > 20)
				return ESector::kForestSnow;
			else if (world[room]->weather.rainlevel > 20)
				return ESector::kForestRain;
			else
				return ESector::kForest;
			break;
		case ESector::kHills:
			if (world[room]->weather.snowlevel > 20)
				return ESector::kHillsSnow;
			else if (world[room]->weather.rainlevel > 20)
				return ESector::kHillsRain;
			else
				return ESector::kHills;
			break;
		case ESector::kMountain:
			if (world[room]->weather.snowlevel > 20)
				return ESector::kMountainSnow;
			else
				return ESector::kMountain;
			break;
		case ESector::kWaterSwim:
		case ESector::kWaterNoswim:
			if (world[room]->weather.icelevel > 30)
				return ESector::kThickIce;
			else if (world[room]->weather.icelevel > 20)
				return ESector::kNormalIce;
			else if (world[room]->weather.icelevel > 10)
				return ESector::kThinIce;
			else
				return sector;
			break;
	}
	return ESector::kInside;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
