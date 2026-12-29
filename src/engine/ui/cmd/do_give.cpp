#include "engine/ui/cmd/do_give.h"

#include "engine/entities/char_data.h"
#include "administration/privilege.h"
#include "engine/core/obj_handler.h"
#include "engine/db/world_characters.h"
#include "gameplay/mechanics/auto_bag.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/mechanics/named_stuff.h"
#include "utils/grammar/declensions.h"
#include "gameplay/mechanics/minions.h"
#include "engine/db/world_objects.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/fight/pk.h"
#include "gameplay/clans/house.h"
#include "engine/core/utils_char_obj.inl"
#include "engine/core/target_resolver.h"
#include "engine/db/global_objects.h"
#include "utils/utils_string.h"

#include <fmt/format.h>

extern void get_check_money(CharData *ch, ObjData *obj, ObjData *cont);
extern void split_or_clan_tax(CharData *ch, long amount);

namespace {

// Строка о передаче валюты в денежный лог (#4055). Имплементатор свою казну не тратит: его «дать»
// создаёт валюту из ничего, и это пишется отдельной строкой, чтобы не выглядело обычной передачей.
// Передача между игроками пишется для любой валюты, а не только для кун.
void LogGiveCurrency(CharData *ch, CharData *vict, const currencies::CurrencyInfo &currency, int amount) {
	const std::string money = fmt::format("{} {}", amount, currency.GetNameWithAmount(amount, grammar::ECase::kAcc));
	if (!ch->IsNpc() && privilege::IsImpl(ch)) {
		mudlog(fmt::format("<{}> {{{}}} создал {} и передал {}.",
						   ch->get_name(), GET_ROOM_VNUM(ch->in_room), money, GET_PAD(vict, 2)),
			   NRM, kLvlGreatGod, MONEY_LOG, true);
	} else if (!ch->IsNpc() && !vict->IsNpc()) {
		mudlog(fmt::format("<{}> {{{}}} передал {} при личной встрече c {}.",
						   ch->get_name(), GET_ROOM_VNUM(ch->in_room), money, GET_PAD(vict, 4)),
			   NRM, kLvlGreatGod, MONEY_LOG, true);
	}
}

} // namespace

bool perform_give(CharData *ch, CharData *vict, ObjData *obj, ObjData *source) {
	const auto room = ch->in_room;
	auto valid = [&]() {
		if (ch->purged() || vict->purged() || ch->in_room != room || vict->in_room != room
			|| obj->get_extracted_list()) {
			return false;
		}
		return source ? obj->get_in_obj() == source && auto_bag::IsOpenBagOf(ch, source)
					  : obj->get_carried_by() == ch && !obj->get_in_obj();
	};
	if (!valid()) {
		return false;
	}
	if (!bloody::handle_transfer(ch, vict, obj))
		return false;
	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoItem) && !privilege::IsGod(ch)) {
		act("Неведомая сила помешала вам сделать это!",
			false, ch, nullptr, nullptr, kToChar);
		return false;
	}
	if (vict->IsNpc() && NPC_FLAGGED(vict, ENpcFlag::kNoTakeItems)) {
		act("$N не нуждается в ваших подачках, своего барахла навалом.",
			false, ch, nullptr, vict, kToChar);
		return false;
	}
	if (vict->IsNpc() && mob_index[vict->get_rnum()].func && mob_index[vict->get_rnum()].func != guilds::GuildInfo::DoGuildLearn) {
		act("$N не нуждается в ваших подачках, своего барахла навалом.",
			false, ch, nullptr, vict, kToChar);
		mudlog(fmt::format("Попытка мобу с спецпроцедурой дать предмет: Моб {} #{} в комнате #{}, игрок: {}",
						   GET_NAME(vict), GET_MOB_VNUM(vict), GET_ROOM_VNUM(vict->in_room), GET_NAME(ch)),
			   CMP, kLvlGod, SYSLOG, true);
		return false;
	}
	auto can_receive = [&]() {
		if (obj->has_flag(EObjFlag::kNodrop)) {
			act("Вы не можете передать $o3!", false, ch, obj, nullptr, kToChar);
			return false;
		}
		if (IsInventoryFull(vict)) {
			act("У $N1 заняты руки.", false, ch, nullptr, vict, kToChar);
			return false;
		}
		if (!privilege::IsImmortal(vict) && obj->get_weight() + vict->GetCarryingWeight() > CAN_CARRY_W(vict)) {
			act("$E не может нести такой вес.", false, ch, nullptr, vict, kToChar);
			return false;
		}
		// PlaceObjToInventory сбрасывает неподходящую вещь на пол. При выдаче из сумки оставляем её внутри.
		if (source && (invalid_anti_class(vict, obj) || NamedStuff::check_named(vict, obj, false))) {
			act("$E не может принять $o3.", false, ch, obj, vict, kToChar);
			return false;
		}
		return true;
	};
	if (!can_receive()) {
		return false;
	}
	if (!give_otrigger(obj, ch, vict) || !valid() || !receive_mtrigger(vict, ch, obj)) {
		if (valid()) {
			act("$E не хочет иметь дело с этой вещью.", false, ch, nullptr, vict, kToChar);
		}
		return false;
	}
	if (!valid() || !can_receive()) {
		return false;
	}

	act("Вы дали $o3 $N2.", false, ch, obj, vict, kToChar);
	act("$n дал$g вам $o3.", false, ch, obj, vict, kToVict);
	act("$n дал$g $o3 $N2.", true, ch, obj, vict, kToNotVict | kToArenaListen);

	if (source) {
		RemoveObjFromObj(obj);
		if (!ch->IsNpc()) {
			ch->SetFlag(EPlrFlag::kCrashSave);
		}
	} else {
		RemoveObjFromChar(obj);
	}
	PlaceObjToInventory(obj, vict);

	// передача объектов-денег и кошельков
	get_check_money(vict, obj, nullptr);

	if (!ch->IsNpc() && !vict->IsNpc()) {
		ObjSaveSync::add(ch->get_uid(), vict->get_uid(), ObjSaveSync::CHAR_SAVE);
	}
	return true;
}

// utility function for give
CharData *give_find_vict(CharData *ch, const std::string &local_arg) {
	CharData *vict;

	if (local_arg.empty()) {
		SendMsgToChar("Кому?\r\n", ch);
		return (nullptr);
	} else if (!(vict = target_resolver::FindCharInRoom(ch, local_arg))) {
		SendMsgToChar(CommonMsg(ECommonMsg::kNoPerson) + "\r\n", ch);
		return (nullptr);
	} else if (vict == ch) {
		SendMsgToChar("Вы переложили ЭТО из одного кармана в другой.\r\n", ch);
		return (nullptr);
	} else
		return (vict);
}

void perform_give_gold(CharData *ch, CharData *vict, int amount) {
	if (amount <= 0) {
		SendMsgToChar("Ха-ха-ха (3 раза)...\r\n", ch);
		return;
	}
	if (currencies::GetHand(*ch, currencies::kGold) < amount && (ch->IsNpc() || !privilege::IsImpl(ch))) {
		SendMsgToChar("И откуда вы их взять собираетесь?\r\n", ch);
		return;
	}
	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoItem) && !privilege::IsGod(ch)) {
		act("Неведомая сила помешала вам сделать это!",
			false, ch, nullptr, nullptr, kToChar);
		return;
	}
	const std::string gold = MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(amount, grammar::ECase::kAcc);
	act(fmt::format("Вы дали {} {} $N2.", amount, gold), false, ch, nullptr, vict, kToChar);
	act(fmt::format("$n дал$g вам {} {}.", amount, gold), false, ch, nullptr, vict, kToVict);
	act(fmt::format("$n дал$g {} $N2.",
					MUD::Currency(currencies::kGoldVnum).GetObjName(amount, grammar::ECase::kAcc)),
		true, ch, nullptr, vict, kToNotVict | kToArenaListen);
	LogGiveCurrency(ch, vict, MUD::Currency(currencies::kGoldVnum), amount);
	if (ch->IsNpc() || !privilege::IsImpl(ch)) {
		currencies::RemoveHand(*ch, currencies::kGold, amount);
	}
	// если денег дает моб - снимаем клан-налог
	if (ch->IsNpc() && !IsCharmice(ch)) {
		currencies::AddHand(*vict, currencies::kGold, amount);
		split_or_clan_tax(vict, amount);
	} else {
		currencies::AddHand(*vict, currencies::kGold, amount);
	}
	bribe_mtrigger(vict, ch, amount);
}

void perform_give_currency(CharData *ch, CharData *vict, const currencies::CurrencyInfo &cur, int amount) {
	if (amount <= 0) {
		SendMsgToChar("Ха-ха-ха (3 раза)...\r\n", ch);
		return;
	}
	if (currencies::GetHand(*ch, cur.GetTextId()) < amount && (ch->IsNpc() || !privilege::IsImpl(ch))) {
		SendMsgToChar("И откуда ты их взять собирался?\r\n", ch);
		return;
	}
	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoItem) && !privilege::IsGod(ch)) {
		act("Неведомая сила помешала вам сделать это!",
			false, ch, nullptr, nullptr, kToChar);
		return;
	}
	const std::string money = cur.GetNameWithAmount(amount, grammar::ECase::kAcc);
	act(fmt::format("Вы дали {} {} $N2.", amount, money), false, ch, nullptr, vict, kToChar);
	act(fmt::format("$n дал$g вам {} {}.", amount, money), false, ch, nullptr, vict, kToVict);
	act(fmt::format("$n дал$g {} {} $N2.", amount, money), true, ch, nullptr, vict, kToNotVict | kToArenaListen);
	LogGiveCurrency(ch, vict, cur, amount);
	if (ch->IsNpc() || !privilege::IsImpl(ch)) {
		currencies::RemoveHand(*ch, cur.GetTextId(), amount);
	}
	// Без уведомления: о получении получателю уже сказал act выше, второе «Вы получили» -- дубль.
	currencies::AddHand(*vict, cur.GetTextId(), amount);
}

void PerformGiveCommand(CharData *ch, char *argument, const GiveVictFinder &find_vict) {
	ItemSelection request;
	std::string rest;
	if (!request.Parse(ch, argument, rest)) {
		return;
	}
	const auto first = utils::ExtractFirstArgumentLower(rest, rest);
	const auto second = utils::ExtractFirstArgumentLower(rest, rest);
	const auto third = utils::ExtractFirstArgumentLower(rest, rest);
	auto from = [](const std::string &s) { return s == "из" || s == "from"; };
	std::string recipient = first;
	ObjData::shared_ptr source;
	if (from(first) || !second.empty()) {
		// «дать нож из сумка Иван» и «дать нож Иван из сумка».
		if (third.empty() || !rest.empty() || from(first) == from(second)) {
			SendMsgToChar("Формат: дать [количество] предмет персонаж [из сумки].\r\n", ch);
			return;
		}
		recipient = from(first) ? third : first;
		source = world_objects.get_by_raw_ptr(auto_bag::FindOpenBag(ch, from(first) ? second : third));
		if (!source) {
			return;
		}
	}
	auto *vict = find_vict(ch, recipient);
	if (!vict || vict == ch || vict->in_room != ch->in_room) {
		return;
	}

	const auto &what = request.name;
	if (request.amount && !source) {
		if (utils::IsAbbr("coin", what.c_str()) || utils::IsAbbr("кун", what.c_str()) || !str_cmp("денег", what)) {
			if (MUD::Currency(currencies::kGoldVnum).IsGiveable()) {
				perform_give_gold(ch, vict, request.amount);
			} else {
				SendMsgToChar("Эту валюту нельзя передать другому.\r\n", ch);
			}
			return;
		}
		if (const auto *cur = currencies::FindBySearch(what); cur && cur->IsGiveable()) {
			perform_give_currency(ch, vict, *cur, request.amount);
			return;
		}
	}

	const auto selected = request.Collect(ch, source ? source->get_contains() : ch->carrying);
	if (selected.empty()) {
		if (source) {
			SendMsgToChar("В этой сумке нет подходящих вещей.\r\n", ch);
		} else if (request.amount && currencies::FindBySearch(what)) {
			SendMsgToChar("Эту валюту нельзя передать другому.\r\n", ch);
		} else if (request.mode == kFindAll) {
			SendMsgToChar("У вас ведь ничего нет.\r\n", ch);
		} else {
			SendMsgToChar(fmt::format("У вас нет '{}'.\r\n", what), ch);
		}
		return;
	}

	// Скрипт получения может удалить адресата или переместить его в другую комнату.
	const auto keep_vict = character_list.get_character_by_address(vict);
	const auto room = ch->in_room;
	int done = 0;
	for (const auto &item : selected) {
		if (ch->purged() || vict->purged() || ch->in_room != room || vict->in_room != room) {
			break;
		}
		if (source && item->get_type() == EObjType::kMoney) {
			SendMsgToChar("Передавайте деньги отдельно, указав сумму и получателя.\r\n", ch);
			continue;
		}
		if (perform_give(ch, vict, item.get(), source.get())) {
			++done;
		}
	}
	if (source) {
		auto_bag::ReportBatch(ch, "Передано", selected.size(), done);
	}
}

void do_give(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	PerformGiveCommand(ch, argument, give_find_vict);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
