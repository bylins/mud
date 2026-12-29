#include <fmt/format.h>

#include "engine/ui/cmd/do_put.h"
#include "engine/core/obj_handler.h"
#include "administration/privilege.h"
#include "gameplay/mechanics/auto_bag.h"
#include "utils/utils_string.h"

#include "gameplay/mechanics/depot.h"
#include "gameplay/mechanics/inventory.h"
#include "engine/core/target_resolver.h"
#include "gameplay/mechanics/sight.h"
#include "engine/entities/char_data.h"
#include "engine/db/world_objects.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/fight/pk.h"
#include "gameplay/clans/house.h"
#include "engine/core/utils_char_obj.inl"
#include "engine/db/global_objects.h"

ObjData::shared_ptr CreateCurrencyObj(long quantity);
ObjData::shared_ptr CreateCurrencyObj(long quantity, int currency_vnum);

namespace {
// Предмет-деньги в валюте vnum: у кун своё оформление, остальные валюты -- по реестру.
ObjData::shared_ptr MakeMoneyObj(long amount, int vnum) {
	return vnum == currencies::kGoldVnum ? CreateCurrencyObj(amount) : CreateCurrencyObj(amount, vnum);
}
} // namespace

// чтобы словить невозможность положить в клан-сундук,
// иначе при пол все сун будет спам на каждый предмет, мол низя
// 0 - все ок, 1 - нельзя положить и дальше не обрабатывать (для кланов), 2 - нельзя положить и идти дальше
int perform_put(CharData *ch, ObjData::shared_ptr obj, ObjData *cont, ObjData *source = nullptr) {
	const auto room = ch->in_room;
	auto can_repack = [&]() {
		if (ch->purged() || ch->in_room != room || obj->get_extracted_list() || obj->get_in_obj() != source
			|| !auto_bag::IsOpenBagOf(ch, source) || !auto_bag::IsOpenBagOf(ch, cont) || source == cont) {
			return false;
		}
		// Вес инвентаря растёт только при переносе из надетой сумки в переносимую.
		if (source->get_worn_by() == ch && cont->get_carried_by() == ch && !privilege::IsImmortal(ch)
			&& ch->GetCarryingWeight() + obj->get_weight() > CAN_CARRY_W(ch)) {
			SendMsgToChar("Вы не можете нести такой вес.\r\n", ch);
			return false;
		}
		return true;
	};
	if (source && !can_repack()) {
		return 2;
	}
	if (!bloody::handle_transfer(ch, nullptr, obj.get(), cont)) {
		return 2;
	}

	// если кладем в клановый сундук
	if (Clan::is_clan_chest(cont)) {
		if (!Clan::PutChest(ch, obj.get(), cont)) {
			if (!drop_otrigger(obj.get(), ch, kOtrigPutContainer)) {
				return 2;
			}
			if (!put_otrigger(obj.get(), ch, cont)) {
				return 2;
			}
			return 1;
		}
		return 0;
	}

	// клан-хранилище под ингры
	if (ClanSystem::is_ingr_chest(cont)) {
		if (!Clan::put_ingr_chest(ch, obj.get(), cont)) {
			if (!drop_otrigger(obj.get(), ch, kOtrigPutContainer)) {
				return 2;
			}
			if (!put_otrigger(obj.get(), ch, cont)) {
				return 2;
			}
			return 1;
		}
		return 0;
	}

	// персональный сундук
	if (Depot::is_depot(cont)) {
		if (!Depot::put_depot(ch, obj)) {
			if (!drop_otrigger(obj.get(), ch, kOtrigPutContainer)) {
				return 2;
			}
			if (!put_otrigger(obj.get(), ch, cont)) {
				return 2;
			}
			return 1;
		}
		return 0;
	}

	const auto fit = CheckBagFit(obj.get(), cont);
	if (fit == BagFit::kFull) {
		act("$O : $o не помещается туда.", false, ch, obj.get(), cont, kToChar);
	}
	else if (fit == BagFit::kNotEmpty) {
		SendMsgToChar(ch, "В %s что-то лежит.\r\n", obj->get_PName(grammar::ECase::kPre).c_str());
	}
	else if (fit == BagFit::kForbidden) {
		act("Неведомая сила помешала положить $o3 в $O3.", false, ch, obj.get(), cont, kToChar);
	}
	else {
		ObjData *temp = nullptr;

		if (!drop_otrigger(obj.get(), ch, kOtrigPutContainer)
			|| (source && (!can_repack() || CheckBagFit(obj.get(), cont) != BagFit::kFits))
			|| !put_otrigger(obj.get(), ch, cont)
			|| (source && (!can_repack() || CheckBagFit(obj.get(), cont) != BagFit::kFits))) {
			return 2;
		}
		if (source) {
			RemoveObjFromObj(obj.get());
			PlaceObjIntoObj(obj.get(), cont);
			if (!ch->IsNpc()) {
				ch->SetFlag(EPlrFlag::kCrashSave);
			}
			act("Вы переложили $o3 в $O3.", false, ch, obj.get(), cont, kToChar);
			act("$n переложил$g $o3 в $O3.", true, ch, obj.get(), cont, kToRoom | kToArenaListen);
			return 0;
		}
		RemoveObjFromChar(obj.get());
		// чтобы там по 1 куне гор не было, чару тож возвращается на счет, а не в инвентарь кучкой
		if (obj->get_type() == EObjType::kMoney && obj->get_rnum() == 0) {
			ObjData *obj_next;
			int money = obj->GetValue(ObjVal::EValueKey::kMoneyAmount);
			const int vnum = currencies::MoneyObjCurrency(*obj).GetId();

			for (temp = cont->get_contains(); temp; temp = obj_next) {
				obj_next = temp->get_next_content();
				// Сливается только одна валюта с той же: иначе чужая валюта сменила бы номинал.
				if (temp->get_type() == EObjType::kMoney
					&& currencies::MoneyObjCurrency(*temp).GetId() == vnum) {
					// тут можно просто в поле прибавить, но там описание для кун разное от кол-ва
					money += temp->GetValue(ObjVal::EValueKey::kMoneyAmount);
					ExtractObjFromWorld(temp);
					temp = MakeMoneyObj(money, vnum).get();
					break;
				}
			}
		}
		if (temp) {
			PlaceObjIntoObj(temp, cont);
		} else {
			PlaceObjIntoObj(obj.get(), cont);
		}
		act("$n положил$g $o3 в $O3.", true, ch, obj.get(), cont, kToRoom | kToArenaListen);

		// Yes, I realize this is strange until we have auto-equip on rent. -gg
		if (obj->has_flag(EObjFlag::kNodrop) && !cont->has_flag(EObjFlag::kNodrop)) {
			cont->set_extra_flag(EObjFlag::kNodrop);
			act("Вы почувствовали что-то странное, когда положили $o3 в $O3.",
				false, ch, obj.get(), cont, kToChar);
		} else
			act("Вы положили $o3 в $O3.", false, ch, obj.get(), cont, kToChar);
		// Слитые деньги легли в контейнер новым предметом, а положенный нигде не лежит -- убираем.
		if (temp) {
			ExtractObjFromWorld(obj.get());
		}
		return 0;
	}
	return 2;
}

void DoRepack(CharData *ch, char *argument, int, int) {
	std::string rest;
	ItemSelection request;
	if (!request.Parse(ch, argument, rest)) {
		return;
	}
	const auto from = utils::ExtractFirstArgumentLower(rest, rest);
	const auto source_name = utils::ExtractFirstArgumentLower(rest, rest);
	const auto into = utils::ExtractFirstArgumentLower(rest, rest);
	const auto target_name = utils::ExtractFirstArgumentLower(rest, rest);
	if ((from != "из" && from != "from") || source_name.empty() || target_name.empty()
		|| (into != "в" && into != "into" && into != "to") || !rest.empty()) {
		SendMsgToChar("Формат: переложить [количество] предмет из сумки в другую. Например: переложить нож из сундук в мешок.\r\n", ch);
		return;
	}

	const auto source = world_objects.get_by_raw_ptr(auto_bag::FindOpenBag(ch, source_name));
	if (!source) {
		return;
	}
	const auto target = world_objects.get_by_raw_ptr(auto_bag::FindOpenBag(ch, target_name));
	if (!target) {
		return;
	}
	if (source == target) {
		SendMsgToChar("Вы указали одну и ту же сумку.\r\n", ch);
		return;
	}

	const auto selected = request.Collect(ch, source->get_contains());
	if (selected.empty()) {
		SendMsgToChar("В этой сумке нет подходящих вещей.\r\n", ch);
		return;
	}
	const auto room = ch->in_room;
	int moved = 0, full = 0;
	for (const auto &item : selected) {
		if (ch->purged() || ch->in_room != room || !auto_bag::IsOpenBagOf(ch, source.get())
			|| !auto_bag::IsOpenBagOf(ch, target.get())) {
			break;
		}
		if (item->get_in_obj() != source.get() || item->get_extracted_list()) {
			continue;
		}
		if (perform_put(ch, item, target.get(), source.get()) == 0) {
			++moved;
		} else if (!ch->purged() && item->get_in_obj() == source.get()
				   && auto_bag::IsOpenBagOf(ch, target.get()) && CheckBagFit(item.get(), target.get()) == BagFit::kFull) {
			++full;
		}
	}
	auto_bag::ReportBatch(ch, "Переложено", selected.size(), moved, full);
}

void do_put(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	char arg1[kMaxInputLength];
	char arg2[kMaxInputLength];
	char arg3[kMaxInputLength];
	char arg4[kMaxInputLength];
	ObjData *next_obj, *cont;
	CharData *tmp_char;
	int obj_dotmode, cont_dotmode, found = 0, howmany = 1, money_mode = false;
	int selected = 0, stored = 0;
	char *theobj, *thecont, *theplace;
	int where_bits = EFind::kObjInventory | EFind::kObjEquip | EFind::kObjRoom;

	argument = two_arguments(argument, arg1, arg2);
	argument = two_arguments(argument, arg3, arg4);

	if (is_number(arg1)) {
		howmany = atoi(arg1);
		theobj = arg2;
		thecont = arg3;
		theplace = arg4;
	} else {
		theobj = arg1;
		thecont = arg2;
		theplace = arg3;
	}

	if (isname(theplace, "земля комната room ground"))
		where_bits = EFind::kObjRoom;
	else if (isname(theplace, "инвентарь inventory"))
		where_bits = EFind::kObjInventory;
	else if (isname(theplace, "экипировка equipment"))
		where_bits = EFind::kObjEquip;

	// "положить <сумма> <валюта> <контейнер>": кунам хватает и "coin"/"кун", прочие валюты -- по
	// названию и только с суммой. Деньги в контейнере -- предмет-деньги, поэтому положить можно лишь
	// валюту с разрешением obj (то же, что бросить на землю); слава предметом не бывает никогда.
	const currencies::CurrencyInfo *money_cur = nullptr;
	if (theobj && (utils::IsAbbr("coin", theobj) || utils::IsAbbr("кун", theobj))) {
		money_cur = &MUD::Currency(currencies::kGoldVnum);
	} else if (is_number(arg1) && theobj && *theobj) {
		money_cur = currencies::FindBySearch(theobj);
	}
	if (money_cur) {
		money_mode = true;
		if (howmany <= 0) {
			SendMsgToChar("Следует указать чиста конкретную сумму.\r\n", ch);
			return;
		}
		if (currencies::IsGlory(money_cur->GetId()) || !money_cur->IsObjectable()) {
			SendMsgToChar("Эту валюту нельзя положить в контейнер.\r\n", ch);
			return;
		}
		if (currencies::GetHand(*ch, money_cur->GetId()) < howmany) {
			SendMsgToChar("Нет у вас такой суммы.\r\n", ch);
			return;
		}
		obj_dotmode = kFindIndiv;
	} else
		obj_dotmode = ParseAllPrefix(theobj);

	cont_dotmode = ParseAllPrefix(thecont);

	if (!*theobj)
		SendMsgToChar("Положить что и куда?\r\n", ch);
	else if (cont_dotmode != kFindIndiv)
		SendMsgToChar("Вы можете положить вещь только в один контейнер.\r\n", ch);
	else if (!*thecont) {
		SendMsgToChar(fmt::format("Куда вы хотите положить '{}'?\r\n", theobj), ch);
	} else {
		generic_find(thecont, where_bits, ch, &tmp_char, &cont);
		if (!cont) {
			SendMsgToChar(fmt::format("Вы не видите здесь '{}'.\r\n", thecont), ch);
		} else if (cont->get_type() != EObjType::kContainer) {
			act("В $o3 нельзя ничего положить.", false, ch, cont, nullptr, kToChar);
		} else if (IS_SET(cont->GetValue(ObjVal::EValueKey::kContainerFlags), (EContainerFlag::kShutted))) {
			act("$o0 закрыт$A!", false, ch, cont, nullptr, kToChar);
		} else {
			if (obj_dotmode == kFindIndiv)    // put <obj> <container>
			{
				if (money_mode) {
					if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoItem)) {
						act("Неведомая сила помешала вам сделать это!!", false,
							ch, nullptr, nullptr, kToChar);
						return;
					}

					const int vnum = money_cur->GetId();
					const auto obj = MakeMoneyObj(howmany, vnum);

					if (!obj) {
						return;
					}

					PlaceObjToInventory(obj.get(), ch);
					currencies::RemoveHand(*ch, vnum, howmany);

					// если положить не удалось - возвращаем все взад
					if (perform_put(ch, obj, cont)) {
						RemoveObjFromChar(obj.get());
						ExtractObjFromWorld(obj.get());
						currencies::AddHand(*ch, vnum, howmany);
						return;
					}
				} else {
					auto obj = get_obj_in_list_vis(ch, theobj, ch->carrying);
					if (!obj) {
						SendMsgToChar(fmt::format("У вас нет '{}'.\r\n", theobj), ch);
					} else if (obj == cont) {
						SendMsgToChar("Вам будет трудно запихнуть вещь саму в себя.\r\n", ch);
					} else {
						while (obj && howmany--) {
							auto next_item = obj->get_next_content();
							const auto object_ptr = world_objects.get_by_raw_ptr(obj);
							++selected;
							const auto result = perform_put(ch, object_ptr, cont);
							stored += (result == 0);
							if (result == 1) {
								return;
							}
							obj = get_obj_in_list_vis(ch, theobj, next_item);
						}
					}
				}
			} else {
				for (auto obj = ch->carrying; obj; obj = next_obj) {
					next_obj = obj->get_next_content();
					if (obj != cont
						&& sight::CanSeeObj(ch, obj)
						&& (obj_dotmode == kFindAll
							|| isname(theobj, obj->get_aliases())
							|| CHECK_CUSTOM_LABEL(theobj, obj, ch))) {
						found = 1;
						const auto object_ptr = world_objects.get_by_raw_ptr(obj);
						++selected;
						const auto result = perform_put(ch, object_ptr, cont);
						stored += (result == 0);
						if (result == 1) {
							return;
						}
					}
				}

				if (!found) {
					if (obj_dotmode == kFindAll)
						SendMsgToChar("Чтобы положить что-то ненужное нужно купить что-то ненужное.\r\n", ch);
					else {
						SendMsgToChar(fmt::format("Вы не видите ничего похожего на '{}'.\r\n", theobj), ch);
					}
				}
			}
		}
	}
	auto_bag::ReportBatch(ch, "Положено", selected, stored);
}

// issue.currency-storage: build a money object for an arbitrary currency (val[1] = its vnum, so
// do_get credits the right currency on pickup). All names/gender come from the registry -- no
// per-currency literals. The gold-only CreateCurrencyObj(quantity) below is kept for its callers.
ObjData::shared_ptr CreateCurrencyObj(long quantity, int currency_vnum) {
	if (quantity <= 0) {
		log("SYSERR: Try to create negative or 0 money. (%ld)", quantity);
		return (nullptr);
	}
	const auto &cur = MUD::Currency(currency_vnum);
	auto obj = world_objects.create_blank();
	ExtraDescription new_descr;

	// Generic money keywords + every declension (singular & plural) so any typed form picks it up.
	std::string aliases = "coins coin money монеты монет деньги денег";
	for (int i = grammar::ECase::kFirstCase; i <= grammar::ECase::kLastCase; ++i) {
		const auto name_case = static_cast<grammar::ECase>(i);
		aliases += " " + cur.GetName(name_case) + " " + cur.GetPluralName(name_case);
	}
	obj->set_aliases(aliases);

	obj->set_short_description(cur.GetObjName(quantity, grammar::ECase::kNom));
	for (int i = grammar::ECase::kFirstCase; i <= grammar::ECase::kLastCase; ++i) {
		const auto name_case = static_cast<grammar::ECase>(i);
		obj->set_PName(name_case, cur.GetObjName(quantity, name_case));
	}

	obj->set_description(utils::CAP(fmt::format("Здесь лежит {}.",
												cur.GetObjName(quantity, grammar::ECase::kNom))));

	new_descr.keyword = aliases;
	new_descr.description = cur.GetObjName(quantity, grammar::ECase::kNom);
	obj->ex_descriptions().assign(1, std::move(new_descr));

	obj->set_type(EObjType::kMoney);
	obj->set_wear_flags(to_underlying(EWearFlag::kTake));
	obj->set_sex(cur.GetGender());
	obj->SetValue(ObjVal::EValueKey::kMoneyAmount, quantity);
	obj->SetValue(ObjVal::EValueKey::kCurrency, currency_vnum);
	obj->set_cost(quantity);
	obj->set_maximum_durability(ObjData::DEFAULT_MAXIMUM_DURABILITY);
	obj->set_current_durability(ObjData::DEFAULT_CURRENT_DURABILITY);
	obj->set_timer(24 * 60 * 7);
	obj->set_weight(1);
	obj->set_extra_flag(EObjFlag::kNodonate);
	obj->set_extra_flag(EObjFlag::kNosell);
	obj->unset_extraflag(EObjFlag::kNorent);
	return obj;
}

ObjData::shared_ptr CreateCurrencyObj(long quantity) {
	if (quantity <= 0) {
		log("SYSERR: Try to create negative or 0 money. (%ld)", quantity);
		return (nullptr);
	}
	auto obj = world_objects.create_blank();
	ExtraDescription new_descr;

	if (quantity == 1) {
		obj->set_aliases(fmt::format("coin gold кун деньги денег монет {}",
									 MUD::Currency(currencies::kGoldVnum).GetObjName(quantity, grammar::ECase::kNom)));
		obj->set_short_description("куна");
		obj->set_description("Одна куна лежит здесь.");
		new_descr.keyword = "coin gold монет кун денег";
		new_descr.description = "Всего лишь одна куна.";
		for (int i = grammar::ECase::kFirstCase; i <= grammar::ECase::kLastCase; i++) {
			auto name_case = static_cast<grammar::ECase>(i);
			obj->set_PName(name_case,
						   MUD::Currency(currencies::kGoldVnum).GetObjName(quantity, name_case));
		}
	} else {
		obj->set_aliases(fmt::format("coins gold кун денег {}",
									 MUD::Currency(currencies::kGoldVnum).GetObjName(quantity, grammar::ECase::kNom)));
		obj->set_short_description(MUD::Currency(currencies::kGoldVnum).GetObjName(quantity, grammar::ECase::kNom));
		for (int i = grammar::ECase::kFirstCase; i <= grammar::ECase::kLastCase; i++) {
			auto name_case = static_cast<grammar::ECase>(i);
			obj->set_PName(name_case, MUD::Currency(currencies::kGoldVnum).GetObjName(quantity, name_case));
		}

		obj->set_description(utils::CAP(fmt::format("Здесь лежит {}.",
													MUD::Currency(currencies::kGoldVnum).GetObjName(quantity,
																								   grammar::ECase::kNom))));

		new_descr.keyword = "coins gold кун денег";
	}

	obj->ex_descriptions().assign(1, std::move(new_descr));
	obj->set_type(EObjType::kMoney);
	obj->set_wear_flags(to_underlying(EWearFlag::kTake));
	obj->set_sex(EGender::kFemale);
	obj->SetValue(ObjVal::EValueKey::kMoneyAmount, quantity);
	obj->set_cost(quantity);
	obj->set_maximum_durability(ObjData::DEFAULT_MAXIMUM_DURABILITY);
	obj->set_current_durability(ObjData::DEFAULT_CURRENT_DURABILITY);
	obj->set_timer(24 * 60 * 7);
	obj->set_weight(1);
	obj->set_extra_flag(EObjFlag::kNodonate);
	obj->set_extra_flag(EObjFlag::kNosell);
	obj->unset_extraflag(EObjFlag::kNorent);
	return obj;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
