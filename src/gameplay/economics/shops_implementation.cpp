#include "shops_implementation.h"
#include "engine/network/msdp/msdp_trade.h"
#include "engine/network/msdp/msdp_actions.h"

#include <charconv>

#include "administration/karma.h"
#include "administration/privilege.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/mechanics/identify.h"

#include "engine/db/obj_prototypes.h"
#include "utils/logger.h"
#include "utils/utils.h"
#include "utils/utils_string.h"
#include "gameplay/mechanics/liquid.h"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/glory_const.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/quests/daily_quest.h"
#include "currencies.h"
#include "engine/db/global_objects.h"
#include "engine/db/world_objects.h"
#include "engine/core/obj_handler.h"
#include "engine/core/target_resolver.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/mechanics/auto_bag.h"
#include "utils/mud_string.h"
#include "engine/ui/modify.h"
#include "gameplay/mechanics/named_stuff.h"
#include "gameplay/fight/pk.h"
#include "engine/entities/zone.h"
#include "engine/ui/objects_filter.h"
#include "gameplay/communication/talk.h"
#include "engine/ui/cmd_god/do_echo.h"
#include "gameplay/core/base_stats.h"
#include "gameplay/ai/special_messages.h"

#include <fmt/format.h>

#include <algorithm>
#include <sstream>

extern int invalid_anti_class(CharData *ch, const ObjData *obj);    // implemented in class.cpp
extern int invalid_unique(CharData *ch, const ObjData *obj);    // implemented in class.cpp
extern int invalid_no_class(CharData *ch, const ObjData *obj);    // implemented in class.cpp
extern int invalid_anti_class_proto(CharData *ch, const CObjectPrototype *obj);    // implemented in class.cpp
extern int invalid_no_class_proto(CharData *ch, const CObjectPrototype *obj);    // implemented in class.cpp
const char *sight::find_exdesc(const char *word, const std::vector<ExtraDescription> &list); // implemented in act.informative.cpp
namespace ShopExt {
const int IDENTIFY_COST = 110;

// issue.specials Phase 2: shop keeper messages live in shop_msg.xml. ShopMsg() returns the raw text;
// callers add the trailing "\r\n" for SendMsgToChar, fmt::format(fmt::runtime(..)) for named args.
using specials::ShopMsg;
using ESM = specials::EShopMsg;

// The keeper's "no money" flavour reaction (shared by process_buy and Характеристики): a random scold
// (kSwearing, an act line wrapped in the social colour &K..&n) or a drink emote (gender picks the
// beverage). Both are data-driven messages now.
static void KeeperNoMoneyReaction(CharData *keeper, CharData *ch) {
	switch (number(0, 3)) {
		case 0:
			act(("&K" + ShopMsg(ESM::kSwearing) + "&n").c_str(), false, keeper, nullptr, ch, kToRoom);
			break;
		case 1: {
			char local_buf[kMaxInputLength];
			snprintf(local_buf, kMaxInputLength, "%s",
					 ShopMsg(IsMale(keeper) ? ESM::kDrinkEmoteMale : ESM::kDrinkEmoteFemale).c_str());
			do_echo(keeper, local_buf, 0, kScmdEmote);
			break;
		}
	}
}

int spent_since_boot = 0;

// В лавке за постоянную славу платить можно и временной (свободной, не вложенной в статы).
static long AvailableMoney(CharData *ch, const std::string &currency) {
	long money = currencies::GetHand(*ch, currency);
	if (currency == currencies::kGlory) {
		money += currencies::GetHand(*ch, currencies::kTempGlory);
	}
	return money;
}

bool check_money(CharData *ch, long price, const std::string &currency) {
	return AvailableMoney(ch, currency) >= price;
}

// Цена в постоянной славе: сначала списывается временная, недостающее -- из постоянной.
// Возвращает, сколько ушло временной славы.
static long PayGlory(CharData *ch, long price, const std::string &colored_name) {
	const std::string item_name = utils::RemoveColors(colored_name);
	const long temp_part = std::min(price, currencies::GetHand(*ch, currencies::kTempGlory));
	const long const_part = price - temp_part;
	if (temp_part > 0) {
		currencies::RemoveHand(*ch, currencies::kTempGlory, temp_part);
	}
	if (const_part > 0) {
		currencies::RemoveHand(*ch, currencies::kGlory, const_part);
		// учёт постоянной славы во внешнем хранилище GloryConst
		GloryConst::add_total_spent(const_part);
	}
	GloryConst::transfer_log("%s bought %s for %ld glory (%ld temp, %ld const)",
							 GET_NAME(ch), item_name.c_str(), price, temp_part, const_part);
	const std::string line = fmt::format("Buy {} for {} glory ({} temp, {} const)", item_name, price, temp_part, const_part);
	AddKarma(ch, line, "магазин");
	mudlog(fmt::format("{}: {}", GET_NAME(ch), line), CMP, kLvlImmortal, SYSLOG, true);
	return temp_part;
}

void GoodsStorage::ObjectUniqueIdChangeObserver::notify(ObjData &object, const int old_uid) {
	const auto i = m_parent.m_objects_by_uid.find(old_uid);
	if (i == m_parent.m_objects_by_uid.end()) {
		log("LOGIC ERROR: Got notification about changing UID %d of the object that is not registered. "
			"Won't do anything.",
			old_uid);
		return;
	}

	if (i->second != &object) {
		log("LOGIC ERROR: Got notification about changing UID %d of the object at address %p. But object with such "
			"UID is registered at address %p. Won't do anything.",
			old_uid, static_cast<void *>(&object), static_cast<void *>(i->second));
		return;
	}

	m_parent.m_objects_by_uid.erase(i);
	m_parent.m_objects_by_uid.emplace(object.get_unique_id(), &object);
}

void GoodsStorage::add(ObjData *object) {
	const auto activity_i = m_activities.find(object);
	if (activity_i != m_activities.end()) {
		log("LOGIC ERROR: Try to add object at ptr %p twice. Won't do anything. Object VNUM: %d",
			static_cast<void *>(object), object->get_vnum());
		return;
	}

	const auto uid_i = m_objects_by_uid.find(object->get_unique_id());
	if (uid_i != m_objects_by_uid.end()) {
		log("LOGIC ERROR: Try to add object at ptr %p with UID %ld but such UID already presented for the object at address %p. "
			"Won't do anything. VNUM of the addee object: %d; VNUM of the presented object: %d.",
			static_cast<void *>(object), object->get_unique_id(), static_cast<void *>(uid_i->second), object->get_vnum(), uid_i->second->get_vnum());
		return;
	}

	m_activities.emplace(object, static_cast<int>(time(nullptr)));
	m_objects_by_uid.emplace(object->get_unique_id(), object);
	object->subscribe_for_unique_id_change(m_object_unique_id_change_observer);
}

void GoodsStorage::remove(ObjData *object) {
	std::stringstream error;

	object->unsubscribe_from_unique_id_change(m_object_unique_id_change_observer);

	const auto uid = object->get_unique_id();
	const auto object_by_uid_i = m_objects_by_uid.find(uid);
	if (object_by_uid_i != m_objects_by_uid.end()) {
		m_objects_by_uid.erase(object_by_uid_i);
	} else {
		error << "Try to remove object with UID " << uid << " but such UID is not registered.";
	}

	const auto activity_i = m_activities.find(object);
	if (activity_i != m_activities.end()) {
		m_activities.erase(activity_i);
	} else {
		if (0 < error.tellp()) {
			error << " ";
		}
		error << "Try to remove object at address " << object << " but object at this address is not registered.";
	}

	if (0 < error.tellp()) {
		log("LOGIC ERROR: %s", error.str().c_str());
	}
}

ObjData *GoodsStorage::get_by_uid(const int uid) const {
	const auto i = m_objects_by_uid.find(uid);
	if (i != m_objects_by_uid.end()) {
		return i->second;
	}

	return nullptr;
}

void GoodsStorage::clear() {
	m_activities.clear();
	for (const auto &uid_pair : m_objects_by_uid) {
		uid_pair.second->unsubscribe_from_unique_id_change(m_object_unique_id_change_observer);
	}
	m_objects_by_uid.clear();
}

const std::string &ItemNode::get_item_name(int keeper_vnum, grammar::ECase name_case /*= ECase::kNom*/) const {
	const auto desc_i = m_descs.find(keeper_vnum);
	if (desc_i != m_descs.end()) {
		return desc_i->second.PNames[name_case];
	} else {
		const auto rnum = obj_proto.get_rnum(m_vnum);
		const static std::string wrong_vnum = "<unknown VNUM>";
		if (-1 == rnum) {
			return wrong_vnum;
		}
		return obj_proto[rnum]->get_PName(name_case);
	}
}

void ItemNode::replace_descs(ObjData *obj, const int vnum) const {
	const auto desc_i = m_descs.find(vnum);
	if (!obj
		|| desc_i == m_descs.end()) {
		return;
	}

	const auto &desc = desc_i->second;

	obj->set_description(desc.description);
	obj->set_aliases(desc.name);
	obj->set_short_description(desc.short_description.c_str());
	obj->set_PName(grammar::ECase::kNom, desc.PNames[grammar::ECase::kNom].c_str());
	obj->set_PName(grammar::ECase::kGen, desc.PNames[grammar::ECase::kGen].c_str());
	obj->set_PName(grammar::ECase::kDat, desc.PNames[grammar::ECase::kDat].c_str());
	obj->set_PName(grammar::ECase::kAcc, desc.PNames[grammar::ECase::kAcc].c_str());
	obj->set_PName(grammar::ECase::kIns, desc.PNames[grammar::ECase::kIns].c_str());
	obj->set_PName(grammar::ECase::kPre, desc.PNames[grammar::ECase::kPre].c_str());
	obj->set_sex(desc.sex);

	if (!desc.trigs.empty()) {
		obj->attach_triggers(desc.trigs);
	}

	obj->ex_descriptions().clear(); //Пока в конфиге нельзя указать экстраописания - убираем нафиг

	if ((obj->get_type() == EObjType::kLiquidContainer)
		&& (obj->GetValue(ObjVal::EValueKey::kLiquidCurrent) > 0)) //Если работаем с непустой емкостью...
	{
		name_to_drinkcon(obj, obj->GetValue(ObjVal::EValueKey::kLiquidType)); //...Следует указать содержимое емкости
	}
}

void ItemsList::add(const ObjVnum vnum, const long price, const ItemNode::uid_t uid) {
	const auto item = std::make_shared<ItemNode>(vnum, price, uid);
	m_items_list.push_back(std::move(item));
}

void ItemsList::add(const ObjVnum vnum, const long price) {
	const auto item = std::make_shared<ItemNode>(vnum, price);
	m_items_list.push_back(std::move(item));
}

const ItemsList::items_list_t::value_type &ItemsList::node(const size_t index) const {
	if (index < m_items_list.size()) {
		return m_items_list[index];
	}

	// if we are here then this is an error
	log("LOGIC ERROR: Requested shop item with too high index %zd but shop has only %zd items", index, size());
	static decltype(m_items_list)::value_type null_ptr;
	return null_ptr;
}

namespace {
struct ShopSelection {
	int number = 0;
	ItemNode::uid_t uid = ItemNode::NO_UID;
};

// Resolve a token against current stock, not the old vector index. A plain
// number must still point at the same offer, including the first copy on a shelf.
ShopSelection ResolveOffer(const ItemsList &stock, const msdp::Quote &quote, bool by_id) {
	for (size_t i = 0; i < stock.size(); ++i) {
		const int number = static_cast<int>(i) + 1;
		if (!by_id && number != quote.number) {
			continue;
		}
		const auto &item = stock.node(i);
		if (item->empty() && item->catalog_offer() == quote.key) {
			return {number, ItemNode::NO_UID};
		}
		for (const auto &[uid, key] : item->offers()) {
			if (key == quote.key && (by_id || uid == item->uid())) {
				return {number, uid};
			}
		}
	}
	return {};
}

void StaleOffer(CharData *ch) {
	SendMsgToChar("Товар отсутствует или изменился. Обновите список товаров.\r\n", ch);
}
}  // namespace

void shop_node::process_buy(CharData *ch, CharData *keeper, char *argument) {
	auto_bag::BagArgument target;
	if (!target.Parse(ch, argument, auto_bag::Direction::kInto, 2)) {
		return;
	}
	std::string buffer2(target.args), buffer1;
	GetOneParam(buffer2, buffer1);
	utils::Trim(buffer2);

	if (buffer1.empty()) {
		tell_to_char(keeper, ch, ShopMsg(ESM::kBuyWhat).c_str());
		return;
	}

	int item_num = 0, item_count = 1;
	if (!buffer2.empty()) {
		const auto result = std::from_chars(buffer1.data(), buffer1.data() + buffer1.size(), item_count);
		if (result.ec != std::errc{} || result.ptr != buffer1.data() + buffer1.size() || item_count <= 0) {
			tell_to_char(keeper, ch, ShopMsg(ESM::kBuyWhat).c_str());
			return;
		}
	}
	auto &product = buffer2.empty() ? buffer1 : buffer2;
	const bool by_id = product.starts_with('@');
	std::optional<msdp::Quote> quote;
	ShopSelection selection;
	if (product.find('@') != std::string::npos || (msdp::TradeSubscribed(ch) && is_number(product.c_str()))) {
		quote = msdp::FindQuote(ch, msdp::Market::kShop, keeper, currency, product);
		if (quote) {
			selection = ResolveOffer(m_items_list, *quote, by_id);
		}
		if (!selection.number) {
			StaleOffer(ch);
			return;
		}
		if (selection.uid != ItemNode::NO_UID && item_count != 1) {
			SendMsgToChar("У каждого экземпляра на полке свой номер покупки. Выберите одну вещь.\r\n", ch);
			return;
		}
		item_num = selection.number;
	} else if (is_number(product.c_str())) {
		if (std::from_chars(product.data(), product.data() + product.size(), item_num).ec != std::errc{}) {
			item_num = 0;
		}
	} else {
		item_num = get_item_num(product, GET_MOB_VNUM(keeper));
	}

	if (!item_count
		|| !item_num
		|| static_cast<size_t>(item_num) > m_items_list.size()) {
		tell_to_char(keeper, ch, ShopMsg(ESM::kNoSuchItem).c_str());
		return;
	}

	if (item_count >= 1000) {
		tell_to_char(keeper, ch, ShopMsg(ESM::kTooGreedy).c_str());
		return;
	}

	const auto item_index = item_num - 1;

	CObjectPrototype *tmp_obj = nullptr;
	bool obj_from_proto = true;
	const auto item = m_items_list.node(item_index);
	if (!item->empty()) {
		tmp_obj = quote ? GetObjFromShop(selection.uid) : get_from_shelve(item_index);

		if (!tmp_obj) {
			log("SYSERROR : не удалось прочитать предмет (%s:%d)", __FILE__, __LINE__);
			SendMsgToChar(ShopMsg(ESM::kError) + "\r\n", ch);
			return;
		}

		obj_from_proto = false;
	}

	auto proto = (tmp_obj ? tmp_obj : GetObjectPrototype(item->vnum()).get());
	if (!proto) {
		log("SYSERROR : не удалось прочитать прототип (%s:%d)", __FILE__, __LINE__);
		SendMsgToChar(ShopMsg(ESM::kError) + "\r\n", ch);
		return;
	}

	// Блокируем продажу только для anti-класса ("Недоступен"): такую вещь нельзя
	// ни носить, ни взять (обжигает). Вещи с no-классом ("Неудобен") продаём:
	// носить их можно, к тому же в магазине покупают и чармисам (issue #3356).
	if (invalid_anti_class_proto(ch, proto)) {
		tell_to_char(keeper, ch, ShopMsg(ESM::kWrongClass).c_str());
		return;
	}

	long price = CalcSalePrice(*item, tmp_obj);
	if (quote && price != quote->price) {
		StaleOffer(ch);
		return;
	}
	if (!check_money(ch, price, currency)) {
		tell_to_char(keeper, ch, fmt::format(fmt::runtime(ShopMsg(ESM::kCantAfford)),
				fmt::arg("currency", MUD::Currencies().FindAvailableItem(currency).GetPluralName(grammar::ECase::kGen))).c_str());
		KeeperNoMoneyReaction(keeper, ch);
		return;
	}

	if ((!target.bag && ch->GetCarryingQuantity() + 1 > CAN_CARRY_N(ch))
		|| ((ch->GetCarryingWeight() + proto->get_weight()) > CAN_CARRY_W(ch))) {
		const auto &name = obj_from_proto
						   ? item->get_item_name(GET_MOB_VNUM(keeper), grammar::ECase::kAcc).c_str()
						   : tmp_obj->get_short_description().c_str();
		SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kHandsFull1)),
				fmt::arg("name", GET_NAME(ch))) + "\r\n", ch);
		SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kHandsFull2)),
				fmt::arg("item", name)) + "\r\n", ch);
		return;
	}

	int bought = 0;
	int total_money = 0;
	long total_temp_glory = 0;
	int sell_count = can_sell_count(item_index);

	const auto room = ch->in_room;
	ObjData::shared_ptr last_bought;
	int full = 0;
	bool refused = false;
	while (bought < item_count
		&& check_money(ch, price, currency)
		&& (target.bag || ch->GetCarryingQuantity() < CAN_CARRY_N(ch))
		&& (target.bag || ch->GetCarryingWeight() + proto->get_weight() <= CAN_CARRY_W(ch))
		&& (bought < sell_count || sell_count == -1)) {
		const bool shelf = !item->empty();
		const auto uid = quote ? selection.uid : item->uid();
		const auto ref = shelf ? world_objects.get_by_raw_ptr(GetObjFromShop(uid))
							   : world_objects.create_from_prototype_by_vnum(item->vnum());
		auto *obj = ref.get();
		if (!obj) {
			SendMsgToChar(ShopMsg(ESM::kError) + "\r\n", ch);
			break;
		}
		if (shelf) {
			// У каждого экземпляра на полке своя цена и свой вес (#3953).
			price = CalcSalePrice(*item, obj);
			if (!check_money(ch, price, currency)) {
				break;
			}
		} else {
			item->replace_descs(obj, GET_MOB_VNUM(keeper));
		}

		// До согласия сумки товар остаётся на полке, деньги остаются у покупателя.
		const auto available = [&]() {
			return !obj->get_extracted_list() && !obj->get_in_obj() && !obj->get_carried_by()
				&& !obj->get_worn_by() && obj->get_in_room() == kNowhere;
		};
		const auto can_store = [&]() {
			if (!available() || ch->purged() || ch->in_room != room || keeper->purged() || keeper->in_room != room
				|| !auto_bag::IsOpenBagOf(ch, target.bag.get()) || !check_money(ch, price, currency)) {
				return false;
			}
			const auto fit = CheckBagFit(obj, target.bag.get());
			if (fit == BagFit::kFull) {
				full = item_count - bought;
			}
			return fit == BagFit::kFits && ch->GetCarryingWeight() + obj->get_weight() <= CAN_CARRY_W(ch)
				&& CanTakeIntoBag(ch, obj);
		};
		const bool ready = !target.bag || can_store();
		if (ready) {
			load_otrigger(obj);
		}
		const bool accepted = ready && (!target.bag || (can_store()
			&& bloody::handle_transfer(ch, nullptr, obj, target.bag.get()) && can_store()
			&& drop_otrigger(obj, ch, kOtrigPutContainer) && can_store()
			&& put_otrigger(obj, ch, target.bag.get()) && can_store()));
		// Load and bag scripts may have moved an object, changed its price or
		// replaced the offer. Do not commit the trade using pre-trigger data.
		if (quote && accepted) {
			const auto current = ResolveOffer(m_items_list, *quote, by_id);
			if (current.number != item_num || current.uid != uid || ch->purged() || keeper->purged()
				|| ch->in_room != room || keeper->in_room != room || !check_money(ch, price, currency)
				|| (shelf && GetObjFromShop(uid) != obj) || CalcSalePrice(*item, obj) != quote->price) {
				if (!shelf && available()) {
					ExtractObjFromWorld(obj);
				}
				if (!ch->purged()) {
					StaleOffer(ch);
				}
				return;
			}
		}
		// При отказе оставляем вещь на полке. Если скрипт уже забрал её, убираем
		// запись, чтобы нельзя было купить тот же экземпляр второй раз.
		if (shelf && (accepted || !available())) {
			if (static_cast<size_t>(item_index) >= m_items_list.size() || m_items_list.node(item_index) != item
				|| (quote ? !item->offers().contains(uid) : item->uid() != uid) || GetObjFromShop(uid) != obj) {
				break;
			}
			item->remove_uid(uid);
			if (item->empty()) {
				m_items_list.remove(item_index);
			}
			remove_from_storage(obj);
		}
		if (!accepted || !available()) {
			if (!shelf && available()) {
				ExtractObjFromWorld(obj);
			}
			if (ch->purged() || keeper->purged() || ch->in_room != room || keeper->in_room != room) {
				return;
			}
			if (target.bag) {
				refused = true;
				SendMsgToChar(full ? "В сумке не хватает места.\r\n" : "Покупку нельзя положить в эту сумку.\r\n", ch);
			}
			break;
		}

		obj->set_vnum_zone_from(GetZoneVnumByCharPlace(ch));
		if (obj->has_flag(EObjFlag::kBindOnPurchase)) {
			obj->set_owner(ch->get_uid());
		}
		if (target.bag) {
			PreparePlayerPickup(ch, obj);
			PlaceObjIntoObj(obj, target.bag.get());
			obj->set_where_obj(EWhereObj::kBag);
		} else {
			PlaceObjToInventory(obj, ch);
			obj->set_where_obj(EWhereObj::kCharInventory);
		}
		last_bought = ref;
		// книги, купленные не за основную валюту (золото), не ломаются
		if (currency != currencies::kGold && EObjType::kBook == obj->get_type()) {
			obj->set_extra_flag(EObjFlag::kNofail);
		}
		if (currency == currencies::kGlory) {
			total_temp_glory += PayGlory(ch, price, proto->get_PName(grammar::ECase::kNom));
		} else {
			currencies::RemoveHand(*ch, currency, price);
			if (currency == currencies::kGold) {
				spent_since_boot += price;
			}
		}
		// трата валюты может затронуть систему дейликов
		if (DailyQuest::OnCurrencySpent(ch, currency, price)) {
			SendMsgToChar(ShopMsg(ESM::kHryvnReset) + "\r\n", ch);
		}
		++bought;

		total_money += price;
	}

	if (target.bag) {
		auto_bag::ReportBatch(ch, "Куплено", item_count, bought, full);
		if (!bought) {
			if (!sell_count) {
				tell_to_char(keeper, ch, ShopMsg(ESM::kSellNothing).c_str());
			}
			return;
		}
		act("Вы положили покупку в $o3.", false, ch, target.bag.get(), nullptr, kToChar);
	}

	if (bought < item_count && !refused) {
		std::string reply;
		if (!check_money(ch, price, currency)) {
			reply = fmt::format(fmt::runtime(ShopMsg(IsMale(ch) ? ESM::kCheaterMale : ESM::kCheaterFemale)),
					fmt::arg("count", bought));
		} else if (!target.bag && ch->GetCarryingQuantity() >= CAN_CARRY_N(ch)) {
			reply = fmt::format(fmt::runtime(ShopMsg(ESM::kCarryOnly)), fmt::arg("count", bought));
		} else if (ch->GetCarryingWeight() + proto->get_weight() > CAN_CARRY_W(ch)) {
			reply = fmt::format(fmt::runtime(ShopMsg(ESM::kLiftOnly)), fmt::arg("count", bought));
		} else if (bought > 0) {
			reply = fmt::format(fmt::runtime(ShopMsg(ESM::kSellOnly)), fmt::arg("count", bought));
		} else {
			reply = ShopMsg(ESM::kSellNothing);
		}

		tell_to_char(keeper, ch, reply.c_str());
	}
	const std::string suffix = MUD::Currencies().FindAvailableItem(currency).GetNameWithAmount(total_money, grammar::ECase::kAcc);

	tell_to_char(keeper, ch, fmt::format(fmt::runtime(ShopMsg(ESM::kPrice)),
			fmt::arg("amount", total_money), fmt::arg("currency", suffix)).c_str(),
			bought > 0 ? msdp::Category::kPayment : msdp::Category::kTell);
	if (total_temp_glory > 0) {
		SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kGloryPaid)),
				fmt::arg("temp", total_temp_glory), fmt::arg("const", total_money - total_temp_glory)) + "\r\n", ch);
	}

	if (auto *obj = last_bought.get()) {
		if ((obj->get_cost() * bought) > total_money) {
			mudlog(fmt::format("Персонаж {} купил предмет {} за {} при его стоимости {} и прайсе {}.",
							   ch->get_name(), GET_OBJ_VNUM(obj), total_money, obj->get_cost(), price),
				   CMP, kLvlImmortal, SYSLOG, true);
		}
		SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(IsMale(ch) ? ESM::kHappyOwnerMale : ESM::kHappyOwnerFemale)),
				fmt::arg("item", obj->item_count_message(bought, grammar::ECase::kGen))) + "\r\n", ch);
	}
}

// Text groups copies in one row. MSDP exposes each real copy at its own
// price; a catalog product is created only when it is purchased.
static void AddShelfOffers(msdp::TradeList &list, const shop_node &shop, const ItemNode &item,
						   int number, CharData *ch, const std::string &arg, ParseFilter *filter = nullptr) {
	if (!list) {
		return;
	}
	for (const auto &[uid, key] : item.offers()) {
		auto *obj = shop.GetObjFromShop(uid);
		if (obj && (arg.empty() || isname(arg, obj->get_short_description()) || isname(arg, obj->get_aliases()))
			&& (!filter || filter->check(obj, ch))) {
			list.add(key, number, obj->get_short_description(), CalcSalePrice(item, obj), 1,
					 "SHELF", uid == item.uid(), sight::diag_obj_timer(obj));
		}
	}
}

void shop_node::print_shop_list(CharData *ch, const std::string &arg, CharData *keeper) const {
	const auto keeper_vnum = GET_MOB_VNUM(keeper);
	msdp::TradeList offers(ch, msdp::Market::kShop, keeper, currency);
	SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kListHeader)), fmt::arg("currency", MUD::Currencies().FindAvailableItem(currency).GetPluralName(grammar::ECase::kNom))) + "\r\n"
				  "---------------------------------------------------------------------------\r\n", ch);
	int num = 1;
	std::stringstream out;
	std::string print_value;
	std::string name_value;

	for (size_t k = 0; k < m_items_list.size();) {
		int count = can_sell_count(num - 1);

		print_value.clear();
		name_value.clear();

		const auto &item = m_items_list.node(k);

		//Polud у проданных в магаз объектов отображаем в списке не значение из прототипа, а уже, возможно, измененное значение
		// чтобы не было в списках всяких "гриб @n1"
		if (item->empty()) {
			print_value = item->get_item_name(keeper_vnum);
			const auto rnum = obj_proto.get_rnum(item->vnum());
			if (obj_proto[rnum]->get_type() == EObjType::kLiquidContainer) {
				print_value += " с " + std::string(drinknames[obj_proto[rnum]->GetValue(ObjVal::EValueKey::kLiquidType)]);
			}
		} else {
			const ObjData *tmp_obj = get_from_shelve(k);
			if (tmp_obj) {
				print_value = tmp_obj->get_short_description();
				name_value = tmp_obj->get_aliases();
			}
		}

		std::string numToShow = (count == -1 || count > 999 ? ShopMsg(ESM::kBulk) : fmt::format("{}", count));

		// имхо вполне логично раз уж мы получаем эту надпись в ней и искать
		if (arg.empty()
			|| isname(arg, print_value)
			|| (!name_value.empty()
				&& isname(arg, name_value))) {
			if (item->empty()) {
				offers.add(item->catalog_offer(), num, print_value, get_sale_price(k), count, "CATALOG");
			} else {
				AddShelfOffers(offers, *this, *item, num, ch, arg);
			}
			auto color_count = std::count(print_value.begin(), print_value.end(), '&')*2 + 45;
			auto format_str = fmt::format("{}{}{}",  "{:4})  {:10}  {:<", color_count,"} {:8}\r\n");
			out << fmt::format(fmt::runtime(format_str), num++, numToShow, print_value, get_sale_price(k));
		} else {
			num++;
		}

		++k;
	}

	offers.send();
	page_string(ch->desc, out.str());
}

void shop_node::filter_shop_list(CharData *ch, char *argument, CharData *keeper) {
	const auto keeper_vnum = GET_MOB_VNUM(keeper);
	msdp::TradeList offers(ch, msdp::Market::kShop, keeper, currency);
	int num = 1;
	std::string print_value;
	std::string name_value;

	ParseFilter filter(ParseFilter::CLAN);

	if (!filter.parse_filter(ch, filter, argument)) {
			return;
	}

	SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kFilterSelection)),
			fmt::arg("filter", filter.print())) + "\r\n", ch);
	SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kFilterHeader)), fmt::arg("currency", MUD::Currencies().FindAvailableItem(currency).GetPluralName(grammar::ECase::kNom))) + "\r\n"
				  "---------------------------------------------------------------------------\r\n", ch);
	std::stringstream out;

	for (auto k = 0u; k < m_items_list.size(); k++) {
		int count = can_sell_count(num - 1);
		std::string numToShow = count == -1 ? ShopMsg(ESM::kBulk) : fmt::format("{}", count);

		print_value = "";
		name_value = "";

		const auto &item = m_items_list.node(k);

		//Polud у проданных в магаз объектов отображаем в списке не значение из прототипа, а уже, возможно, измененное значение
		// чтобы не было в списках всяких "гриб @n1"
		if (item->empty()) {
			print_value = item->get_item_name(keeper_vnum);
			const auto rnum = obj_proto.get_rnum(item->vnum());
			if (obj_proto[rnum]->get_type() == EObjType::kLiquidContainer) {
				print_value += " с " + std::string(drinknames[obj_proto[rnum]->GetValue(ObjVal::EValueKey::kLiquidType)]);
			}
			auto tmp_obj = world_objects.create_from_prototype_by_rnum(rnum);
			if (tmp_obj && filter.check(tmp_obj.get(), ch)) {
				offers.add(item->catalog_offer(), num, print_value, get_sale_price(k), count, "CATALOG");
				out << fmt::format("{:>4})  {:>10}  {:<47} {:>8}\r\n",
						 num, numToShow, print_value, get_sale_price(k));
			} 
			if (tmp_obj) {
				world_objects.remove(tmp_obj);
			}
		} else {
			ObjData *tmp_obj = get_from_shelve(k);
			if (tmp_obj) {
				if (filter.check(tmp_obj, ch)) {
					AddShelfOffers(offers, *this, *item, num, ch, {}, &filter);
					print_value = tmp_obj->get_short_description();
					name_value = tmp_obj->get_aliases();
					out << fmt::format("{:>4})  {:>10}  {:<47} {:>8}\r\n",
							   num, numToShow, print_value, CalcSalePrice(*item, tmp_obj));
				}
			} else {
				m_items_list.remove(k);    // remove from shop object that we cannot instantiate
				continue;
			}
		}
		num++;
	}
	offers.send();
	page_string(ch->desc, out.str());
}

void shop_node::process_cmd(CharData *ch, CharData *keeper, char *argument, const std::string &cmd) {
	std::string buffer(argument), buffer1;
	GetOneParam(buffer, buffer1);
	utils::Trim(buffer);

	if (!can_buy
		&& (cmd == "Продать"
			|| cmd == "Оценить")) {
		tell_to_char(keeper, ch, ShopMsg(ESM::kOwnSuppliers).c_str());

		return;
	}

	if (!*argument) {
		tell_to_char(keeper, ch, fmt::format(fmt::runtime(ShopMsg(ESM::kCmdWhat)),
				fmt::arg("cmd", cmd)).c_str());
		return;
	}

	if (buffer1.empty()) {
		return;
	}

	if (cmd == "Чинить" && buffer1 == "?")
	{
		auto* item = get_obj_in_list_vis(ch, buffer, ch->carrying);
		if (!item)
		{
			SendMsgToChar("Укажите одну вещь из инвентаря для оценки ремонта.\r\n", ch);
			return;
		}
		do_shop_cmd(ch, keeper, item, "Цена ремонта");
		return;
	}
	ObjData *source = nullptr;
	std::string request(argument);
	utils::Trim(request);
	if (cmd == "Продать" || cmd == "Оценить") {
		std::vector<std::string> words;
		SplitArgument(argument, words);
		const size_t item = is_number(buffer1.c_str()) ? 1 : 0;
		if (words.size() > item + 1 && (words[item + 1] == "из" || words[item + 1] == "from")) {
			if (words.size() != item + 3) {
				SendMsgToChar("Укажите одну сумку после «из».\r\n", ch);
				return;
			}
			source = auto_bag::FindOpenBag(ch, words.back());
			if (!source) {
				return;
			}
			if (cmd == "Продать") {
				ItemSelection selection;
				std::string rest;
				if (!selection.Parse(ch, argument, rest)) {
					return;
				}
				const auto selected = selection.Collect(ch, source->get_contains());
				if (selected.empty()) {
					SendMsgToChar("В этой сумке нет подходящих вещей.\r\n", ch);
					return;
				}
				const auto bag = world_objects.get_by_raw_ptr(source);
				int sold = 0;
				for (const auto &obj : selected) {
					if (ch->purged() || !auto_bag::IsOpenBagOf(ch, bag.get())) {
						break;
					}
					if (obj->get_extracted_list() || obj->get_in_obj() != source) {
						continue;
					}
					do_shop_cmd(ch, keeper, obj.get(), cmd, source);
					if (obj->get_in_obj() != source) {
						++sold;
					}
				}
				auto_bag::ReportBatch(ch, "Продано", selected.size(), sold);
				return;
			}
			// Не искать одноименные вещи в инвентаре, если в сумке их нет.
			request = buffer = words[item];
		}
	}
	auto *items = source ? source->get_contains() : ch->carrying;
	if (source && !items) {
		SendMsgToChar("В сумке ничего нет.\r\n", ch);
		return;
	}

	if (is_number(buffer1.c_str())) {
		int n = 0;
		if (std::from_chars(buffer1.data(), buffer1.data() + buffer1.size(), n).ec != std::errc{} || n < 1) {
			SendMsgToChar("Укажите положительное количество предметов.\r\n", ch);
			return;
		}

		ObjData *obj = get_obj_in_list_vis(ch, buffer, items);

		if (!obj) {
			SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kNoItem)),
					fmt::arg("item", buffer.empty() ? buffer1 : buffer)) + "\r\n", ch);
			return;
		}

		while (obj && n > 0) {
			const auto obj_next = get_obj_in_list_vis(ch, buffer, obj->get_next_content());
			do_shop_cmd(ch, keeper, obj, cmd, source);
			obj = obj_next;
			n--;
		}
	} else {
		int i, dotmode = ParseAllPrefix(request);
		const auto &buffer2 = request;
		switch (dotmode) {
			case kFindIndiv: {
				const auto obj = get_obj_in_list_vis(ch, buffer2, items);

				if (!obj) {
					if (cmd == "Чинить" && utils::IsAbbr(argument, "экипировка")) {
						for (i = 0; i < EEquipPos::kNumEquipPos; i++) {
							if (ch->equipment[i]) {
								do_shop_cmd(ch, keeper, ch->equipment[i], cmd);
							}
						}
						return;
					}
					SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kNoItem)),
							fmt::arg("item", buffer2)) + "\r\n", ch);
					return;
				}

				do_shop_cmd(ch, keeper, obj, cmd, source);
			}

				break;

			case kFindAll: {
				ObjData *obj_next = nullptr;
				for (auto obj = items; obj; obj = obj_next) {
					obj_next = obj->get_next_content();
					if (source && !sight::CanSeeObj(ch, obj)) {
						continue;
					}
					do_shop_cmd(ch, keeper, obj, cmd, source);
				}
			}

				break;

			case kFindAlldot: {
				if (buffer2.empty()) {
					SendMsgToChar("Укажите название предмета после «все.».\r\n", ch);
					return;
				}
				auto obj = get_obj_in_list_vis(ch, buffer2, items);
				if (!obj) {
					SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kNoItem)),
							fmt::arg("item", buffer2)) + "\r\n", ch);
					return;
				}

				while (obj) {
					const auto obj_next = get_obj_in_list_vis(ch, buffer2, obj->get_next_content());
					do_shop_cmd(ch, keeper, obj, cmd, source);
					obj = obj_next;
				}
			}
				break;

			default: break;
		};
	}
}

void shop_node::process_ident(CharData *ch, CharData *keeper, char *argument, const std::string &cmd) {
	std::string buffer(argument);
	utils::Trim(buffer);

	if (buffer.empty()) {
		tell_to_char(keeper, ch, ShopMsg(ESM::kIdentWhat).c_str());
		return;
	}

	unsigned item_num = 0;
	if (is_number(buffer.c_str())) {
		// характеристики 5
		try {
			item_num = std::stoul(buffer);
		}
		catch (std::exception &) {
		}
	} else {
		// характеристики меч
		item_num = get_item_num(buffer, GET_MOB_VNUM(keeper));
	}

	if (!item_num
		|| item_num > items_list().size()) {
		tell_to_char(keeper, ch, ShopMsg(ESM::kNoSuchItem).c_str());
		return;
	}

	const auto item_index = item_num - 1;

	const ObjData *ident_obj = nullptr;
	ObjData *tmp_obj = nullptr;
	const auto &item = m_items_list.node(item_index);
	if (item->empty()) {
		const auto vnum = GET_MOB_VNUM(keeper);
		if (item->has_desc(vnum)) {
			tmp_obj = world_objects.create_from_prototype_by_vnum(item->vnum()).get();
			item->replace_descs(tmp_obj, vnum);
			ident_obj = tmp_obj;
		} else {
			const auto rnum = obj_proto.get_rnum(item->vnum());
			const auto object = world_objects.create_raw_from_prototype_by_rnum(rnum);
			ident_obj = tmp_obj = object.get();
		}
	} else {
		ident_obj = get_from_shelve(item_index);
	}

	if (!ident_obj) {
		log("SYSERROR : не удалось получить объект (%s:%d)", __FILE__, __LINE__);
		SendMsgToChar(ShopMsg(ESM::kError) + "\r\n", ch);
		return;
	}

	if (cmd == "Рассмотреть") {
		std::stringstream tell;
		tell << fmt::format(fmt::runtime(ShopMsg(ESM::kInspectIntro)),
				fmt::arg("item", ident_obj->get_short_description()),
				fmt::arg("type", item_types[ident_obj->get_type()])) << "\r\n";
		tell << sight::diag_weapon_to_char(ident_obj, true);
		tell << sight::diag_timer_to_char(ident_obj);

		if (CanUseFeat(ch, EFeat::kSkilledTrader)) {
			char mat[kMaxInputLength];
			sprinttype(ident_obj->get_material(), material_name, mat);
			tell << fmt::format(fmt::runtime(ShopMsg(ESM::kMaterial)), fmt::arg("material", mat)) << "\r\n";
		}

		tell_to_char(keeper, ch, tell.str().c_str());

		// если есть расширенное описание - показываем отдельно
		// т.к. в магазине можно обратиться к объекту по номеру -> неизвестно под каким именени обратились к объекту
		// поэтому пытаемся найти расширенное описание по алиасам
		const char *desc = sight::find_exdesc(ident_obj->get_aliases().c_str(), ident_obj->get_ex_description());
		if (desc && strlen(desc)) {
			tell.str(std::string());
			tell << fmt::format(fmt::runtime(ShopMsg(ESM::kInspectExdesc)),
					fmt::arg("item", ident_obj->get_short_description())) << "\r\n";
			tell << desc;
			SendMsgToChar(tell.str().c_str(), ch);
		}

		if (invalid_anti_class(ch, ident_obj)
			|| invalid_unique(ch, ident_obj)
			|| NamedStuff::check_named(ch, ident_obj, 0)) {
			tell_to_char(keeper, ch, ShopMsg(ESM::kCantCarry).c_str());
		}
	}

	if (cmd == "Характеристики") {
		if (currencies::GetHand(*ch, currencies::kGold) < IDENTIFY_COST) {
			tell_to_char(keeper, ch, ShopMsg(ESM::kNoMoney).c_str());
			KeeperNoMoneyReaction(keeper, ch);
		} else {
			tell_to_char(keeper, ch, fmt::format(fmt::runtime(ShopMsg(ESM::kIdentCost)),
					fmt::arg("amount", IDENTIFY_COST),
					fmt::arg("currency", MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(IDENTIFY_COST, grammar::ECase::kNom).c_str())).c_str());

			SendMsgToChar(fmt::format(fmt::runtime(ShopMsg(ESM::kIdentResult)),
					fmt::arg("item", ident_obj->get_PName(grammar::ECase::kNom))) + "\r\n", ch);
			MortShowObjValues(ident_obj, ch, 200);
			currencies::RemoveHand(*ch, currencies::kGold, IDENTIFY_COST);
		}
	}

	if (tmp_obj) {
		ExtractObjFromWorld(tmp_obj);
	}
}

void shop_node::clear_store() {
	using to_remove_list_t = std::list<ObjData *>;
	to_remove_list_t to_remove;
	for (const auto &stored_item : m_storage) {
		to_remove.push_back(stored_item.first);
	}

	m_storage.clear();

	for (const auto &item : to_remove) {
		ExtractObjFromWorld(item);
	}
}

void shop_node::remove_from_storage(ObjData *object) {
	m_storage.remove(object);
}

ObjData *shop_node::GetObjFromShop(uid_t uid) const {
	return m_storage.get_by_uid(uid);
}

long CalcSalePrice(const ItemNode &node, const CObjectPrototype *shelf_item) {
	if (node.empty() || !shelf_item) {
		return node.get_price();
	}

	return shelf_item->get_cost();
}

long shop_node::get_sale_price(const size_t index) const {
	const auto &node = m_items_list.node(index);
	return CalcSalePrice(*node, node->empty() ? nullptr : get_from_shelve(index));
}

ObjData *shop_node::get_from_shelve(const size_t index) const {
	const auto node = m_items_list.node(index);
	const auto uid = node->uid();
	if (ItemNode::NO_UID == uid) {
		mudlog(fmt::format("ERROR: get_from_shelve: вернул NULL, index: {}", index),
			   LogMode::BRF, kLvlImplementator, SYSLOG, true);
		return nullptr;
	}

	return m_storage.get_by_uid(uid);
}

unsigned shop_node::get_item_num(std::string &item_name, int keeper_vnum) const {
	int num = 1;
	if (!item_name.empty() && a_isdigit(item_name[0])) {
		std::string::size_type dot_idx = item_name.find_first_of('.');
		if (dot_idx != std::string::npos) {
			std::string first_param = item_name.substr(0, dot_idx);
			item_name.erase(0, ++dot_idx);
			if (is_number(first_param.c_str())) {
				try {
					num = std::stol(first_param, nullptr, 10);
				}
				catch (const std::exception &) {
					return 0;
				}
			}
		}
	}

	int count = 0;
	std::string name_value = "";
	std::string print_value;
	for (unsigned i = 0; i < items_list().size(); ++i) {
		print_value = "";
		const auto &item = m_items_list.node(i);
		if (item->empty()) {
			name_value = utils::RemoveColors(item->get_item_name(keeper_vnum));
			const auto rnum = obj_proto.get_rnum(item->vnum());
			if (obj_proto[rnum]->get_type() == EObjType::kLiquidContainer) {
				name_value += " " + std::string(drinknames[obj_proto[rnum]->GetValue(ObjVal::EValueKey::kLiquidType)]);
			}
		} else {
			ObjData *tmp_obj = get_from_shelve(i);
			if (!tmp_obj) {
				continue;
			}
			name_value = tmp_obj->get_aliases();
			print_value = tmp_obj->get_short_description();
		}

		if (isname(item_name, name_value) || isname(item_name, print_value)) {
			++count;
			if (count == num) {
				return ++i;
			}
		}
	}

	return 0;
}

int shop_node::can_sell_count(const int item_index) const {
	const auto &item = m_items_list.node(item_index);
	if (!item->empty()) {
		return static_cast<int>(item->size());
	} else {
		const auto rnum = obj_proto.get_rnum(item->vnum());
		int numToSell = obj_proto[rnum]->get_max_in_world();
		if (numToSell == 0) {
			return numToSell;
		}

		if (numToSell != -1) {
			numToSell -=
				MIN(numToSell, obj_proto.actual_count(rnum));    //считаем не только онлайн, но и то что в ренте
		}

		return numToSell;
	}
}

void shop_node::put_item_to_shop(ObjData *obj) {
	for (auto index = 0u; index < m_items_list.size(); ++index) {
		const auto &item = m_items_list.node(index);
		if (item->vnum() == obj->get_vnum()) {
			if (item->empty()) {
				ExtractObjFromWorld(obj);
				return;
			} else {
				ObjData *tmp_obj = get_from_shelve(index);
				if (!tmp_obj) {
					continue;
				}

				if (obj->get_type() != EObjType::kMagicComponent //а у них всех один рнум
					|| obj->get_short_description() == tmp_obj->get_short_description()) {
					item->add_uid(obj->get_unique_id());
					put_to_storage(obj);
					return;
				}
			}
		}
	}
	add_item(obj->get_vnum(), obj->get_cost(), obj->get_unique_id());

	put_to_storage(obj);
}

long get_sell_price(ObjData *obj) {
	long cost = obj->get_cost();
	long cost_obj = obj->get_cost();
	int timer = obj_proto[obj->get_rnum()]->get_timer();
	if (timer < obj->get_timer()) {
		obj->set_timer(timer);
	}
	cost = timer <= 0 ? 1 : (long) cost * ((float) obj->get_timer() / (float) timer); //учтем таймер

	// если цена продажи, выше, чем стоймость предмета
	if (cost > cost_obj) {
		cost = cost_obj;
	}

	return std::max(1L, cost);
}

void shop_node::do_shop_cmd(CharData *ch, CharData *keeper, ObjData *obj, std::string cmd, ObjData *source) {
	if (!obj) {
		return;
	}

	int rnum = obj->get_rnum();
	if (rnum < 0
		|| (source && (obj->get_in_obj() != source || obj->get_type() == EObjType::kMoney
			|| system_obj::is_purse(obj) || IS_CORPSE(obj)))
		|| obj->has_flag(EObjFlag::kArmored)
		|| obj->has_flag(EObjFlag::kSharpen)
		|| obj->has_flag(EObjFlag::kNodrop)) {
		tell_to_char(keeper, ch, ShopMsg(ESM::kWontDeal).c_str());
		return;
	}

	if (obj->GetPotionValueKey(ObjVal::EValueKey::kCurCharges) <= 0
		&& (obj->get_type() == EObjType::kWand
			|| obj->get_type() == EObjType::kStaff)) {
		tell_to_char(keeper, ch, ShopMsg(ESM::kNoUsedItems).c_str());
		return;
	}

	const bool preview = cmd == "Цена ремонта";
	if (obj->get_type() == EObjType::kContainer
		&& cmd != "Чинить" && !preview) {
		if (obj->get_contains()) {
			tell_to_char(keeper, ch, ShopMsg(ESM::kNoPigInPoke).c_str());
			return;
		}
	}

	long buy_price = obj->get_cost();
	// валюта выплаты при скупке: валюта магазина, если её разрешено выдавать; иначе золото
	const std::string &payout_currency =
		(currencies::IsGlory(currency) || !MUD::Currencies().FindAvailableItem(currency).MerchantPayout())
		? currencies::kGold : currency;

	// Для оценки ремонта не считаем цену продажи. get_sell_price может сократить таймер вещи.
	if (!preview)
	{
		const auto sale_price = get_sell_price(obj);
		if (!CanUseFeat(ch, EFeat::kSkilledTrader))
		{
			buy_price = std::min(sale_price, std::max(1L, (buy_price * profit) / 100));
		}
		else
		{
			buy_price = sale_price;
		}
	}

	if (cmd == "Оценить") {
		if (bloody::is_bloody(obj)) {
			tell_to_char(keeper, ch, ShopMsg(ESM::kBloodyValue).c_str());
			return;
		}

		// Условия те же, что в ветке "Продать": иначе торговец называл цену за предмет, который
		// потом отказывался брать. Дешёвая вещь схлопывается до одной куны ("кожаная фляга" за
		// две куны при любом profit), а продажа за куну и меньше запрещена -- вот он и обещал
		// то, чего не сделает.
		if (obj->has_flag(EObjFlag::kNosell)
			|| obj->has_flag(EObjFlag::kNamed)
			|| obj->has_flag(EObjFlag::kRepopDecay)
			|| obj->has_flag(EObjFlag::kZonedecay)
			|| buy_price <= 1) {
			tell_to_char(keeper, ch, ShopMsg(ESM::kWontBuy).c_str());
			return;
		} else {
			tell_to_char(keeper, ch, fmt::format(fmt::runtime(ShopMsg(ESM::kValueOffer)),
					fmt::arg("item", obj->get_PName(grammar::ECase::kAcc)), fmt::arg("amount", buy_price),
					fmt::arg("currency", MUD::Currencies().FindAvailableItem(payout_currency).GetNameWithAmount(buy_price, grammar::ECase::kNom).c_str())).c_str());
		}
	}

	if (cmd == "Продать") {
		if (obj->has_flag(EObjFlag::kNosell)
			|| obj->has_flag(EObjFlag::kNamed)
			|| obj->has_flag(EObjFlag::kRepopDecay)
			|| (buy_price <= 1)
			|| obj->has_flag(EObjFlag::kZonedecay)
			|| bloody::is_bloody(obj)) {
			if (bloody::is_bloody(obj)) {
				tell_to_char(keeper, ch, ShopMsg(ESM::kBloodySell).c_str());
			} else {
				tell_to_char(keeper, ch, ShopMsg(ESM::kWontBuy).c_str());
			}

			return;
		} else {
			if (source) {
				RemoveObjFromObj(obj);
				ch->SetFlag(EPlrFlag::kCrashSave);
			} else {
				RemoveObjFromChar(obj);
			}
			tell_to_char(keeper, ch, fmt::format(fmt::runtime(ShopMsg(ESM::kSellPaid)),
					fmt::arg("item", obj->get_PName(grammar::ECase::kAcc)), fmt::arg("amount", buy_price),
					fmt::arg("currency", MUD::Currencies().FindAvailableItem(payout_currency).GetNameWithAmount(buy_price, grammar::ECase::kNom).c_str())).c_str());
			currencies::AddHand(*ch, payout_currency, buy_price);
			obj->set_where_obj(EWhereObj::kSeller);
			put_item_to_shop(obj);  // Может удалить объект, если лавка торгует его прототипом.
		}
	}
	if (cmd == "Чинить" || preview) {
		const int repair = obj->get_maximum_durability() - obj->get_current_durability();
		if (bloody::is_bloody(obj)) {
			tell_to_char(keeper, ch, ShopMsg(ESM::kBloodyRepair).c_str());
			return;
		}

		if (repair <= 0) {
			tell_to_char(keeper, ch, fmt::format(fmt::runtime(ShopMsg(ESM::kNoRepairNeeded)),
					fmt::arg("item", obj->get_PName(grammar::ECase::kAcc))).c_str());
			return;
		}

		int repair_price = std::max(1, obj->get_cost() * repair / std::max(1, obj->get_maximum_durability()));
		switch (obj->get_material()) {
			case EObjMaterial::kBulat:
			case EObjMaterial::kCrystal:
			case EObjMaterial::kDiamond:
			case EObjMaterial::kForgedSteel: repair_price *= 2;
				break;

			case EObjMaterial::kHardWood:
			case EObjMaterial::kPreciousMetel:
			case EObjMaterial::kGlass:
			case EObjMaterial::kBronze:
			case EObjMaterial::kCeramic:
			case EObjMaterial::kBone:
			case EObjMaterial::kOrganic: repair_price += MAX(1, repair_price / 2);
				break;

			case EObjMaterial::kIron:
			case EObjMaterial::kSteel:
			case EObjMaterial::kSkin:
			case EObjMaterial::kCloth:
				//repair_price = repair_price;
				break;

			default:
				//repair_price = repair_price;
				break;
		}

		if (repair_price <= 0
			|| obj->has_flag(EObjFlag::kDecay)
			|| obj->has_flag(EObjFlag::kNosell)
			|| obj->has_flag(EObjFlag::kNodrop)) {
			tell_to_char(keeper, ch, fmt::format(fmt::runtime(ShopMsg(ESM::kWontRepair)),
					fmt::arg("item", obj->get_PName(grammar::ECase::kAcc))).c_str());
			return;
		}
		std::string tell = fmt::format(fmt::runtime(ShopMsg(ESM::kRepairCost)),
				fmt::arg("item", obj->get_PName(grammar::ECase::kGen)), fmt::arg("amount", repair_price),
				fmt::arg("currency", MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(repair_price, grammar::ECase::kNom).c_str()));
		tell_to_char(keeper, ch, tell.c_str());

		if (preview && !msdp::ConfirmRepair(ch, keeper, obj, privilege::IsGod(ch) ? 0 : repair_price, repair))
		{
			return;
		}
		if (!privilege::IsGod(ch) && repair_price > currencies::GetHand(*ch, currencies::kGold)) {
			msdp::ActionRefused(ch, "INSUFFICIENT_FUNDS");
			act(ShopMsg(ESM::kCantAffordRepair).c_str(), false, ch, 0, 0, kToChar);
			return;
		}

		if (!privilege::IsGod(ch)) {
			currencies::RemoveHand(*ch, currencies::kGold, repair_price);
		}

		act(ShopMsg(ESM::kRepaired).c_str(), false, keeper, obj, 0, kToRoom);

		obj->set_current_durability(obj->get_maximum_durability());
		msdp::RepairCompleted(ch);
	}
}
}
