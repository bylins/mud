/**
 \file spell_locate_object.cpp - a part of the Bylins engine.
 \brief issue.spellhandlers: SpellLocateObject manual-cast handler (extracted from spells.cpp).
*/

#include <fmt/format.h>

#include <unordered_set>

#include "gameplay/handlers/spell_handlers.h"
#include "administration/privilege.h"
#include "utils/grammar/gender.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/fight/pk.h"
#include "engine/entities/char_data.h"
#include "engine/core/comm.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/spell_messages.h"
#include "gameplay/mechanics/depot.h"
#include "gameplay/clans/house.h"
#include "utils/utils.h"
#include "utils/backtrace.h"
#include "gameplay/communication/parcel.h"
#include "engine/core/utils_char_obj.inl"

namespace handlers {

int LocateObjects(CharData *ch, const std::string &name, int chance, int budget,
		const std::function<void(const std::string &, bool, bool)> &on_found) {
	const bool is_god = privilege::IsGod(ch);
	bool bloody_corpse = false;
	// matched -- предметы с таким именем, которые разрешено искать: по нулю совпадений
	// видно, что игрок ввёл бессмыслицу или опечатался. shown -- сколько реально показано.
	int matched = 0;
	std::unordered_set<long> depot_ids;
	std::unordered_set<long> parcel_ids;
	bool storages_collected = false;
	const auto locate = [&](const ObjData::shared_ptr &i) -> bool {
		bloody_corpse = false;

		// Сначала запреты. Запрещённое к поиску не считается совпадением, иначе заклинание
		// выдавало бы, что предмет с таким именем где-то существует.
		if (i->has_flag(EObjFlag::kNolocate) && i->get_carried_by() != ch) {
			// !локейт стаф может локейтить только имм или тот кто его держит
			return false;
		}

		if (SECT(i->get_in_room()) == ESector::kSecret) {
			return false;
		}

		// Предфильтр перед isname: тот разбирает строки посимвольно и на полном
		// списке предметов мира стоит ощутимо дороже поиска подстроки (issue #3924).
		if (!MayMatchName(name.c_str(), i->get_aliases()) || !isname(name, i->get_aliases())) {
			return false;
		}

		if (i->get_carried_by()) {
			const auto carried_by = i->get_carried_by();
			const auto carried_by_ptr = character_list.get_character_by_address(carried_by);

			if (!carried_by_ptr) {
				// Кору тут когда-то снимали, но вызов debug::coredump() убрали ещё в 2021-м,
				// а строчка про неё осталась врать. Печатаем стек -- он для того же и нужен.
				mudlog("SYSERR: Illegal carried_by ptr. Стек будет распечатан ниже",
					   BRF, kLvlImplementator, SYSLOG, true);
				debug::backtrace(runtime_config.logs(SYSLOG).handle());
				return false;
			}

			if (!ValidRnum(carried_by->in_room)) {
				mudlog(fmt::format("SYSERR: Illegal room {}, char {}. Стек будет распечатан ниже",
								   carried_by->in_room, carried_by->get_name()),
					   BRF, kLvlImplementator, SYSLOG, true);
				debug::backtrace(runtime_config.logs(SYSLOG).handle());
				return false;
			}

			if (SECT(carried_by->in_room) == ESector::kSecret || privilege::IsImmortal(carried_by)) {
				return false;
			}
		}

		// issue #3970: труп моба разыскивается свободно -- так проверяют, убит ли уже
		// хозяин зоны, и ничего, кроме этого, поиск не даёт. Труп игрока по-прежнему
		// виден только по кровавому следу: в нём лежат чужие вещи, и находить его
		// поиском -- это уже охота за добычей.
		if (!is_god && IS_CORPSE(i) && !IS_MOB_CORPSE(i)) {
			bloody_corpse = bloody::CatchBloodyCorpse(i.get());
			if (!bloody_corpse) {
				return false;
			}
		}

		++matched;

		// Шанс -- после имени: вероятность для каждого предмета та же, что была, а
		// совпадение уже учтено и неудачный бросок не выглядит бессмыслицей.
		if (!is_god && number(1, 100) > chance) {
			return false;
		}

		std::string where;

		if (i->get_carried_by()) {
			const auto carried_by = i->get_carried_by();
			const auto same_zone = world[ch->in_room]->zone_rn == world[carried_by->in_room]->zone_rn;
			if (!carried_by->IsNpc() || same_zone || bloody_corpse) {
				where = fmt::format("{} наход{}ся у {} в инвентаре.\r\n", i->get_short_description(),
									grammar::ObjPluralVerbEnding((i)->get_sex()), sight::PersonName(carried_by, ch, 1));
			} else {
				return false;
			}
		} else if (i->get_in_room() != kNowhere && i->get_in_room()) {
			const auto room = i->get_in_room();
			const auto same_zone = world[ch->in_room]->zone_rn == world[room]->zone_rn;
			if (same_zone) {
				// Имя комнаты бывает нулевым, а fmt на нуле бросает исключение
				where = fmt::format("{} наход{}ся в комнате '{}'\r\n",
									i->get_short_description(), grammar::ObjPluralVerbEnding((i)->get_sex()),
									world[room]->name ? world[room]->name : "");
			} else {
				return false;
			}
		} else if (i->get_in_obj()) {
			if (Clan::is_clan_chest(i->get_in_obj())) {
				// Содержимое сундуков дружин лежит в общем списке предметов, так что печатаем его
				// здесь же -- отдельный проход по сундукам всех дружин больше не нужен.
				const auto chest_room = i->get_in_obj()->get_in_room();
				const auto clan = chest_room != kNowhere ? Clan::GetClanByRoom(chest_room) : nullptr;
				where = fmt::format("{} наход{}ся в хранилище дружины '{}'.",
									i->get_short_description(), grammar::ObjPluralVerbEnding((i)->get_sex()),
									clan ? clan->GetAbbrev() : "");
				if (privilege::IsGrGod(ch)) {
					where += fmt::format(" Vnum предмета: {}", GET_OBJ_VNUM(i.get()));
				}
				where += "\r\n";
			} else {
				if (!privilege::IsGod(ch)) {
					if (i->get_in_obj()->get_carried_by()) {
						if (i->get_in_obj()->get_carried_by()->IsNpc() && i->has_flag(EObjFlag::kNolocate)) {
							return false;
						}
					}
					if (i->get_in_obj()->get_in_room() != kNowhere
						&& i->get_in_obj()->get_in_room()) {
						if (i->has_flag(EObjFlag::kNolocate) && !bloody_corpse) {
							return false;
						}
					}
					if (i->get_in_obj()->get_worn_by()) {
						const auto worn_by = i->get_in_obj()->get_worn_by();
						if (worn_by->IsNpc() && i->has_flag(EObjFlag::kNolocate) && !bloody_corpse) {
							return false;
						}
					}
					// Остальные три ветки показывают только свою зону: вещь в чужой комнате, у
					// чужого моба или надетую на нём заклинание просто не печатает. Ветка
					// контейнера этого не делала, а места она не называет вовсе -- только вид
					// контейнера ("находится в каменной чаше"). Каменных чаш в мире пять, из них
					// две в одной зоне, так что игрок шёл смотреть не в ту и находил её пустой.
					// Зону контейнера берём там же, где он лежит: в комнате, в руках или надет.
					const auto *container = i->get_in_obj();
					const auto *holder = container->get_carried_by() ? container->get_carried_by()
																	 : container->get_worn_by();
					bool same_zone = false;
					if (holder) {
						// Игрока, как и в ветке "в инвентаре", показываем из любой зоны.
						same_zone = !holder->IsNpc()
							|| (holder->in_room != kNowhere
								&& world[ch->in_room]->zone_rn == world[holder->in_room]->zone_rn);
					} else if (container->get_in_room() != kNowhere && container->get_in_room()) {
						same_zone = world[ch->in_room]->zone_rn == world[container->get_in_room()]->zone_rn;
					}
					if (!same_zone) {
						return false;
					}
				}
				where = fmt::format("{} наход{}ся в {}.\r\n",
									i->get_short_description(),
									grammar::ObjPluralVerbEnding((i)->get_sex()),
									i->get_in_obj()->get_PName(grammar::ECase::kPre));
			}
		} else if (i->get_worn_by()) {
			const auto worn_by = i->get_worn_by();
			const auto same_zone = world[ch->in_room]->zone_rn == world[worn_by->in_room]->zone_rn;
			if (!worn_by->IsNpc() || same_zone || bloody_corpse) {
				where = fmt::format("{} надет{} на {}.\r\n", i->get_short_description(),
									grammar::ObjSexEnding((i)->get_sex(), 6), sight::PersonName(worn_by, ch, 3));
			} else {
				return false;
			}
		} else {
			// Ни владельца, ни места: вещь лежит в персональном хранилище или на почте. Оба
			// списка собираем один раз на каст, при первой такой вещи, -- раньше на каждую
			// перебирались все хранилища и вся почта, да ещё с повторным броском шанса.
			if (!storages_collected) {
				Depot::CollectOnlineObjIds(depot_ids);
				Parcel::CollectObjIds(parcel_ids);
				storages_collected = true;
			}
			if (depot_ids.contains(i->get_uid())) {
				where = fmt::format("{} наход{}ся у кого-то в персональном хранилище.\r\n",
									i->get_short_description(), grammar::ObjPluralVerbEnding((i)->get_sex()));
			} else if (parcel_ids.contains(i->get_uid())) {
				where = fmt::format("{} наход{}ся у почтового голубя в инвентаре.\r\n",
									i->get_short_description(), grammar::ObjPluralVerbEnding((i)->get_sex()));
			} else {
				where = fmt::format("Местоположение {} неопределимо.\r\n", OBJN(i.get(), ch, grammar::ECase::kGen));
			}
		}
		on_found(where, IS_CORPSE(i), bloody_corpse);
		return true;
	};
	world_objects.find_if_and_dec_number(locate, budget);
	return matched;
}

EStageResult SpellLocateObject(ActionContext &ctx) {
	auto *ch = ctx.caster();
	const int budget = privilege::IsGod(ch) ? 300 : abs(ctx.level);
	const int chance = 40 + std::max((GetRealInt(ch) - 25) * 2, 0);
	int shown = 0;
	const int matched = LocateObjects(ch, cast_argument, chance, budget,
			[&](const std::string &message, bool, bool) {
				SendMsgToChar(message, ch);
				++shown;
			});
	if (matched == 0) {
		// Такого предмета нет вовсе -- опечатка или бессмыслица.
		SendMsgToChar("Тяжеловато найти цель вашего заклинания!\r\n", ch);
	} else if (shown == 0) {
		// "nothing felt" on kLocateObject's sheaf as kCustomMsgOne.
		SendMsgToChar(MUD::SpellMessages().GetMessage(
				ESpell::kLocateObject, ESpellMsg::kCustomMsgOne) + "\r\n", ch);
	}
	return EStageResult::kSuccess;
}

}  // namespace handlers

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
