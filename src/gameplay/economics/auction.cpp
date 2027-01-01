/**************************************************************************
*   File: Auction.cpp                                  Part of Bylins     *
*  Usage: Auction functions used by the MUD                               *
*                                                                         *
*                                                                         *
*  $Author$                                                        *
*  $Date$                                           *
*  $Revision$                                                       *
************************************************************************ */

#include "auction.h"
#include "engine/network/msdp/msdp_trade.h"

#include <sstream>

#include <fmt/format.h>

#include "administration/privilege.h"
#include "engine/db/global_objects.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/mechanics/sight.h"
#include "utils/grammar/gender.h"
#include "gameplay/mechanics/identify.h"

#include "engine/entities/obj_data.h"
#include "engine/ui/color.h"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/inventory.h"
#include "engine/core/target_resolver.h"
#include "gameplay/mechanics/named_stuff.h"
#include "gameplay/fight/pk.h"
#include "gameplay/ai/spec_procs.h"
#include "gameplay/economics/trade_log.h"

const int kMaxAuctionLot = 3;
const int kMaxAuctionTactBuy = 5;
const int kAuctionPulses = 30;
constexpr int kMaxAuctionTact = kMaxAuctionTactBuy + 3;

// external functions
extern int invalid_anti_class(CharData *ch, const ObjData *obj);
extern int invalid_unique(CharData *ch, const ObjData *obj);
extern int invalid_no_class(CharData *ch, const ObjData *obj);
extern bool HaveIncompatibleAlign(CharData *ch, ObjData *obj);
extern void SetWait(CharData *ch, int waittime, int victim_in_room);
extern void sight::obj_info(CharData *ch, ObjData *obj, char buf[kMaxStringLength]);

AuctionItem auction_lots[kMaxAuctionLot] = {{-1, nullptr, -1, nullptr, -1, nullptr, -1, nullptr, 0, 0},
											{-1, nullptr, -1, nullptr, -1, nullptr, -1, nullptr, 0, 0},
											{-1, nullptr, -1, nullptr, -1, nullptr, -1, nullptr, 0, 0}    /*,
	{-1, nullptr, -1, nullptr, -1, nullptr, -1, nullptr, 0, 0},
	{-1, nullptr, -1, nullptr, -1, nullptr, -1, nullptr, 0, 0}  */
};

const char *tact_message[] = {"РАЗ!",
							  "ДВА!!",
							  "Т-Р-Р-Р-И!!!",
							  "ЧЕТЫРЕ!!!!",
							  "ПЯТЬ!!!!!",
							  "\n"
};

const char *auction_cmd[] = {"поставить", "set",
							 "снять", "close",
							 "ставка", "value",
							 "продать", "sell",
							 "транспорт", "transport",
							 "рассмотреть", "examine",
							 "характеристики", "identify",
							 "\n"
};

// Лот на аукционе живёт тактами, а не с отметкой времени: восстанавливаем
// момент выставления, чтобы время до продажи считалось так же, как на базаре.
static time_t auction_listed_at(int lot) {
	return time(nullptr) - static_cast<time_t>((GET_LOT(lot)->tact * kAuctionPulses) / 10);
}

static void auction_sold(int lot) {
	trade_log::Sold(trade_log::EMarket::kAuction, lot, GET_LOT(lot)->item, GET_LOT(lot)->cost,
					GET_LOT(lot)->seller_unique, GET_LOT(lot)->buyer_unique, auction_listed_at(lot));
}

static void auction_withdrawn(int lot, const char *reason) {
	trade_log::Withdrawn(trade_log::EMarket::kAuction, lot, GET_LOT(lot)->item, GET_LOT(lot)->cost,
						 GET_LOT(lot)->seller_unique, reason);
}

static void record_active_lots() {
	int count = 0;
	long value = 0;
	for (int j = 0; j < kMaxAuctionLot; j++) {
		if (GET_LOT(j)->seller && GET_LOT(j)->item) {
			++count;
			value += GET_LOT(j)->cost;
		}
	}
	trade_log::ActiveLots(trade_log::EMarket::kAuction, count, value);
}

void showlots(CharData *ch) {
	msdp::TradeList offers(ch, msdp::Market::kAuction, nullptr, currencies::kGold);
	char tmpbuf[kMaxInputLength];

	CharData *sch;
	//CharacterData *bch;
	ObjData *obj;

	for (int i = 0; i < kMaxAuctionLot; i++) {
		sch = GET_LOT(i)->seller;
		//bch = GET_LOT(i)->buyer;
		obj = GET_LOT(i)->item;

		if (!sch || !obj) {
			SendMsgToChar(ch, "Аукцион : лот %2d - свободен.\r\n", i);
			continue;
		}
		if (GET_LOT(i)->prefect && GET_LOT(i)->prefect != ch) {
			snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %2d - %s%s%s (частный заказ).\r\n",
					i, kColorBoldYel, obj->get_PName(grammar::ECase::kNom).c_str(), kColorNrm);
			SendMsgToChar(tmpbuf, ch);
			continue;
		}

		snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %2d - %s%s%s - ставка %d %s, попытка %d, владелец %s.\r\n",
				i, kColorBoldYel, obj->get_PName(grammar::ECase::kNom).c_str(), kColorNrm,
				GET_LOT(i)->cost, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(GET_LOT(i)->cost, grammar::ECase::kNom).c_str(),
				GET_LOT(i)->tact < 0 ? 1 : GET_LOT(i)->tact + 1, GET_NAME(sch));

		if (GET_LOT(i)->prefect && GET_LOT(i)->prefect_unique == ch->get_uid()) {
			strcat(tmpbuf, "(Специально для вас).\r\n");
		}
		SendMsgToChar(tmpbuf, ch);
		if (offers) {
			offers.add(GET_LOT(i)->offer, i, obj->get_PName(grammar::ECase::kNom),
					   GET_LOT(i)->cost, 1, "BID", true, sight::diag_obj_timer(obj));
		}
	}
	offers.send();
}

bool auction_drive(CharData *ch, char *argument) {
	int mode = -1, value = -1, lot = -1;
	CharData *tch = nullptr;
	AuctionItem *lotis;
	ObjData *obj;
	char operation[kMaxInputLength], whom[kMaxInputLength];
	char tmpbuf[kMaxInputLength];

	if (!*argument) {
		showlots(ch);
		return false;
	}
	argument = one_argument(argument, operation);
	if ((mode = search_block(operation, auction_cmd, false)) < 0) {
		SendMsgToChar("Команды аукциона : поставить, снять, ставка, продать, транспорт, характеристики, рассмотреть.\r\n",
					 ch);
		return false;
	}
	mode >>= 1;
	switch (mode) {
		case 0:        // Set lot
			if (!(lotis = free_auction(&lot))) {
				SendMsgToChar("Нет свободных брокеров.\r\n", ch);
				return false;
			}
			*operation = '\0';
			*whom = '\0';
			if (!sscanf(argument, "%s %d %s", operation, &value, whom)) {
				SendMsgToChar("Формат: аукцион поставить вещь [нач. ставка] [для кого]\r\n", ch);
				return false;
			}
			if (!*operation) {
				SendMsgToChar("Не указан предмет.\r\n", ch);
				return false;
			}
			if (!(obj = get_obj_in_list_vis(ch, operation, ch->carrying))) {
				SendMsgToChar("У вас этого нет.\r\n", ch);
				return false;
			}
			if (obj->get_type() != EObjType::kBook) {
				if (obj->has_flag(EObjFlag::kNorent)
					|| obj->has_flag(EObjFlag::kNosell)) {
					SendMsgToChar("Этот предмет не предназначен для аукциона.\r\n", ch);
					return false;
				}
			}
			if (obj->has_flag(EObjFlag::kDecay)
				|| obj->has_flag(EObjFlag::kNodrop)
				|| obj->get_cost() <= 0
				|| obj->get_owner() > 0) {
				SendMsgToChar("Этот предмет не предназначен для аукциона.\r\n", ch);
				return false;
			}
			if (obj_on_auction(obj)) {
				SendMsgToChar("Вы уже поставили на аукцион этот предмет.\r\n", ch);
				return false;
			}
			if (obj->get_contains()) {
				snprintf(tmpbuf, sizeof(tmpbuf), "Опустошите %s перед продажей.\r\n", obj->get_PName(grammar::ECase::kAcc).c_str());
				SendMsgToChar(tmpbuf, ch);
				return false;
			}
/*			if (privilege::IsGod(ch)) {
				sprintf(tmpbuf, "&CДелай что-нибудь полезное для мада, фридроп или мобу подложи эту штуку!\n\r\n");
				SendMsgToChar(tmpbuf, ch);
				return false;
			}
*/
			if (value <= 0) {
				value = std::max(1, obj->get_cost());
			};
			if (*whom) {
				if (!(tch = target_resolver::FindPlayerVis(ch, whom))) {
					SendMsgToChar("Вы не видите этого игрока.\r\n", ch);
					return false;
				}
				/*	  if (IS_NPC (tch))
						{
						  SendMsgToChar("О этом персонаже позаботятся Боги.\r\n", ch);
						  return false;
						}*/
				if (ch == tch) {
					SendMsgToChar("Но это же вы!\r\n", ch);
					return false;
				}
			};
			lotis->offer = trade::NewOffer();
			lotis->item_id = obj->get_uid();
			lotis->item = obj;
			lotis->cost = value;
			lotis->tact = -1;
			lotis->seller_unique = ch->get_uid();
			lotis->seller = ch;
			lotis->buyer_unique = lotis->prefect_unique = -1;
			lotis->buyer = lotis->prefect = nullptr;
			if (tch) {
				lotis->prefect_unique = tch->get_uid();
				lotis->prefect = tch;
			}

			if (tch) {
				snprintf(tmpbuf, sizeof(tmpbuf), "Вы выставили на аукцион $O3 за %d %s (для %s)",
						value, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str(), GET_PAD(tch, 1));
			} else {
				snprintf(tmpbuf, sizeof(tmpbuf), "Вы выставили на аукцион $O3 за %d %s", value,
						MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str());
			}
			act(tmpbuf, false, ch, 0, obj, kToChar);
			snprintf(tmpbuf, sizeof(tmpbuf),
					"Аукцион : новый лот %d - %s - начальная ставка %d %s. \r\n",
					lot, obj->get_PName(grammar::ECase::kNom).c_str(), value, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str());
			message_auction(tmpbuf, nullptr);
			trade_log::Listed(trade_log::EMarket::kAuction, lot, obj, value, ch->get_uid());
			SetWait(ch, 1, false);
			return true;
			break;
		case 1:        // Close
			if (!sscanf(argument, "%d", &lot)) {
				SendMsgToChar("Не указан номер лота.\r\n", ch);
				return false;
			}
			if (lot < 0 || lot >= kMaxAuctionLot) {
				SendMsgToChar("Неверный номер лота.\r\n", ch);
				return false;
			}
			if (GET_LOT(lot)->seller != ch || GET_LOT(lot)->seller_unique != ch->get_uid()) {
				SendMsgToChar("Это не ваш лот.\r\n", ch);
				return false;
			}
			act("Вы сняли $O3 с аукциона.\r\n", false, ch, 0, GET_LOT(lot)->item, kToChar);
			snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s) снят%s с аукциона владельцем.\r\n", lot,
					GET_LOT(lot)->item->get_PName(grammar::ECase::kNom).c_str(), grammar::ObjSexEnding((GET_LOT(lot)->item)->get_sex(), 6));
			auction_withdrawn(lot, "owner");
			clear_auction(lot);
			message_auction(tmpbuf, nullptr);
			SetWait(ch, 1, false);
			return true;
			break;
		case 2:        // Set
			if (msdp::TradeSubscribed(ch) || std::string_view(argument).find('@') != std::string_view::npos) {
				std::istringstream args(argument);
				std::string token, extra;
				if (!(args >> token >> value) || (args >> extra)) {
					SendMsgToChar("Формат: аукцион ставка лот новая.цена\r\n", ch);
					return false;
				}
				const auto quote = msdp::FindQuote(ch, msdp::Market::kAuction, nullptr, currencies::kGold, token);
				if (!quote || quote->number < 0 || quote->number >= kMaxAuctionLot
					|| GET_LOT(quote->number)->offer != quote->key || GET_LOT(quote->number)->cost != quote->price) {
					SendMsgToChar("Лот отсутствует или изменился. Обновите список командой 'аукцион'.\r\n", ch);
					return false;
				}
				lot = quote->number;
			} else if (sscanf(argument, "%d %d", &lot, &value) != 2) {
				SendMsgToChar("Формат: аукцион ставка лот новая.цена\r\n", ch);
				return false;
			}
			if (lot < 0 || lot >= kMaxAuctionLot) {
				SendMsgToChar("Неверный номер лота.\r\n", ch);
				return false;
			}
			if (!GET_LOT(lot)->item || GET_LOT(lot)->item_id <= 0 ||
				!GET_LOT(lot)->seller || GET_LOT(lot)->seller_unique <= 0) {
				SendMsgToChar("Лот пуст.\r\n", ch);
				return false;
			}
			if (GET_LOT(lot)->seller == ch || GET_LOT(lot)->seller_unique == ch->get_uid()) {
				SendMsgToChar("Но это же ваш лот!\r\n", ch);
				return false;
			}
			if (GET_LOT(lot)->prefect && GET_LOT(lot)->prefect_unique > 0 &&
				(GET_LOT(lot)->prefect != ch || GET_LOT(lot)->prefect_unique != ch->get_uid())) {
				SendMsgToChar("Этот лот имеет другого покупателя.\r\n", ch);
				return false;
			}
			if (GET_LOT(lot)->item->get_carried_by() != GET_LOT(lot)->seller) {
				SendMsgToChar("Вещь утеряна владельцем.\r\n", ch);
				snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d (%s) снят, ввиду смены владельца.", lot,
						GET_LOT(lot)->item->get_PName(grammar::ECase::kNom).c_str());
				auction_withdrawn(lot, "owner_changed");
				clear_auction(lot);
				message_auction(tmpbuf, nullptr);
				return true;
			}
			if (value < GET_LOT(lot)->cost) {
				SendMsgToChar("Ваша ставка ниже текущей.\r\n", ch);
				return false;
			}
			if (GET_LOT(lot)->buyer && value < GET_LOT(lot)->cost + std::max(1, GET_LOT(lot)->cost / 20)) {
				SendMsgToChar("Повышайте ставку не ниже 5% текущей.\r\n", ch);
				return false;
			}
			if (value > currencies::GetHand(*ch, currencies::kGold) + currencies::GetBank(*ch, currencies::kGold)) {
				SendMsgToChar("У вас нет такой суммы.\r\n", ch);
				return false;
			}
			GET_LOT(lot)->offer = trade::NewOffer();
			GET_LOT(lot)->cost = value;
			GET_LOT(lot)->tact = -1;
			GET_LOT(lot)->buyer = ch;
			GET_LOT(lot)->buyer_unique = ch->get_uid();
			snprintf(tmpbuf, sizeof(tmpbuf), "Хорошо, вы согласны заплатить %d %s за %s (лот %d).\r\n",
					value, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str(), GET_LOT(lot)->item->get_PName(grammar::ECase::kAcc).c_str(), lot);
			SendMsgToChar(tmpbuf, ch);
			snprintf(tmpbuf, sizeof(tmpbuf),
					"Принята ставка %s на лот %d(%s) %d %s.\r\n",
					GET_PAD(ch, 1),
					lot,
					GET_LOT(lot)->item->get_PName(grammar::ECase::kNom).c_str(),
					value,
					MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str());
			SendMsgToChar(tmpbuf, GET_LOT(lot)->seller);
			trade_log::Bid(trade_log::EMarket::kAuction, lot, GET_LOT(lot)->item, value,
						   GET_LOT(lot)->seller_unique, ch->get_uid());
			snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s) - новая ставка %d %s.", lot,
					GET_LOT(lot)->item->get_PName(grammar::ECase::kNom).c_str(), value, MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(value, grammar::ECase::kNom).c_str());
			message_auction(tmpbuf, nullptr);
			SetWait(ch, 1, false);
			return true;
			break;

		case 3:        // Sell
			if (!sscanf(argument, "%d", &lot)) {
				SendMsgToChar("Не указан номер лота.\r\n", ch);
				return false;
			}
			if (lot < 0 || lot >= kMaxAuctionLot) {
				SendMsgToChar("Неверный номер лота.\r\n", ch);
				return false;
			}
			if (GET_LOT(lot)->seller != ch || GET_LOT(lot)->seller_unique != ch->get_uid()) {
				SendMsgToChar("Это не ваш лот.\r\n", ch);
				return false;
			}
			if (!GET_LOT(lot)->buyer) {
				SendMsgToChar("Покупателя на ваш товар пока нет.\r\n", ch);
				return false;
			}

			GET_LOT(lot)->prefect = GET_LOT(lot)->buyer;
			GET_LOT(lot)->prefect_unique = GET_LOT(lot)->buyer_unique;
			if (GET_LOT(lot)->tact < kMaxAuctionTactBuy) {
				snprintf(whom, sizeof(whom), "Аукцион : лот %d(%s) продан с аукциона за %d %s.",
						lot, GET_LOT(lot)->item->get_PName(grammar::ECase::kNom).c_str(), GET_LOT(lot)->cost,
						MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(GET_LOT(lot)->cost, grammar::ECase::kNom).c_str());
				GET_LOT(lot)->tact = kMaxAuctionTactBuy;
			} else
				*whom = '\0';
			sell_auction(lot);
			if (*whom) {
				strcpy(tmpbuf, whom);
				message_auction(tmpbuf, nullptr);
				return true;
			}
			SetWait(ch, 1, false);
			return false;
			break;
		case 4:        // Transport //
			if (!sscanf(argument, "%d", &lot)) {
				SendMsgToChar("Не указан номер лота для передачи.\r\n", ch);
				return false;
			}
			if (lot < 0 || lot >= kMaxAuctionLot) {
				SendMsgToChar("Неверный номер лота.\r\n", ch);
				return false;
			}
			if (!GET_LOT(lot)->item ||
				GET_LOT(lot)->item_id <= 0 || !GET_LOT(lot)->seller || GET_LOT(lot)->seller_unique <= 0) {
				SendMsgToChar("Лот пуст.\r\n", ch);
				return false;
			}

			if (GET_LOT(lot)->seller == ch && GET_LOT(lot)->seller_unique == ch->get_uid()) {
				SendMsgToChar("Это может сделать только покупатель.\r\n", ch);
				return false;
			}

			if (GET_LOT(lot)->prefect != ch || GET_LOT(lot)->prefect_unique != ch->get_uid()) {
				SendMsgToChar("Вы еще не купили этот предмет.\r\n", ch);
				return false;
			}

			if (privilege::IsImmortal(ch)) {
				SendMsgToChar("Господи, ну зачем тебе это?.\r\n", ch);
				return false;
			}
			trans_auction(lot);
			return true;
			break;
		case 5:        //Info
			ObjData *obj;
			if (!sscanf(argument, "%d", &lot)) {
				SendMsgToChar("Не указан номер лота для изучения.\r\n", ch);
				return false;
			}

			if (lot < 0 || lot >= kMaxAuctionLot) {
				SendMsgToChar("Неверный номер лота.\r\n", ch);
				return false;
			}

			if (!GET_LOT(lot)->item ||
				GET_LOT(lot)->item_id <= 0 || !GET_LOT(lot)->seller || GET_LOT(lot)->seller_unique <= 0) {
				SendMsgToChar("Лот пуст.\r\n", ch);
				return false;
			}
			if (GetRealLevel(GET_LOT(lot)->seller) >= kLvlImmortal) {
				SendMsgToChar("Неисповедимы пути божественные.\r\n", ch);
				return false;
			}
			obj = GET_LOT(lot)->item;
			{
				std::string out = fmt::format("Предмет \"{}\", ", obj->get_short_description());
				if ((obj->get_type() == EObjType::kWand)
					|| (obj->get_type() == EObjType::kStaff)) {
					if (obj->GetPotionValueKey(ObjVal::EValueKey::kCurCharges)
						< obj->GetPotionValueKey(ObjVal::EValueKey::kMaxCharges)) {
						out += "(б/у), ";
					}
				}
				out += " тип ";
				const char *type_name = GetTypeName(to_underlying(obj->get_type()), item_types);
				if (*type_name) {
					out += type_name;
					out += "\n";
				}
				out += sight::diag_weapon_to_char(obj, true);
				out += sight::diag_timer_to_char(obj);
				out += "\r\n";
				// obj_info дописывает в конец переданного буфера, поэтому даём ей свой.
				char info[kMaxStringLength];
				info[0] = '\0';
				sight::obj_info(ch, obj, info);
				out += info;
				out += "\n";
				if (invalid_anti_class(ch, obj) || invalid_unique(ch, obj) || NamedStuff::check_named(ch, obj, 0)) {
					out += "Эта вещь вам недоступна!\n";
				}
				if ((!ch->IsNpc() && HaveIncompatibleAlign(ch, obj))
					|| invalid_no_class(ch, obj)) {
					out += "Вы не сможете пользоваться этой вещью.\n";
				}
				SendMsgToChar(out, ch);
			}
			return true;
		case 6:        //Identify
			ObjData *iobj;
			if (!sscanf(argument, "%d", &lot)) {
				SendMsgToChar("Не указан номер лота для изучения.\r\n", ch);
				return false;
			}

			if (lot < 0 || lot >= kMaxAuctionLot) {
				SendMsgToChar("Неверный номер лота.\r\n", ch);
				return false;
			}

			if (!GET_LOT(lot)->item || GET_LOT(lot)->item_id <= 0 ||
				!GET_LOT(lot)->seller || GET_LOT(lot)->seller_unique <= 0) {
				SendMsgToChar("Лот пуст.\r\n", ch);
				return false;
			}

			if (GET_LOT(lot)->seller == ch || GET_LOT(lot)->seller_unique == ch->get_uid()) {
				SendMsgToChar("Но это же ваш лот!\r\n", ch);
				return false;
			}

			if (GetRealLevel(GET_LOT(lot)->seller) >= kLvlImmortal) {
				SendMsgToChar("Неисповедимы пути божественные.\r\n", ch);
				return false;
			}

			iobj = GET_LOT(lot)->item;

			if (GetRealLevel(ch) >= kLvlImmortal && GetRealLevel(ch) < kLvlImplementator) {
				SendMsgToChar("Господи, а ведь смертные за это деньги платят.\r\n", ch);
				return false;
			}
			if ((currencies::GetTotal(*ch, currencies::kGold) < AUCTION_IDENT_PAY) && (GetRealLevel(ch) < kLvlImplementator)) {
				SendMsgToChar("У вас не хватит на это денег!\r\n", ch);
				return false;
			}
			MortShowObjValues(iobj, ch, 200);    //200 - весь текст
			currencies::RemoveTotal(*ch, currencies::kGold, AUCTION_IDENT_PAY);
			SendMsgToChar(ch,
						  "\r\n%sЗа информацию о предмете с вашего счета сняли %d %s%s\r\n",
						  kColorBoldGrn,
						  AUCTION_IDENT_PAY,
						  MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(AUCTION_IDENT_PAY, grammar::ECase::kNom).c_str(),
						  kColorNrm);

			return true;
			break;
	}
	return false;
}

void message_auction(char *message, CharData *ch) {
	DescriptorData *i;

	// now send all the strings out
	for (i = descriptor_list; i; i = i->next) {
		if  (i->state == EConState::kPlaying &&
			(!ch || i != ch->desc) &&
			i->character &&
			!i->character->IsFlagged(EPrf::kNoAuction) &&
			!i->character->IsFlagged(EPlrFlag::kWriting) &&
			!ROOM_FLAGGED(i->character->in_room, ERoomFlag::kSoundproof) && i->character->GetPosition() > EPosition::kSleep) {
			SendMsgToChar("&Y&q", i->character.get());
			act(message, false, i->character.get(), 0, 0, kToChar | kToSleep);
			SendMsgToChar("&Q&n", i->character.get());
		}
	}
}

void clear_auction(int lot) {
	if (lot < 0 || lot >= kMaxAuctionLot)
		return;
	GET_LOT(lot)->seller = GET_LOT(lot)->buyer = GET_LOT(lot)->prefect = nullptr;
	GET_LOT(lot)->seller_unique = GET_LOT(lot)->buyer_unique = GET_LOT(lot)->prefect_unique = -1;
	GET_LOT(lot)->item = nullptr;
	GET_LOT(lot)->item_id = -1;
}

int check_sell(int lot) {
	CharData *ch, *tch;
	ObjData *obj;
	char tmpbuf[kMaxInputLength];

	if (lot < 0 || lot >= kMaxAuctionLot || !(ch = GET_LOT(lot)->seller)
		|| ch->get_uid() != GET_LOT(lot)->seller_unique || !(tch = GET_LOT(lot)->buyer)
		|| tch->get_uid() != GET_LOT(lot)->buyer_unique || !(obj = GET_LOT(lot)->item)
		|| obj->get_uid() != GET_LOT(lot)->item_id)
		return (false);

	if (obj->get_carried_by() != ch) {
		snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s) снят, ввиду смены владельца", lot, obj->get_PName(grammar::ECase::kNom).c_str());
		message_auction(tmpbuf, nullptr);
		auction_withdrawn(lot, "owner_changed");
		clear_auction(lot);
		return (false);
	}

	if (obj->get_contains()) {
		snprintf(tmpbuf, sizeof(tmpbuf), "Опустошите %s перед продажей.\r\n", obj->get_PName(grammar::ECase::kAcc).c_str());
		SendMsgToChar(tmpbuf, ch);
		if (GET_LOT(lot)->tact >= kMaxAuctionTact) {
			snprintf(tmpbuf, sizeof(tmpbuf),
					"Аукцион : лот %d(%s) снят с аукциона распорядителем торгов.",
					lot,
					obj->get_PName(grammar::ECase::kNom).c_str());
			message_auction(tmpbuf, nullptr);
			auction_withdrawn(lot, "trader");
			clear_auction(lot);
			return (false);
		}
	}

	if (currencies::GetTotal(*tch, currencies::kGold) < GET_LOT(lot)->cost) {
		snprintf(tmpbuf, sizeof(tmpbuf), "У вас не хватает денег на покупку %s.\r\n", obj->get_PName(grammar::ECase::kGen).c_str());
		SendMsgToChar(tmpbuf, tch);
		snprintf(tmpbuf, sizeof(tmpbuf), "У покупателя %s не хватает денег.\r\n", obj->get_PName(grammar::ECase::kGen).c_str());
		SendMsgToChar(tmpbuf, ch);
		snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s) снят с аукциона распорядителем торгов.", lot, obj->get_PName(grammar::ECase::kNom).c_str());
		message_auction(tmpbuf, nullptr);
		auction_withdrawn(lot, "no_money");
		clear_auction(lot);
		return (false);
	}
	// Продать можно.
	return (true);
}

void trans_auction(int lot) {
	CharData *ch, *tch;
	ObjData *obj;
	std::string tmpstr;
	char tmpbuff[kMaxInputLength];

	ch = GET_LOT(lot)->seller;
	tch = GET_LOT(lot)->prefect;
	obj = GET_LOT(lot)->item;

	if (!check_sell(lot))
		return;

	// Вещь стоит более 1000 кун.
	if (GET_LOT(lot)->cost < 1000) {
		SendMsgToChar("Стоимость предмета слишком мала, чтобы его передать.\r\n", tch);
		return;
	}
	// У покупателя есть 10% суммы на счету.
	if (currencies::GetTotal(*tch, currencies::kGold) < (GET_LOT(lot)->cost + GET_LOT(lot)->cost / 10)) {
		SendMsgToChar("У вас не хватает денег на передачу предмета.", tch);
		return;
	}

	if (ch->in_room == tch->in_room) {
		tmpstr = "$n стоит рядом с вами.";
		act(tmpstr.c_str(), false, ch, 0, tch, kToVict | kToSleep);
		return;
	};
	// Проверяем условия передачи предмета.
	// Оба чара в мирке
	// Оба чара без БД
	if (NORENTABLE(ch)) {
		tmpstr = "Завершите боевые действия для передачи " + obj->get_PName(grammar::ECase::kGen) + " $N2.\r\n";

		act(tmpstr.c_str(), false, ch, 0, tch, kToChar | kToSleep);

		tmpstr = "$n2 необходимо завершить боевые действия для передачи " + obj->get_PName(grammar::ECase::kGen) + " вам.\r\n";

		act(tmpstr.c_str(), false, ch, 0, tch, kToVict | kToSleep);
		return;
	}

	if (NORENTABLE(tch)) {
		tmpstr = "Завершите боевые действия для получения денег от $n1.\r\n";

		act(tmpstr.c_str(), false, ch, 0, tch, kToVict | kToSleep);

		tmpstr = "$N2 необходимо завершить боевые действия для получения денег от вас.";
		act(tmpstr.c_str(), false, ch, 0, tch, kToChar | kToSleep);
		return;
	}

	if (!bloody::handle_transfer(tch, ch, obj)) {
		act("$N2 стоит сначала кровь смыть с товара.", false, ch, 0, tch, kToChar | kToSleep);
		return;
	}

	if (!is_post(ch->in_room)) {
		// Проверка на то что продавец на ренте.
		tmpstr = "Вам необходимо прибыть к ближайшей яме для передачи " + obj->get_PName(grammar::ECase::kGen) + " $N2.\r\n";

		act(tmpstr.c_str(), false, ch, 0, tch, kToChar | kToSleep);

		tmpstr = "$N2 необходимо прибыть к ближайшей яме для передачи " + obj->get_PName(grammar::ECase::kGen) + " вам.\r\n";

		act(tmpstr.c_str(), false, tch, 0, ch, kToChar | kToSleep);
		return;
	}

	if (!is_post(tch->in_room)) {
		tmpstr = "Вам необходимо прибыть к ближайшей яме для передачи денег $N2.\r\n";
		act(tmpstr.c_str(), false, tch, 0, ch, kToChar | kToSleep);

		tmpstr = "$N2 необходимо прибыть к ближайшей яме для передачи денег вам.\r\n";
		act(tmpstr.c_str(), false, ch, 0, tch, kToChar | kToSleep);
		return;
	}

	if (obj->get_contains()) {
		snprintf(tmpbuff, sizeof(tmpbuff), "Продажа %s не возможна.\r\n", obj->get_PName(grammar::ECase::kAcc).c_str());
		SendMsgToChar(tmpbuff, ch);
		snprintf(tmpbuff, sizeof(tmpbuff), "Транспортировка %s в данный момент не возможна.\r\n", obj->get_PName(grammar::ECase::kGen).c_str());
		SendMsgToChar(tmpbuff, tch);
		return;
	}

// - Забираем предмет у продавца
	tmpstr = "Перед вами появился слегка трезвый Иван Царевич на Сивке-бурке.";

	act(tmpstr.c_str(), false, ch, 0, tch, kToChar);
	act(tmpstr.c_str(), false, tch, 0, tch, kToChar);

	tmpstr = "Перед $n4 появился Иван-Царевич на Сивке-бурке.";

	act(tmpstr.c_str(), false, ch, 0, ch, kToRoom);
	act(tmpstr.c_str(), false, tch, 0, tch, kToRoom);

	act("Иван-Царевич дал вам кучку кун.", false, ch, 0, ch, kToChar);
	act("Иван-Царевич дал гору кун $n2", false, ch, 0, ch, kToRoom);

	tmpstr = "Вы отдали " + obj->get_PName(grammar::ECase::kAcc) + " Ивану-Царевичу.";
	act(tmpstr.c_str(), false, ch, 0, ch, kToChar);

	tmpstr = "$n отдал$g " + obj->get_PName(grammar::ECase::kAcc) + " Ивану-Царевичу.";
	act(tmpstr.c_str(), false, ch, 0, ch, kToRoom);

	act("Вы дали кучку кун Ивану-Царевичу.", false, tch, 0, tch, kToChar);
	act("$n дал$g гору кун Ивану-Царевичу.", false, tch, 0, tch, kToRoom);

	tmpstr = "Иван-Царевич отдал " + obj->get_PName(grammar::ECase::kAcc) + " вам.";
	act(tmpstr.c_str(), false, tch, 0, tch, kToChar);

	tmpstr = "Иван-Царевич отдал " + obj->get_PName(grammar::ECase::kAcc) + " $n2.";
	act(tmpstr.c_str(), false, tch, 0, tch, kToRoom);

	tmpstr = "Иван-Царевич исчез в клубах пыли. На его суме вы заметили надпись:\r\n";
	tmpstr += "'Иван да Сивка - бЕрежно дОпрем дОбро'.";

	act(tmpstr.c_str(), false, ch, 0, ch, kToChar);
	act(tmpstr.c_str(), false, ch, 0, ch, kToRoom);

	act(tmpstr.c_str(), false, tch, 0, tch, kToChar);
	act(tmpstr.c_str(), false, tch, 0, tch, kToRoom);

	// Фонить закончили осуществляем обмен.

	tmpstr = "Вы продали " + obj->get_PName(grammar::ECase::kAcc) + " с аукциона.\r\n";
	SendMsgToChar(tmpstr.c_str(), ch);
	tmpstr = "Вы купили " + obj->get_PName(grammar::ECase::kAcc) + " на аукционе.\r\n";
	msdp::SendGame(tch, msdp::Category::kPayment, tmpstr);

	RemoveObjFromChar(obj);
	PlaceObjToInventory(obj, tch);

	currencies::AddBank(*ch, currencies::kGold, GET_LOT(lot)->cost);
	currencies::RemoveTotal(*tch, currencies::kGold, GET_LOT(lot)->cost + (GET_LOT(lot)->cost / 10));

	auction_sold(lot);
	clear_auction(lot);
	return;
}

void sell_auction(int lot) {
	CharData *ch, *tch;
	ObjData *obj;
	std::string tmpstr;
	char tmpbuff[kMaxInputLength];

	ch = GET_LOT(lot)->seller;
	tch = GET_LOT(lot)->buyer;
	obj = GET_LOT(lot)->item;

	if (!check_sell(lot))
		return;

	if (ch->in_room != tch->in_room
		|| !ROOM_FLAGGED(ch->in_room, ERoomFlag::kPeaceful)) {
		if (GET_LOT(lot)->tact >= kMaxAuctionTact) {
			snprintf(tmpbuff, sizeof(tmpbuff),
					"Аукцион : лот %d(%s) снят с аукциона распорядителем торгов.",
					lot,
					obj->get_PName(grammar::ECase::kNom).c_str());

			message_auction(tmpbuff, nullptr);
			auction_withdrawn(lot, "trader");
			clear_auction(lot);
			return;
		}
		tmpstr = "Вам необходимо прибыть в комнату аукциона к $n2 для получения " +
			obj->get_PName(grammar::ECase::kGen) + "\r\nили воспользоваться услугами ямщика.";

		act(tmpstr.c_str(), false, ch, 0, tch, kToVict | kToSleep);

		tmpstr = "Вам необходимо прибыть в комнату аукциона к $N2 для получения денег за " + obj->get_PName(grammar::ECase::kAcc) + ".";

		act(tmpstr.c_str(), false, ch, 0, tch, kToChar | kToSleep);
		GET_LOT(lot)->tact = std::max(GET_LOT(lot)->tact, kMaxAuctionTactBuy);
		return;
	}

	if (obj->get_contains()) {
		snprintf(tmpbuff, sizeof(tmpbuff), "Продажа %s не возможна.\r\n", obj->get_PName(grammar::ECase::kAcc).c_str());
		SendMsgToChar(tmpbuff, ch);
		return;
	}

	tmpstr = "Вы продали " + obj->get_PName(grammar::ECase::kAcc) + " с аукциона.\r\n";
	SendMsgToChar(tmpstr.c_str(), ch);

	tmpstr = "Вы купили " + obj->get_PName(grammar::ECase::kAcc) + " на аукционе.\r\n";
	msdp::SendGame(tch, msdp::Category::kPayment, tmpstr);

	RemoveObjFromChar(obj);
	PlaceObjToInventory(obj, tch);

	currencies::AddBank(*ch, currencies::kGold, GET_LOT(lot)->cost);
	currencies::RemoveTotal(*tch, currencies::kGold, GET_LOT(lot)->cost);


	auction_sold(lot);
	clear_auction(lot);
	return;
}

void check_auction(CharData *ch, ObjData *obj) {
	int i;
	char tmpbuf[kMaxInputLength];
	if (ch) {
		for (i = 0; i < kMaxAuctionLot; i++) {
			if (!GET_LOT(i)->seller || !GET_LOT(i)->item)
				continue;
			if (GET_LOT(i)->seller == ch || GET_LOT(i)->seller_unique == ch->get_uid()
				|| GET_LOT(i)->buyer == ch || GET_LOT(i)->buyer_unique == ch->get_uid()
				|| GET_LOT(i)->prefect == ch || GET_LOT(i)->prefect_unique == ch->get_uid()) {
				snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s) снят с аукциона распорядителем.",
						i, GET_LOT(i)->item->get_PName(grammar::ECase::kNom).c_str());
				message_auction(tmpbuf, ch);
				auction_withdrawn(i, "trader");
				clear_auction(i);
			}
		}
	} else if (obj) {
		for (i = 0; i < kMaxAuctionLot; i++) {
			if (!GET_LOT(i)->seller || !GET_LOT(i)->item)
				continue;
			if (GET_LOT(i)->item == obj || GET_LOT(i)->item_id == obj->get_uid()) {
				snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s) снят с аукциона распорядителем.",
						i, GET_LOT(i)->item->get_PName(grammar::ECase::kNom).c_str());
				message_auction(tmpbuf, obj->get_carried_by());
				auction_withdrawn(i, "trader");
				clear_auction(i);
			}
		}
	} else {
		for (i = 0; i < kMaxAuctionLot; i++) {
			if (!GET_LOT(i)->seller
				|| !GET_LOT(i)->item) {
				continue;
			}
			if (GET_LOT(i)->item->get_carried_by() != GET_LOT(i)->seller
				|| (GET_LOT(i)->buyer
					&& (currencies::GetTotal(*GET_LOT(i)->buyer, currencies::kGold) < GET_LOT(i)->cost))) {
				snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s) снят с аукциона распорядителем.",
						i, GET_LOT(i)->item->get_PName(grammar::ECase::kNom).c_str());
				message_auction(tmpbuf, nullptr);
				auction_withdrawn(i, "trader");
				clear_auction(i);
			}
		}
	}
}

void tact_auction(void) {
	int i;
	char tmpbuf[kMaxInputLength];

	check_auction(nullptr, nullptr);

	for (i = 0; i < kMaxAuctionLot; i++) {
		if (!GET_LOT(i)->seller || !GET_LOT(i)->item)
			continue;
		if (++GET_LOT(i)->tact < kMaxAuctionTactBuy) {
			snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s), %d %s, %s", i,
					GET_LOT(i)->item->get_PName(grammar::ECase::kNom).c_str(), GET_LOT(i)->cost,
					MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(GET_LOT(i)->cost, grammar::ECase::kNom).c_str(), tact_message[GET_LOT(i)->tact]);
			message_auction(tmpbuf, nullptr);
			continue;
		} else if (GET_LOT(i)->tact < kMaxAuctionTact) {
			if (!GET_LOT(i)->buyer) {
				snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s) снят распорядителем ввиду отсутствия спроса.",
						i, GET_LOT(i)->item->get_PName(grammar::ECase::kNom).c_str());
				message_auction(tmpbuf, nullptr);
				auction_withdrawn(i, "no_demand");
				clear_auction(i);
				continue;
			}
			if (!GET_LOT(i)->prefect) {
				snprintf(tmpbuf, sizeof(tmpbuf), "Аукцион : лот %d(%s), %d %s - ПРОДАНО.",
						i, GET_LOT(i)->item->get_PName(grammar::ECase::kNom).c_str(), GET_LOT(i)->cost,
						MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(GET_LOT(i)->cost, grammar::ECase::kNom).c_str());
				message_auction(tmpbuf, nullptr);
				GET_LOT(i)->prefect = GET_LOT(i)->buyer;
				GET_LOT(i)->prefect_unique = GET_LOT(i)->buyer_unique;
			}
			sell_auction(i);
		} else
			sell_auction(i);
	}

	record_active_lots();
}

AuctionItem *free_auction(int *lotnum) {
	int i;
	for (i = 0; i < kMaxAuctionLot; i++) {
		if (!GET_LOT(i)->seller && !GET_LOT(i)->item) {
			*lotnum = i;
			return (GET_LOT(i));
		}
	}

	return (nullptr);
}

int obj_on_auction(ObjData *obj) {
	int i;
	for (i = 0; i < kMaxAuctionLot; i++) {
		if (GET_LOT(i)->item == obj && GET_LOT(i)->item_id == obj->get_uid())
			return (true);
	}

	return (false);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
