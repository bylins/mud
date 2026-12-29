#include "msdp_reporters.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/mechanics/mount.h"

#include "engine/entities/char_data.h"
#include "gameplay/magic/magic.h"
#include "msdp_constants.h"
#include "engine/entities/zone.h"
#include "gameplay/core/game_limits.h"
#include "gameplay/core/experience.h"
#include "gameplay/mechanics/illumination.h"

namespace msdp {
void RoomReporter::get(Variable::shared_ptr &response) {
	const auto rnum = descriptor()->character->in_room;
	RoomVnum vnum, to_vnum, from_vnum;

	if (zone_table[world[rnum]->zone_rn].copy_from_zone > 0) {
		vnum = zone_table[world[rnum]->zone_rn].copy_from_zone * 100 + world[rnum]->vnum % 100;
	} else {
		vnum = GET_ROOM_VNUM(rnum);
	}
	const auto from_rnum = descriptor()->character->get_from_room();
	// Сравниваем рнум с рнумом. Раньше тут стоял рнум прежней комнаты против внума новой, а они
	// не равны ни в одной зоне: смещение «внум минус рнум» внутри блока зон постоянно, но
	// нулевым не бывает (по миру их 813, от 100 до 289577). Значит случай, для которого ветка и
	// написана -- «комната та же, карту заново не слать», -- не срабатывал никогда, и карта
	// уходила клиенту каждый такт. Сработать могло только по совпадению, когда рнум прежней
	// комнаты случайно равен внуму новой: тогда наоборот, обновление карты терялось.
	if ((from_rnum == rnum) || (kNowhere == vnum)) {
		//добавил проверку если перемещаемся из неоткуда
		return;
	}

	if (blockReport()) {
		return;
	}

	const auto room_descriptor = std::make_shared<TableValue>();

	const auto exits = std::make_shared<TableValue>();
	const auto directions = world[rnum]->dir_option;
	std::string from_direction = "-";

	for (int i = 0; i < EDirection::kMaxDirNum; ++i) {
		if (directions[i]
			&& !EXIT_FLAGGED(directions[i], EExitFlag::kHidden)) {
			const static std::string direction_commands[EDirection::kMaxDirNum] = {"n", "e", "s", "w", "u", "d"};
			const auto to_rnum = directions[i]->to_room();
			if (to_rnum == from_rnum) {
				from_direction = direction_commands[i];
			}
			if (zone_table[world[to_rnum]->zone_rn].copy_from_zone > 0) {
				to_vnum = zone_table[world[to_rnum]->zone_rn].copy_from_zone * 100 + world[to_rnum]->vnum % 100;
			} else {
				to_vnum = GET_ROOM_VNUM(to_rnum);
			}
			if (kNowhere != to_vnum)    // Anton Gorev (2016-05-01): Some rooms has exits that  lead to nowhere. It is a workaround.
			{
				exits->add(std::make_shared<Variable>(direction_commands[i],
						std::make_shared<StringValue>(std::to_string(to_vnum))));
			}
		}
	}

	/* convert string date into client's encoding */
	// output might be more than input up to 4 times (in case of utf-8) plus NULL terminator.
	std::shared_ptr<char> room_name(new char[1 + 4 * strlen(world[rnum]->name)], std::default_delete<char[]>());
	descriptor()->string_to_client_encoding(world[rnum]->name, room_name.get());

	// output might be more than input up to 4 times (in case of utf-8) plus NULL terminator.
	std::shared_ptr<char>
		zone_name(new char[4 * zone_table[world[rnum]->zone_rn].name.size()], std::default_delete<char[]>());
	descriptor()->string_to_client_encoding(zone_table[world[rnum]->zone_rn].name.c_str(), zone_name.get());

	room_descriptor->add(std::make_shared<Variable>("VNUM", std::make_shared<StringValue>(std::to_string(vnum))));
	room_descriptor->add(std::make_shared<Variable>("NAME", std::make_shared<StringValue>(room_name.get())));
	room_descriptor->add(std::make_shared<Variable>("AREA", std::make_shared<StringValue>(zone_name.get())));
	room_descriptor->add(std::make_shared<Variable>("ZONE", std::make_shared<StringValue>(std::to_string(vnum / 100))));


	if (zone_table[world[from_rnum]->zone_rn].copy_from_zone > 0) {
		from_vnum = zone_table[world[from_rnum]->zone_rn].copy_from_zone * 100 + world[from_rnum]->vnum % 100;
	} else {
		from_vnum = GET_ROOM_VNUM(from_rnum);
	}

	if (from_vnum != kNowhere) {
		room_descriptor->add(std::make_shared<Variable>("FROM_ROOM",
				std::make_shared<StringValue>(std::to_string(from_vnum))));
	}

	if (from_direction != "-") {
		room_descriptor->add(std::make_shared<Variable>("FROM_DIRECTION",
				std::make_shared<StringValue>(from_direction)));
	}

	const auto stype = SECTOR_TYPE_BY_VALUE.find(world[rnum]->sector_type);
	if (stype != SECTOR_TYPE_BY_VALUE.end()) {
		room_descriptor->add(std::make_shared<Variable>("TERRAIN",
				std::make_shared<StringValue>(stype->second)));
	}

	room_descriptor->add(std::make_shared<Variable>("EXITS", exits));

	response = std::make_shared<Variable>(constants::ROOM, room_descriptor);
}

bool RoomReporter::blockReport() const {
	bool nomapper = true;
	const auto blind = (descriptor()->character->IsFlagged(EPrf::kBlindMode)) //В режиме слепого игрока карта недоступна
		|| (AFF_FLAGGED((descriptor()->character), EAffect::kBlind));  //Слепому карта не поможет!
	const auto cannot_see_in_dark = (is_dark(descriptor()->character->in_room) && !sight::CanSeeInDark(descriptor()->character.get()));
	if (descriptor()->character->in_room != kNowhere)
		nomapper = ROOM_FLAGGED(descriptor()->character->in_room, ERoomFlag::kNoMapper);
	const auto scriptwriter = descriptor()->character->IsFlagged(EPlrFlag::kScriptWriter); // скриптеру не шлем

	return blind || cannot_see_in_dark || scriptwriter || nomapper;
}

void GoldReporter::get(Variable::shared_ptr &response) {
	const auto gold = std::make_shared<TableValue>();

	const auto pocket_money = std::to_string(currencies::GetHand(*descriptor()->character, currencies::kGold));
	gold->add(std::make_shared<Variable>("POCKET",
			std::make_shared<StringValue>(pocket_money)));

	const auto bank_money = std::to_string(currencies::GetBank(*descriptor()->character, currencies::kGold));
	gold->add(std::make_shared<Variable>("BANK",
										 std::make_shared<StringValue>(bank_money)));

	response = std::make_shared<Variable>(constants::GOLD, gold);
}

void MaxHitReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_real_max_hit());
	response = std::make_shared<Variable>(constants::MAX_HIT,
										  std::make_shared<StringValue>(value));
}

void MaxMoveReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_real_max_move());
	response = std::make_shared<Variable>(constants::MAX_MOVE,
										  std::make_shared<StringValue>(value));
}

void MaxManaReporter::get(Variable::shared_ptr &response) {
	const auto max_mana = std::to_string(Mana(GetRealWis((descriptor()->character).get())));
	response = std::make_shared<Variable>("MAX_MANA",
										  std::make_shared<StringValue>(max_mana));
}

// Принятые в MSDP имена. Источники данных те же, что у STATE, MAX_HIT и MAX_MOVE --
// расходятся только имена, под которыми их спрашивают.
void HealthReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_hit());
	response = std::make_shared<Variable>(constants::HEALTH, std::make_shared<StringValue>(value));
}

void HealthMaxReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_real_max_hit());
	response = std::make_shared<Variable>(constants::HEALTH_MAX, std::make_shared<StringValue>(value));
}

void MovementReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_move());
	response = std::make_shared<Variable>(constants::MOVEMENT, std::make_shared<StringValue>(value));
}

void MovementMaxReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_real_max_move());
	response = std::make_shared<Variable>(constants::MOVEMENT_MAX, std::make_shared<StringValue>(value));
}

void ManaReporter::get(Variable::shared_ptr &response) {
	// Тому, кто маной не колдует, отвечать нечем: пустого ответа клиент и ждёт, это не ошибка
	// (см. molchanie репортёра в msdp_senders.cpp). Так же поступает и STATE -- он просто не
	// кладёт в таблицу поле CURRENT_MANA.
	if (!IS_MANA_CASTER(descriptor()->character)) {
		return;
	}
	const auto value = std::to_string(descriptor()->character->mem_queue.stored);
	response = std::make_shared<Variable>(constants::MANA, std::make_shared<StringValue>(value));
}

void ManaMaxReporter::get(Variable::shared_ptr &response) {
	if (!IS_MANA_CASTER(descriptor()->character)) {
		return;
	}
	const auto value = std::to_string(Mana(GetRealWis((descriptor()->character).get())));
	response = std::make_shared<Variable>(constants::MANA_MAX, std::make_shared<StringValue>(value));
}

void CharacterNameReporter::get(Variable::shared_ptr &response) {
	char buffer[kMaxInputLength] = {0};
	descriptor()->string_to_client_encoding(GET_NAME(descriptor()->character), buffer);
	response = std::make_shared<Variable>(constants::CHARACTER_NAME, std::make_shared<StringValue>(buffer));
}

void ServerIdReporter::get(Variable::shared_ptr &response) {
	// Имя мада латиницей: по нему клиентские скрипты отличают сервер, и перекодировать тут
	// нечего.
	response = std::make_shared<Variable>(constants::SERVER_ID, std::make_shared<StringValue>("Bylins"));
}

void ServerTimeReporter::get(Variable::shared_ptr &response) {
	const auto now = time(nullptr);
	char value[8] = {0};
	// localtime + strftime -- так время форматируют и в остальном коде (glory_misc.cpp). Через
	// localtime_r нельзя: это POSIX, и windows-сборки CI на нем падают.
	strftime(value, sizeof(value), "%H:%M", localtime(&now));
	response = std::make_shared<Variable>(constants::SERVER_TIME, std::make_shared<StringValue>(value));
}

void WorldTimeReporter::get(Variable::shared_ptr &response) {
	// Игровое время: у нас из суток значимы только часы.
	const auto value = std::to_string(time_info.hours);
	response = std::make_shared<Variable>(constants::WORLD_TIME, std::make_shared<StringValue>(value));
}

void AlignmentReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(alignment::GetAlignment(descriptor()->character.get()));
	response = std::make_shared<Variable>(constants::ALIGNMENT, std::make_shared<StringValue>(value));
}

void ExperienceTnlReporter::get(Variable::shared_ptr &response) {
	const auto ch = descriptor()->character.get();
	const auto value = std::to_string(experience::GetExpUntilNextLvl(ch, GetRealLevel(ch) + 1));
	response = std::make_shared<Variable>(constants::EXPERIENCE_TNL, std::make_shared<StringValue>(value));
}

void OpponentNameReporter::get(Variable::shared_ptr &response) {
	const auto enemy = descriptor()->character->GetEnemy();
	if (!enemy) {
		return;
	}
	char buffer[kMaxInputLength] = {0};
	descriptor()->string_to_client_encoding(GET_NAME(enemy), buffer);
	response = std::make_shared<Variable>(constants::OPPONENT_NAME, std::make_shared<StringValue>(buffer));
}

void OpponentLevelReporter::get(Variable::shared_ptr &response) {
	const auto enemy = descriptor()->character->GetEnemy();
	if (!enemy) {
		return;
	}
	const auto value = std::to_string(GetRealLevel(enemy));
	response = std::make_shared<Variable>(constants::OPPONENT_LEVEL, std::make_shared<StringValue>(value));
}

void OpponentHealthReporter::get(Variable::shared_ptr &response) {
	const auto enemy = descriptor()->character->GetEnemy();
	if (!enemy) {
		return;
	}
	// Процентами, а не в точных хитах, -- так же, как GROUP отдаёт жизнь согруппников. Точное
	// число было бы осведомлённостью, которой у игрока в бою нет.
	const auto value = std::to_string(posi_value(enemy->get_hit(), enemy->get_real_max_hit()) * 10);
	response = std::make_shared<Variable>(constants::OPPONENT_HEALTH, std::make_shared<StringValue>(value));
}

void OpponentHealthMaxReporter::get(Variable::shared_ptr &response) {
	const auto enemy = descriptor()->character->GetEnemy();
	if (!enemy) {
		return;
	}
	// Раз OPPONENT_HEALTH в процентах, максимум по договорённости -- сотня.
	response = std::make_shared<Variable>(constants::OPPONENT_HEALTH_MAX, std::make_shared<StringValue>("100"));
}

void LevelReporter::get(Variable::shared_ptr &response) {
	const auto level = std::to_string(GetRealLevel(descriptor()->character));
	response = std::make_shared<Variable>(constants::LEVEL,
										  std::make_shared<StringValue>(level));
}

void ExperienceReporter::get(Variable::shared_ptr &response) {
	const auto experience = std::to_string(descriptor()->character->get_exp());
	response = std::make_shared<Variable>(constants::EXPERIENCE,
										  std::make_shared<StringValue>(experience));
}

void StateReporter::get(Variable::shared_ptr &response) {
	const auto state = std::make_shared<TableValue>();

	const auto current_hp = std::to_string(descriptor()->character->get_hit());
	state->add(std::make_shared<Variable>("CURRENT_HP",
										  std::make_shared<StringValue>(current_hp)));
	const auto current_move = std::to_string(descriptor()->character->get_move());
	state->add(std::make_shared<Variable>("CURRENT_MOVE",
										  std::make_shared<StringValue>(current_move)));

	if (IS_MANA_CASTER(descriptor()->character)) {
		const auto current_mana = std::to_string(descriptor()->character->mem_queue.stored);
		state->add(std::make_shared<Variable>("CURRENT_MANA",
											  std::make_shared<StringValue>(current_mana)));
	}

	response = std::make_shared<Variable>(constants::STATE, state);
}

void GroupReporter::append_char(const std::shared_ptr<ArrayValue> &group,
								const CharData *ch,
								const CharData *character,
								const bool leader) {
	// issue #3666: член группы мог быть экстракчен (убит) в этом же пульсе, но ещё висит в
	// followers. in_room == kNowhere -- канон признак "готовится к удалению" (purged устарел).
	// Чтение статов такого = use-after-purge (SYSERR в get_wis). Пропускаем.
	if (!character || character->in_room == kNowhere) {
		return;
	}
	if (ch->IsFlagged(EPrf::kNoClones)
		&& character->IsNpc()
		&& (character->IsFlagged(EMobFlag::kClone)
			|| GET_MOB_VNUM(character) == kMobKeeper)) {
		return;
	}
	const auto member = std::make_shared<TableValue>();

	char buffer[kMaxInputLength] = {0};
	descriptor()->string_to_client_encoding(GET_NAME(character), buffer);
	member->add(std::make_shared<Variable>("NAME",
										   std::make_shared<StringValue>(buffer)));
	const auto hp_percents =
		std::to_string(posi_value(character->get_hit(), character->get_real_max_hit()) * 10);    // *10 to show percents
	member->add(std::make_shared<Variable>("HEALTH", std::make_shared<StringValue>(hp_percents)));

	const auto move_percents =
		std::to_string(posi_value(character->get_move(), character->get_real_max_move()) * 10);// *10 to show percents
	member->add(std::make_shared<Variable>("MOVE", std::make_shared<StringValue>(move_percents)));

	const bool same_room = ch->in_room == character->in_room;
	member->add(std::make_shared<Variable>("IS_HERE", std::make_shared<StringValue>(same_room ? "1" : "0")));

	const int memory = get_mem(character);
	member->add(std::make_shared<Variable>("MEM_TIME", std::make_shared<StringValue>(std::to_string(memory))));

	std::string affects;
	affects += AFF_FLAGGED(character, EAffect::kSanctuary)
			   ? "О"
			   : (AFF_FLAGGED(character, EAffect::kPrismaticAura) ? "П" : "");
	if (AFF_FLAGGED(character, EAffect::kWaterBreath)) {
		affects += "Д";
	}

	if (AFF_FLAGGED(character, EAffect::kInvisible)) {
		affects += "Н";
	}

	if (AFF_FLAGGED(character, EAffect::kSingleLight)
		|| AFF_FLAGGED(character, EAffect::kHolyLight)
		|| (GET_EQ(character, EEquipPos::kLight)
			&& GET_EQ(character, EEquipPos::kLight)->GetValue(ObjVal::EValueKey::kBurnHours))) {
		affects += "С";
	}

	if (AFF_FLAGGED(character, EAffect::kFly)) {
		affects += "Л";
	}

	if (!character->IsNpc() && mount::IsOnHorse(character)) {
		affects += "В";
	}

	if (character->IsNpc()
		&& IsCharmExpiring(character)) {
		affects += "Т";
	}

	descriptor()->string_to_client_encoding(affects.c_str(), buffer);
	member->add(std::make_shared<Variable>("AFFECTS", std::make_shared<StringValue>(buffer)));

	const auto leader_value = leader ? "leader" : (character->IsNpc() ? "npc" : "pc");
	member->add(std::make_shared<Variable>("ROLE", std::make_shared<StringValue>(leader_value)));

	char position[kMaxInputLength];
	sprinttype(static_cast<int>(character->GetPosition()), position_types, position);
	descriptor()->string_to_client_encoding(position, buffer);
	member->add(std::make_shared<Variable>("POSITION", std::make_shared<StringValue>(buffer)));

	group->add(member);
}

int GroupReporter::get_mem(const CharData *character) const {
	int result = 0;
	if (!character->IsNpc()
		&& ((!IS_MANA_CASTER(character) && !character->mem_queue.Empty())
			|| (IS_MANA_CASTER(character) && character->mem_queue.stored < Mana(GetRealWis(character))))) {
		auto div = CalcManaGain(character);
		if (div > 0) {
			if (!IS_MANA_CASTER(character)) {
				result = std::max(0, 1 + character->mem_queue.total - character->mem_queue.stored);
				result = result * 60 / div;
			} else {
				result = std::max(0, 1 + Mana(GetRealWis(character)) - character->mem_queue.stored);
				result = result / div;
			}
		} else {
			result = -1;
		}
	}

	return result;
}

void GroupReporter::get(Variable::shared_ptr &response) {
	/*
	format: array of tables of
	{
	"NAME" : <name>;
	"HEALTH" : <hit_percent>;
	"MOVE" : <move_percent>;
	"IS_HERE" : (1|0);
	"MEM_TIME" : <mem_time>;
	"AFFECTS" : affects;
	"ROLE" : (leader/pc/npc);
	"POSITION" : <position>
	}
	*/
	const auto group_descriptor = std::make_shared<ArrayValue>();
	const auto ch = descriptor()->character.get();
	// issue #3586: не раскрывать группу того, за кем персонаж просто следует.
	// Членство в группе -- это флаг kGroup (ставится и лидеру, и согруппникам,
	// см. group::perform_group), а не follow-отношение. Без этой проверки
	// заследовавшийся не-член получал полное состояние чужой группы. Гейт тот же,
	// что в group::print_list_group ("Но вы же не член группы!"). Не в группе --
	// отдаём пустой GROUP.
	if (ch && AFF_FLAGGED(ch, EAffect::kGroup)) {
		const auto master = ch->has_master() ? ch->get_master() : ch;
		append_char(group_descriptor, ch, master, true);
		for (auto *f : master->followers) {
			if (!AFF_FLAGGED(f, EAffect::kGroup)
				&& !(f->IsFlagged(EMobFlag::kCompanion))) {
				continue;
			}

			append_char(group_descriptor, ch, f, false);

			// followers of a ch
			if (!AFF_FLAGGED(f, EAffect::kGroup)) {
				continue;
			}

			for (auto *ff : f->followers) {
				if (!(ff->IsFlagged(EMobFlag::kCompanion))) {
					continue;
				}

				append_char(group_descriptor, ch, ff, false);
			}
		}
	}

	response = std::make_shared<Variable>(constants::GROUP, group_descriptor);
}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
