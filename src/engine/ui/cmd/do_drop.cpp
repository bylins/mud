#include "engine/ui/cmd/do_drop.h"
#include "engine/db/world_objects.h"
#include "gameplay/mechanics/auto_bag.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/clans/house.h"
#include "utils/utils_parse.h"
#include "gameplay/magic/magic.h"   // issue.obj-affects: RunObjAffectTrigger

#include "engine/entities/char_data.h"
#include "utils/grammar/declensions.h"
#include "gameplay/economics/currencies.h"
#include "engine/core/obj_handler.h"
#include "engine/core/target_resolver.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/fight/pk.h"
#include "engine/db/global_objects.h"
#include "utils/utils_string.h"

#include <charconv>
#include <vector>
#include <fmt/format.h>

extern ObjData::shared_ptr CreateCurrencyObj(long quantity);
extern ObjData::shared_ptr CreateCurrencyObj(long quantity, int currency_vnum);

void PerformDropGold(CharData *ch, int amount) {
	if (amount <= 0) {
		SendMsgToChar("Да, похоже вы слишком переиграли сегодня.\r\n", ch);
	} else if (currencies::GetHand(*ch, currencies::kGold) < amount) {
		SendMsgToChar("У вас нет такой суммы!\r\n", ch);
	} else {
		SetBattleLag(ch, 1);    // to prevent coin-bombing
		if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoItem)) {
			act("Неведомая сила помешала вам сделать это!",
				false, ch, nullptr, nullptr, kToChar);
			return;
		}
		//Находим сначала кучку в комнате
		int additional_amount = 0;
		for (auto it = world[ch->in_room]->contents.begin(); it != world[ch->in_room]->contents.end(); ) {
			auto existing_obj = *it;
			++it;
			if (existing_obj->get_type() == EObjType::kMoney && GET_OBJ_VAL(existing_obj, 1) == currencies::kGoldVnum) {
				//Запоминаем стоимость существующей кучки и удаляем ее
				additional_amount = GET_OBJ_VAL(existing_obj, 0);
				RemoveObjFromRoom(existing_obj);
				ExtractObjFromWorld(existing_obj);
			}
		}

		const auto obj = CreateCurrencyObj(amount + additional_amount);
		int result = drop_wtrigger(obj.get(), ch);

		if (!result) {
			ExtractObjFromWorld(obj.get());
			return;
		}

		// Если этот моб трупа не оставит, то не выводить сообщение иначе ужасно коряво смотрится в бою и в тригах
		if (!ch->IsNpc() || !ch->IsFlagged(EMobFlag::kCorpse)) {
			SendMsgToChar(ch, "Вы бросили %d %s на землю.\r\n",
						  amount, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(amount, grammar::ECase::kNom).c_str());
			mudlog(fmt::format("<{}> {{{}}} выбросил {} {} на землю.",
							   ch->get_name(), GET_ROOM_VNUM(ch->in_room), amount,
							   MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(amount, grammar::ECase::kNom)),
				   NRM, kLvlGreatGod, MONEY_LOG, true);
			act(fmt::format("$n бросил$g {} на землю.",
							MUD::Currency(currencies::kGoldVnum).GetObjName(amount, grammar::ECase::kAcc)),
				true, ch, nullptr, nullptr, kToRoom | kToArenaListen);
		}
		PlaceObjToRoom(obj.get(), ch->in_room);

		currencies::RemoveHand(*ch, currencies::kGold, amount);
	}
}

// issue.currency-storage: drop any objectable currency as a money pile (mirrors PerformDropGold,
// parametrised by the currency). do_get reads the object's val[1] and credits the right currency.
void PerformDropCurrency(CharData *ch, const currencies::CurrencyInfo &cur, int amount) {
	const int currency_vnum = cur.GetId();
	if (amount <= 0) {
		SendMsgToChar("Да, похоже вы слишком переиграли сегодня.\r\n", ch);
		return;
	}
	if (currencies::GetHand(*ch, currency_vnum) < amount) {
		SendMsgToChar("У вас нет такой суммы!\r\n", ch);
		return;
	}
	SetBattleLag(ch, 1);
	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoItem)) {
		act("Неведомая сила помешала вам сделать это!", false, ch, nullptr, nullptr, kToChar);
		return;
	}
	// Merge with an existing pile of the same currency already lying in the room.
	int additional_amount = 0;
	for (auto it = world[ch->in_room]->contents.begin(); it != world[ch->in_room]->contents.end(); ) {
		auto existing_obj = *it;
		++it;
		if (existing_obj->get_type() == EObjType::kMoney && GET_OBJ_VAL(existing_obj, 1) == currency_vnum) {
			additional_amount = GET_OBJ_VAL(existing_obj, 0);
			RemoveObjFromRoom(existing_obj);
			ExtractObjFromWorld(existing_obj);
		}
	}
	const auto obj = CreateCurrencyObj(amount + additional_amount, currency_vnum);
	if (!drop_wtrigger(obj.get(), ch)) {
		ExtractObjFromWorld(obj.get());
		return;
	}
	if (!ch->IsNpc() || !ch->IsFlagged(EMobFlag::kCorpse)) {
		SendMsgToChar(ch, "Вы бросили %d %s на землю.\r\n",
					  amount, cur.GetNameWithAmount(amount, grammar::ECase::kNom).c_str());
		mudlog(fmt::format("<{}> {{{}}} выбросил {} {} на землю.",
						   ch->get_name(), GET_ROOM_VNUM(ch->in_room), amount,
						   cur.GetNameWithAmount(amount, grammar::ECase::kNom)),
			   NRM, kLvlGreatGod, MONEY_LOG, true);
		act(fmt::format("$n бросил$g {} на землю.", cur.GetObjName(amount, grammar::ECase::kAcc)),
			true, ch, nullptr, nullptr, kToRoom | kToArenaListen);
	}
	PlaceObjToRoom(obj.get(), ch->in_room);
	currencies::RemoveHand(*ch, currency_vnum, amount);
}

void PerformDrop(CharData *ch, ObjData *obj, ObjData *source) {
	const auto room = ch->in_room;
	// Триггер может уничтожить вещь, переложить её, закрыть сумку или переместить персонажа.
	auto valid = [&]() {
		if (ch->purged() || ch->in_room != room || room < kFirstRoom || room > top_of_world
			|| obj->get_extracted_list()) {
			return false;
		}
		if (!source) {
			return obj->get_carried_by() == ch && !obj->get_in_obj();
		}
		return !source->get_extracted_list() && obj->get_in_obj() == source
			&& (source->get_carried_by() == ch || source->get_worn_by() == ch)
			&& source->get_type() == EObjType::kContainer
			&& !IS_SET(GET_OBJ_VAL(source, 1), EContainerFlag::kShutted)
			&& !ROOM_FLAGGED(room, ERoomFlag::kNoItem);
	};
	if (!valid() || !drop_otrigger(obj, ch, kOtrigDropInroom) || !valid()
		|| !bloody::handle_transfer(ch, nullptr, obj) || !drop_wtrigger(obj, ch) || !valid()) {
		return;
	}
	if (obj->has_flag(EObjFlag::kNodrop)) {
		act("Вы не можете бросить $o3!", false, ch, obj, nullptr, kToChar);
		return;
	}
	if (source) {
		act("Вы бросили $o3 из $O1.", false, ch, obj, source, kToChar);
		act("$n бросил$g $o3 из $O1.", true, ch, obj, source, kToRoom | kToArenaListen);
		RemoveObjFromObj(obj);
		if (!ch->IsNpc()) {
			ch->SetFlag(EPlrFlag::kCrashSave);
		}
	} else {
		act("Вы бросили $o3.", false, ch, obj, nullptr, kToChar);
		act("$n бросил$g $o3.", true, ch, obj, nullptr, kToRoom | kToArenaListen);
		RemoveObjFromChar(obj);
	}
	PlaceObjToRoom(obj, room);
	RunObjAffectTrigger(obj, ch, talents_actions::EActionTrigger::kDrop);
	if (!obj->get_extracted_list() && obj->get_in_room() == room) {
		CheckObjDecay(obj);
	}
}

namespace {
std::vector<ObjData::shared_ptr> SelectDropItems(CharData *ch, ObjData *first, std::string what, int mode, int amount) {
	// Сохраняем выбор до первого триггера: он может изменить и следующий элемент списка.
	std::vector<ObjData::shared_ptr> selected;
	int ordinal = mode == kFindIndiv ? get_number(what) : 1;
	if (ordinal < 1 || what.empty()) {
		return selected;
	}
	for (auto *obj = first; obj; obj = obj->get_next_content()) {
		if (obj->get_extracted_list() || !sight::CanSeeObj(ch, obj)) {
			continue;
		}
		if (mode != kFindAll && !isname(what, obj->get_aliases()) && !CHECK_CUSTOM_LABEL(what, obj, ch)) {
			continue;
		}
		if (ordinal > 1) {
			--ordinal;
			continue;
		}
		if (auto ref = world_objects.get_by_raw_ptr(obj)) {
			selected.push_back(ref);
			if (mode == kFindIndiv && --amount == 0) {
				break;
			}
		}
	}
	return selected;
}
}  // namespace

void DoDrop(CharData *ch, char *argument, int/* cmd*/, int /*subcmd*/) {
	std::string remains;
	auto what = utils::ExtractFirstArgumentLower(argument, remains);
	if (what.empty()) {
		SendMsgToChar("Что вы хотите бросить?\r\n", ch);
		return;
	}

	int amount = 1;
	const bool counted = is_number(what);
	if (counted) {
		if (std::from_chars(what.data(), what.data() + what.size(), amount).ec != std::errc{} || amount < 1) {
			SendMsgToChar("Укажите положительное количество предметов.\r\n", ch);
			return;
		}
		what = utils::ExtractFirstArgumentLower(remains, remains);
		if (what.empty()) {
			SendMsgToChar(fmt::format("Бросить {} чего?\r\n", amount), ch);
			return;
		}
	}

	// Сначала разбираем всю команду. Ошибка в «все из ...» не должна опустошить инвентарь.
	ObjData::shared_ptr source;
	if (!remains.empty()) {
		const auto from = utils::ExtractFirstArgumentLower(remains, remains);
		const auto name = utils::ExtractFirstArgumentLower(remains, remains);
		if ((from != "из" && from != "from") || name.empty() || !remains.empty()) {
			SendMsgToChar("Формат: бросить [количество] предмет [из сумки].\r\n", ch);
			return;
		}
		auto *bag = auto_bag::FindOpenBag(ch, name);
		if (!bag) {
			return;
		}
		source = world_objects.get_by_raw_ptr(bag);
		if (!source) {
			return;
		}
		if (ch->in_room < kFirstRoom || ch->in_room > top_of_world || ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoItem)) {
			SendMsgToChar("Неведомая сила помешала вам сделать это!\r\n", ch);
			return;
		}
	}

	if (counted && !source) {
		if (!str_cmp("coins", what) || !str_cmp("coin", what) || !str_cmp("кун", what) || !str_cmp("денег", what)) {
			if (MUD::Currency(currencies::kGoldVnum).IsObjectable()) {
				PerformDropGold(ch, amount);
			} else {
				SendMsgToChar("Эту валюту нельзя бросить на землю.\r\n", ch);
			}
			return;
		}
		if (const auto *cur = currencies::FindBySearch(what); cur && cur->IsObjectable()) {
			PerformDropCurrency(ch, *cur, amount);
			return;
		}
	}

	const auto mode = ParseAllPrefix(what);
	if (counted && mode != kFindIndiv) {
		SendMsgToChar("Укажите количество или «все».\r\n", ch);
		return;
	}
	if (mode == kFindAlldot && what.empty()) {
		SendMsgToChar("Укажите тип предметов после «все.».\r\n", ch);
		return;
	}

	auto *items = source ? source->get_contains() : ch->carrying;
	const auto selected = SelectDropItems(ch, items, what, mode, amount);
	if (selected.empty()) {
		if (source) {
			SendMsgToChar("В этой сумке нет подходящих вещей.\r\n", ch);
		} else if (mode == kFindAll) {
			SendMsgToChar("А у вас ничего и нет.\r\n", ch);
		} else if (counted && currencies::FindBySearch(what)) {
			SendMsgToChar("Эту валюту нельзя бросить на землю.\r\n", ch);
		} else {
			SendMsgToChar(fmt::format("У вас нет '{}'.\r\n", what), ch);
		}
		return;
	}

	const auto room = ch->in_room;
	for (const auto &obj : selected) {
		if (ch->purged() || ch->in_room != room) {
			break;
		}
		PerformDrop(ch, obj.get(), source.get());
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
