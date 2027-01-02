#include "engine/ui/cmd/do_drop.h"
#include "engine/db/world_objects.h"
#include "gameplay/mechanics/auto_bag.h"
#include "gameplay/magic/magic.h"   // issue.obj-affects: RunObjAffectTrigger

#include "engine/entities/char_data.h"
#include "gameplay/economics/currencies.h"
#include "engine/core/obj_handler.h"
#include "engine/core/target_resolver.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/fight/pk.h"
#include "engine/db/global_objects.h"
#include "utils/utils_string.h"

#include <fmt/format.h>

extern ObjData::shared_ptr CreateCurrencyObj(long quantity);
extern ObjData::shared_ptr CreateCurrencyObj(long quantity, int currency_vnum);

void PerformDropGold(CharData* ch, int amount, const msdp::BattleShares& shares)
{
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
			if (existing_obj->get_type() == EObjType::kMoney
				&& existing_obj->GetValue(ObjVal::EValueKey::kCurrency) == currencies::kGoldVnum) {
				//Запоминаем стоимость существующей кучки и удаляем ее
				additional_amount = existing_obj->GetValue(ObjVal::EValueKey::kMoneyAmount);
				RemoveObjFromRoom(existing_obj);
				ExtractObjFromWorld(existing_obj);
			}
		}

		const auto obj = CreateCurrencyObj(amount + additional_amount);
		// У общей кучи нет однозначной связи с боем. Старые монеты нельзя засчитать победителю.
		if (!additional_amount && !shares.empty())
		{
			obj->battle_shares = std::make_shared<msdp::BattleShares>(shares);
		}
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
		if (existing_obj->get_type() == EObjType::kMoney
			&& existing_obj->GetValue(ObjVal::EValueKey::kCurrency) == currency_vnum) {
			additional_amount = existing_obj->GetValue(ObjVal::EValueKey::kMoneyAmount);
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

bool PerformDrop(CharData *ch, ObjData *obj, ObjData *source) {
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
		return obj->get_in_obj() == source && auto_bag::IsOpenBagOf(ch, source)
			&& !ROOM_FLAGGED(room, ERoomFlag::kNoItem);
	};
	if (!valid() || !drop_otrigger(obj, ch, kOtrigDropInroom) || !valid()
		|| !bloody::handle_transfer(ch, nullptr, obj) || !drop_wtrigger(obj, ch) || !valid()) {
		return false;
	}
	if (obj->has_flag(EObjFlag::kNodrop)) {
		act("Вы не можете бросить $o3!", false, ch, obj, nullptr, kToChar);
		return false;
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
	return true;
}

void DoDrop(CharData *ch, char *argument, int/* cmd*/, int /*subcmd*/) {
	std::string remains;
	ItemSelection request;
	if (!request.Parse(ch, argument, remains)) {
		return;
	}
	const auto &what = request.name;
	const int amount = request.amount;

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

	if (amount && !source) {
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

	auto *items = source ? source->get_contains() : ch->carrying;
	const auto selected = request.Collect(ch, items);
	if (selected.empty()) {
		if (source) {
			SendMsgToChar("В этой сумке нет подходящих вещей.\r\n", ch);
		} else if (request.mode == kFindAll) {
			SendMsgToChar("А у вас ничего и нет.\r\n", ch);
		} else if (amount && currencies::FindBySearch(what)) {
			SendMsgToChar("Эту валюту нельзя бросить на землю.\r\n", ch);
		} else {
			SendMsgToChar(fmt::format("У вас нет '{}'.\r\n", what), ch);
		}
		return;
	}

	const auto room = ch->in_room;
	int done = 0;
	for (const auto &obj : selected) {
		if (ch->purged() || ch->in_room != room) {
			break;
		}
		if (PerformDrop(ch, obj.get(), source.get())) {
			++done;
		}
	}
	if (source) {
		auto_bag::ReportBatch(ch, "Брошено", selected.size(), done);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
