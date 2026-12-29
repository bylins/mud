#include <charconv>

#include "gameplay/mechanics/depot.h"
#include "gameplay/magic/magic.h"   // issue.obj-affects: RunObjAffectTrigger
#include "gameplay/mechanics/sight.h"
#include "engine/entities/char_data.h"
#include "gameplay/fight/pk.h"
#include "engine/core/obj_handler.h"
#include "engine/core/target_resolver.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/mechanics/auto_bag.h"
#include "engine/ui/cmd/do_get.h"

#include "gameplay/clans/house.h"
#include "engine/core/utils_char_obj.inl"
#include "gameplay/economics/currencies.h"
#include "engine/db/global_objects.h"
#include "gameplay/mechanics/groups.h"
#include "engine/db/world_objects.h"

#include <fmt/format.h>

extern bool CanTakeObj(CharData *ch, ObjData *obj);
extern const char *sight::find_exdesc(const char *word, const std::vector<ExtraDescription> &list);

/// считаем сколько у ch в группе еще игроков (не мобов)
int other_pc_in_group(CharData *ch) {
	int num = 0;
	CharData *k = ch->has_master() ? ch->get_master() : ch;
	for (auto *f : k->followers) {
		if (AFF_FLAGGED(f, EAffect::kGroup)
			&& !f->IsNpc()
			&& f->in_room == ch->in_room) {
			++num;
		}
	}
	return num;
}

void split_or_clan_tax(CharData *ch, long amount) {
	if (AFF_FLAGGED(ch, EAffect::kGroup) && (other_pc_in_group(ch) > 0) &&
		ch->IsFlagged(EPrf::kAutosplit)) {
		std::string share = std::to_string(amount);
		group::do_split(ch, share.data(), 0, 0);
	} else {
		long tax = ClanSystem::do_gold_tax(ch, amount);
		currencies::RemoveHand(*ch, currencies::kGold, tax);
	}
}

void get_check_money(CharData *ch, ObjData *obj, ObjData *cont) {

	if (system_obj::is_purse(obj) && obj->GetValue(ObjVal::EValueKey::kPurseOwner) == ch->get_uid()) {
		system_obj::process_open_purse(ch, obj);
		return;
	}

	if (obj->get_type() != EObjType::kMoney) {
		return;
	}
	const int value = obj->GetValue(ObjVal::EValueKey::kMoneyAmount);
	const int curr_type = obj->GetValue(ObjVal::EValueKey::kCurrency);
	if (value <= 0) {
		return;
	}

	const auto &money_cur = MUD::Currency(curr_type);
	if (money_cur.GetId() >= 0 && money_cur.GetTextId() != currencies::kGold) {
		// Не-золотая валюта (напр. событийная): зачисляем; force_split - делим всегда.
		SendMsgToChar(fmt::format("Это составило {} {}.\r\n", value, money_cur.GetNameWithAmount(value, grammar::ECase::kAcc).c_str()), ch);
		currencies::AddHand(*ch, curr_type, value);
		if (money_cur.ForceSplit() && AFF_FLAGGED(ch, EAffect::kGroup) && other_pc_in_group(ch) > 0) {
			std::string share = std::to_string(value);
			group::do_split(ch, share.data(), 0, 0, curr_type);
		}
		ExtractObjFromWorld(obj);
		return;
	}

	SendMsgToChar(fmt::format("Это составило {} {}.\r\n", value, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kAcc).c_str()), ch);
	if (InTestZone(ch)) {
		ExtractObjFromWorld(obj);
		return;
	}
	// все, что делится на группу - идет через налог (из кошельков не делится)
	if (AFF_FLAGGED(ch, EAffect::kGroup) && other_pc_in_group(ch) > 0 &&
		ch->IsFlagged(EPrf::kAutosplit) && (!cont || !system_obj::is_purse(cont))) {
		// добавляем бабло, пишем в лог, клан-налог снимаем
		// только по факту деления на группу в do_split()
		currencies::AddHand(*ch, currencies::kGold, value);
		mudlog(fmt::format("<{}> {{{}}} заработал {} {} в группе.", ch->get_name().c_str(), GET_ROOM_VNUM(ch->in_room), value, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str()), NRM, kLvlGreatGod, MONEY_LOG, true);
		std::string share = std::to_string(value);
		group::do_split(ch, share.data(), 0, 0);
	} else if (cont && system_obj::is_purse(cont)) {
		// лут кошелька с баблом
		// налогом не облагается, т.к. уже все уплочено
		// на данном этапе cont уже не содержит владельца
		mudlog(fmt::format("{} взял деньги из кошелька: {}  {}.", ch->get_name().c_str(), value, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str()), NRM, kLvlGreatGod, MONEY_LOG, true);
		currencies::AddHand(*ch, currencies::kGold, value);
	} else if ((cont && IS_MOB_CORPSE(cont)) || GET_OBJ_VNUM(obj) != -1) {
		// лут из трупа моба или из предметов-денег с внумом
		// (предметы-награды в зонах) - снимаем клан-налог
		mudlog(fmt::format("{} заработал {}  {}.", ch->get_name().c_str(), value, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str()), NRM, kLvlGreatGod, MONEY_LOG, true);
		currencies::AddHand(*ch, currencies::kGold, value - ClanSystem::do_gold_tax(ch, value), false, true);
	} else {
		mudlog(fmt::format("<{}> {{{}}} как-то получил {}  {}.", ch->get_name().c_str(), GET_ROOM_VNUM(ch->in_room), value, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str()), NRM, kLvlGreatGod, MONEY_LOG, true);
		currencies::AddHand(*ch, currencies::kGold, value);
	}
	RemoveObjFromChar(obj);
	ExtractObjFromWorld(obj);
}

// return 0 - чтобы словить невозможность взять из клан-сундука,
// иначе при вз все сун будет спам на каждый предмет, мол низя
bool perform_get_from_container(CharData *ch, ObjData *obj, ObjData *cont, int mode, const char *target) {
	if (IS_CORPSE(cont) && cont->get_in_room() == ch->in_room
		&& auto_bag::TryPickup(ch, obj, cont, target) != auto_bag::Pickup::kInventory) {
		return true;
	}
	if (!bloody::handle_transfer(nullptr, ch, obj))
		return false;
	if ((mode == EFind::kObjInventory || mode == EFind::kObjRoom || mode == EFind::kObjEquip) && CanTakeObj(ch, obj)
		&& get_otrigger(obj, ch)) {
		// если берем из клан-сундука
		if (Clan::is_clan_chest(cont)) {
			if (!Clan::TakeChest(ch, obj, cont)) {
				return false;
			}
			return true;
		}
		// клан-хранилище ингров
		if (ClanSystem::is_ingr_chest(cont)) {
			if (!Clan::take_ingr_chest(ch, obj, cont)) {
				return false;
			}
			return true;
		}
		RemoveObjFromObj(obj);
		PlaceObjToInventory(obj, ch);
		if (obj->get_carried_by() == ch) {
			if (bloody::is_bloody(obj)) {
				act("Вы взяли $o3 из $O1, испачкав свои руки кровью!", false, ch, obj, cont, kToChar);
				act("$n взял$g $o3 из $O1, испачкав руки кровью.", true, ch, obj, cont, kToRoom | kToArenaListen);
			} else {
				act("Вы взяли $o3 из $O1.", false, ch, obj, cont, kToChar);
				act("$n взял$g $o3 из $O1.", true, ch, obj, cont, kToRoom | kToArenaListen);
			}
			get_check_money(ch, obj, cont);
		}
	}
	return true;
}

// *\param autoloot - true только при взятии шмоток из трупа в режиме автограбежа
static void GetFromContainerTo(CharData *ch, ObjData *cont, char *local_arg, int mode, int amount, bool autoloot,
								const char *target) {
	if (target && *target && (!IS_CORPSE(cont) || cont->get_in_room() != ch->in_room)) {
		SendMsgToChar("Напрямую в сумку можно брать только с земли или из трупа.\r\n", ch);
		return;
	}
	if (Depot::is_depot(cont)) {
		Depot::take_depot(ch, local_arg, amount);
		return;
	}

	ObjData *obj, *next_obj;
	int obj_dotmode, found = 0;
	int selected = 0, taken = 0;
	auto take = [&](ObjData *item) {
		const auto ref = world_objects.get_by_raw_ptr(item);
		++selected;
		const bool proceed = perform_get_from_container(ch, item, cont, mode, target);
		// Возвращаемое значение управляет продолжением цикла, а не успехом подбора.
		if (proceed && ref && ref->get_in_obj() != cont) {
			++taken;
		}
		return proceed;
	};

	obj_dotmode = ParseAllPrefix(local_arg);
	if (IS_SET(cont->GetValue(ObjVal::EValueKey::kContainerFlags), (EContainerFlag::kShutted)))
		act("$o закрыт$A.", false, ch, cont, nullptr, kToChar);
	else if (obj_dotmode == kFindIndiv) {
		if (!(obj = get_obj_in_list_vis(ch, local_arg, cont->get_contains()))) {
			act(fmt::format("Вы не видите '{}' в $o5.", local_arg), false, ch, cont, nullptr, kToChar);
		} else {
			ObjData *obj_next;
			while (obj && amount--) {
				obj_next = obj->get_next_content();
				if (!take(obj))
					return;
				obj = get_obj_in_list_vis(ch, local_arg, obj_next);
			}
		}
	} else {
		if (obj_dotmode == kFindAlldot && !*local_arg) {
			SendMsgToChar("Взять что \"все\"?\r\n", ch);
			return;
		}
		for (obj = cont->get_contains(); obj; obj = next_obj) {
			next_obj = obj->get_next_content();
			if (sight::CanSeeObj(ch, obj)
				&& (obj_dotmode == kFindAll
					|| isname(local_arg, obj->get_aliases())
					|| CHECK_CUSTOM_LABEL(local_arg, obj, ch))) {
				if (autoloot
					&& (obj->get_type() == EObjType::kMagicIngredient
						|| obj->get_type() == EObjType::kMagicComponent)
					&& ch->IsFlagged(EPrf::kNoIngrLoot)) {
					continue;
				}
				found = 1;
				if (!take(obj)) {
					return;
				}
			}
		}
		if (!found) {
			if (obj_dotmode == kFindAll)
				act("$o пуст$A.", false, ch, cont, nullptr, kToChar);
			else {
				act(fmt::format("Вы не видите ничего похожего на '{}' в $o5.", local_arg), false, ch, cont, nullptr, kToChar);
			}
		}
	}
	auto_bag::ReportBatch(ch, "Взято", selected, taken);
}

void get_from_container(CharData *ch, ObjData *cont, char *local_arg, int mode, int amount, bool autoloot) {
	GetFromContainerTo(ch, cont, local_arg, mode, amount, autoloot, nullptr);
}

int perform_get_from_room(CharData *ch, ObjData *obj, const char *target) {
	const auto pickup = auto_bag::TryPickup(ch, obj, nullptr, target);
	if (pickup != auto_bag::Pickup::kInventory) {
		return pickup == auto_bag::Pickup::kStored;
	}
	if (CanTakeObj(ch, obj) && get_otrigger(obj, ch) && bloody::handle_transfer(nullptr, ch, obj)) {
		RemoveObjFromRoom(obj);
		if (ch->IsNpc() && !obj->has_flag(EObjFlag::kTicktimer)) { 
			world_objects.decay_manager().remove(obj);
			// remove() забывает и свежесть содержимого; она портится и у моба в инвентаре.
			world_objects.decay_manager().register_perishable(obj);
		}
		PlaceObjToInventory(obj, ch);
		RunObjAffectTrigger(obj, ch, talents_actions::EActionTrigger::kGet);   // issue.obj-affects
		if (obj->get_carried_by() == ch) {
			if (bloody::is_bloody(obj)) {
				act("Вы подняли $o3, испачкав свои руки кровью!",
					false, ch, obj, nullptr, kToChar);
				act("$n поднял$g $o3, испачкав руки кровью.",
					true, ch, obj, nullptr, kToRoom | kToArenaListen);
			} else {
				act("Вы подняли $o3.", false, ch, obj, nullptr, kToChar);
				act("$n поднял$g $o3.", true, ch, obj, nullptr, kToRoom | kToArenaListen);
			}
			get_check_money(ch, obj, nullptr);
			return (1);
		}
	}
	return (0);
}

void get_from_room(CharData *ch, char *local_arg, int howmany, const char *target) {
	ObjData *obj;
	int dotmode;
	bool found = false;
	int selected = 0, taken = 0;

	// Are they trying to take something in a room extra description?
	if (sight::find_exdesc(local_arg, world[ch->in_room]->ex_description) != nullptr) {
		SendMsgToChar("Вы не можете это взять.\r\n", ch);
		return;
	}

	dotmode = ParseAllPrefix(local_arg);

	if (dotmode == kFindIndiv) {
		if (!(obj = get_obj_in_list_vis(ch, local_arg, world[ch->in_room]->contents))) {
			SendMsgToChar(fmt::format("Вы не видите здесь '{}'.\r\n", local_arg), ch);
		} else {
			// Предметы на полу хранятся в списке комнаты. После срабатывания
			// триггера нельзя продолжать подбор уже в другой комнате.
			const auto room = ch->in_room;
			selected = howmany;
			while (obj && howmany-- > 0) {
				if (!perform_get_from_room(ch, obj, target)) {
					break;
				}
				++taken;
				if (howmany == 0 || ch->purged() || room != ch->in_room) {
					break;
				}
				obj = get_obj_in_list_vis(ch, local_arg, world[ch->in_room]->contents);
			}
		}
	} else {
		if (dotmode == kFindAlldot && !*local_arg) {
			SendMsgToChar("Взять что \"все\"?\r\n", ch);
			return;
		}
		const auto room = ch->in_room;
		for (auto it = world[room]->contents.begin(); it != world[room]->contents.end(); ) {
			auto obj = *it; ++it;
			if (sight::CanSeeObj(ch, obj)
				&& (dotmode == kFindAll
					|| isname(local_arg, obj->get_aliases())
					|| CHECK_CUSTOM_LABEL(local_arg, obj, ch))) {
				found = true;
				++selected;
				taken += perform_get_from_room(ch, obj, target);
				if (ch->purged() || ch->in_room != room) {
					return;
				}
			}
		}
		if (!found) {
			if (dotmode == kFindAll) {
				SendMsgToChar("Похоже, здесь ничего нет.\r\n", ch);
			} else {
				SendMsgToChar(fmt::format("Вы не нашли здесь '{}'.\r\n", local_arg), ch);
			}
		}
	}
	auto_bag::ReportBatch(ch, "Поднято", selected, taken);
}

void do_get(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	char arg1[kMaxInputLength], arg2[kMaxInputLength], arg3[kMaxInputLength];
	char arg4[kMaxInputLength], arg5[kMaxInputLength];
	int where_bits = EFind::kObjInventory | EFind::kObjEquip | EFind::kObjRoom;
	int cont_dotmode, found = 0, mode, amount = 1;
	ObjData *cont;
	CharData *tmp_char;

	argument = two_arguments(argument, arg1, arg2);
	argument = two_arguments(argument, arg3, arg4);
	argument = one_argument(argument, arg5);
	const bool counted = is_number(arg1) && *arg2;
	char *theobj = counted ? arg2 : arg1;
	char *thecont = counted ? arg3 : arg2;
	char *theplace = counted ? arg4 : arg3;
	if (!*theobj) {
		SendMsgToChar("Что вы хотите взять?\r\n", ch);
		return;
	}
	if (counted && (std::from_chars(arg1, arg1 + strlen(arg1), amount).ec != std::errc{} || amount < 1)) {
		SendMsgToChar("Укажите положительное количество предметов.\r\n", ch);
		return;
	}
	// Без «в» действует настройка автосумки. «в руки» обходит ее на один раз.
	auto into = [](const char *word) { return !strcmp(word, "в") || !strcmp(word, "into"); };
	const char *target = nullptr;
	if (into(thecont) || into(theplace)) {
		const bool room = into(thecont);
		target = room ? theplace : (counted ? arg5 : arg4);
		if (!*target || *argument || (!counted && *arg5) || (room && *(counted ? arg5 : arg4))) {
			SendMsgToChar("Формат: взять [количество] предмет [труп] в сумку|руки.\r\n", ch);
			return;
		}
		if (!strcmp(target, "руки") || !strcmp(target, "inventory")) {
			target = "";
		} else if (ch->IsNpc() || !auto_bag::FindOpenBag(ch, target)) {
			return;
		}
		if (room) {
			*thecont = '\0';
		} else {
			*theplace = '\0';
		}
	}

	if (IsInventoryFull(ch)
		&& (target ? !*target : (ch->IsNpc() || ch->player_specials->auto_bag_label.empty()))) {
		SendMsgToChar("У вас заняты руки!\r\n", ch);
	} else if (!*thecont || isname(thecont, "земля комната ground room")) {
		get_from_room(ch, theobj, amount, target);
	} else if (!*theplace && isname(thecont, "инвентарь экипировка inventory equipment")) {
		SendMsgToChar("Вы уже подобрали этот предмет!\r\n", ch);
	} else {
		if (isname(theplace, "земля комната room ground"))
			where_bits = EFind::kObjRoom;
		else if (isname(theplace, "инвентарь inventory"))
			where_bits = EFind::kObjInventory;
		else if (isname(theplace, "экипировка equipment"))
			where_bits = EFind::kObjEquip;

		cont_dotmode = ParseAllPrefix(thecont);
		if (cont_dotmode == kFindIndiv) {
			mode = generic_find(thecont, where_bits, ch, &tmp_char, &cont);
			if (!cont) {
				SendMsgToChar(fmt::format("Вы не видите '{}'.\r\n", thecont), ch);
			} else if (cont->get_type() != EObjType::kContainer) {
				act("$o - не контейнер.", false, ch, cont, nullptr, kToChar);
			} else {
				GetFromContainerTo(ch, cont, theobj, mode, amount, false, target);
			}
		} else {
			if (cont_dotmode == kFindAlldot
				&& !*thecont) {
				SendMsgToChar("Взять из чего \"всего\"?\r\n", ch);
				return;
			}
			for (cont = ch->carrying; cont && IS_SET(where_bits, EFind::kObjInventory); cont = cont->get_next_content()) {
				if (sight::CanSeeObj(ch, cont)
					&& (cont_dotmode == kFindAll
						|| isname(thecont, cont->get_aliases())
						|| CHECK_CUSTOM_LABEL(thecont, cont, ch))) {
					if (cont->get_type() == EObjType::kContainer) {
						found = 1;
						GetFromContainerTo(ch, cont, theobj, EFind::kObjInventory, amount, false, target);
					} else if (cont_dotmode == kFindAlldot) {
						found = 1;
						act("$o - не контейнер.", false, ch, cont, nullptr, kToChar);
					}
				}
			}
			if (IS_SET(where_bits, EFind::kObjRoom)) for (auto cont : world[ch->in_room]->contents) {
				if (sight::CanSeeObj(ch, cont)
					&& (cont_dotmode == kFindAll
						|| isname(thecont, cont->get_aliases())
						|| CHECK_CUSTOM_LABEL(thecont, cont, ch))) {
					if (cont->get_type() == EObjType::kContainer) {
						GetFromContainerTo(ch, cont, theobj, EFind::kObjRoom, amount, false, target);
						found = 1;
					} else if (cont_dotmode == kFindAlldot) {
						act("$o - не контейнер.", false, ch, cont, nullptr, kToChar);
						found = 1;
					}
				}
			}
			if (!found) {
				if (cont_dotmode == kFindAll) {
					SendMsgToChar("Вы не смогли найти ни одного контейнера.\r\n", ch);
				} else {
					SendMsgToChar(fmt::format("Вы что-то не видите здесь '{}'.\r\n", thecont), ch);
				}
			}
		}
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
