#include "gameplay/mechanics/auto_bag.h"
#include "engine/db/world_objects.h"
#include "do_employ.h"

#include <fmt/format.h>

#include "engine/entities/char_data.h"
#include "engine/core/char_equip_flags.h"
#include "engine/core/obj_handler.h"
#include "engine/core/target_resolver.h"
#include "engine/network/msdp/msdp_view_ids.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/magic/magic_items.h"

void apply_enchant(CharData *ch, ObjData *obj, std::string text);

void do_employ(CharData *ch, char *argument, int cmd, int subcmd) {
	ObjData *mag_item;
	int do_hold = 0;
	char name[kMaxInputLength];
	char rest[kMaxInputLength];
	auto_bag::BagArgument source;
	if (!source.Parse(ch, argument, auto_bag::Direction::kFrom, subcmd == SCMD_QUAFF ? 1 : 2)) {
		return;
	}
	two_arguments(source.args.c_str(), name, rest);
	if (!*name) {
		SendMsgToChar(fmt::format("Что вы хотите {}?\r\n", cmd_info[cmd].command), ch);
		return;
	}

	if (ch->IsFlagged(EPrf::kIronWind)) {
		SendMsgToChar("Вы в бою и вам сейчас не до магических выкрутасов!\r\n", ch);
		return;
	}

	mag_item = GET_EQ(ch, kHold);
	if (source.bag) {
		mag_item = get_obj_in_list_vis(ch, name, source.bag->get_contains());
		if (!mag_item) {
			SendMsgToChar("В этой сумке нет такого предмета.\r\n", ch);
			return;
		}
		if (subcmd == SCMD_USE && mag_item->get_type() != EObjType::kEnchant) {
			SendMsgToChar("Жезл или посох нужно взять в руку.\r\n", ch);
			return;
		}
	} else if (!mag_item || (msdp::IsViewTarget(ch, name)
		? !msdp::MatchesViewTarget(ch, mag_item, name)
		: !isname(name, mag_item->get_aliases()))) {
		switch (subcmd) {
			case SCMD_RECITE:
			case SCMD_QUAFF:
				if (!(mag_item = get_obj_in_list_vis(ch, name, ch->carrying))) {
					SendMsgToChar(fmt::format("Окститесь, нет у вас {}.\r\n", name), ch);
					return;
				}
				break;
			case SCMD_USE: mag_item = get_obj_in_list_vis(ch, name, ch->carrying);
				if (!mag_item
					|| mag_item->get_type() != EObjType::kEnchant) {
					SendMsgToChar(fmt::format("Возьмите в руку '{}' перед применением!\r\n", name), ch);
					return;
				}
				break;
			default: log("SYSERR: Unknown subcmd %d passed to do_employ.", subcmd);
				return;
		}
	}
	switch (subcmd) {
		case SCMD_QUAFF:
			if (ch->IsFlagged(EPrf::kIronWind)) {
				SendMsgToChar("Не стоит отвлекаться в бою!\r\n", ch);
				return;
			}
			if (mag_item->get_type() != EObjType::kPotion) {
				SendMsgToChar("Осушить вы можете только напиток (ну, Богам еще пЫво по вкусу ;)\r\n", ch);
				return;
			}
			do_hold = 1;
			break;
		case SCMD_RECITE:
			if (mag_item->get_type() != EObjType::kScroll) {
				SendMsgToChar("Пригодны для зачитывания только свитки.\r\n", ch);
				return;
			}
			do_hold = 1;
			break;
		case SCMD_USE:
			if (mag_item->get_type() == EObjType::kEnchant) {
				apply_enchant(ch, mag_item, rest);
				return;
			}
			if (mag_item->get_type() != EObjType::kWand
				&& mag_item->get_type() != EObjType::kStaff) {
				SendMsgToChar("Применять можно только магические предметы!\r\n", ch);
				return;
			}

			// issue.magic-items: заклинание жезла/посоха теперь в extra_values (kSpell1Num),
			// сырой val[3] обнулён миграцией -- читаем через геттер, иначе фит-гейт не сработает.
			auto spell_id = static_cast<ESpell>(mag_item->GetSpellItemSpellNum(1));
			if (spell_id == ESpell::kCharm || spell_id == ESpell::kAnimateDead || spell_id == ESpell::kResurrection) {
				if (!CanUseFeat(ch, EFeat::kMagicUser)) {
					SendMsgToChar("Да, штука явно магическая! Но совершенно непонятно как ей пользоваться. :(\r\n", ch);
					return;
				}
			}
			break;
	}
	if (source.bag) {
		// Одноразовый предмет расходуется на месте. При отказе он остаётся в сумке.
		const auto ref = world_objects.get_by_raw_ptr(mag_item);
		if (ref && CheckEquipmentUse(ch, mag_item)) {
			if (!ch->IsNpc()) {
				ch->SetFlag(EPlrFlag::kCrashSave);
			}
			EmployMagicItem(ch, mag_item, rest);
		}
		return;
	}
	if (do_hold && GET_EQ(ch, EEquipPos::kHold) != mag_item) {
		if (GET_EQ(ch, EEquipPos::kBoths))
			do_hold = EEquipPos::kBoths;
		else if (GET_EQ(ch, EEquipPos::kShield))
			do_hold = EEquipPos::kShield;
		else
			do_hold = EEquipPos::kHold;

		if (GET_EQ(ch, do_hold)) {
			act("Вы прекратили использовать $o3.", false, ch, GET_EQ(ch, do_hold), 0, kToChar);
			act("$n прекратил$g использовать $o3.", false, ch, GET_EQ(ch, do_hold), 0, kToRoom | kToArenaListen);
			PlaceObjToInventory(UnequipChar(ch, do_hold, CharEquipFlags()), ch);
		}
		if (GET_EQ(ch, EEquipPos::kHold))
			PlaceObjToInventory(UnequipChar(ch, EEquipPos::kHold, CharEquipFlags()), ch);
		//obj_from_char(mag_item);
		EquipObj(ch, mag_item, EEquipPos::kHold, CharEquipFlags());
	}
	if ((do_hold && GET_EQ(ch, EEquipPos::kHold) == mag_item) || (!do_hold))
		EmployMagicItem(ch, mag_item, rest);
}

void apply_enchant(CharData *ch, ObjData *obj, std::string text) {
	std::string tmp_buf;
	GetOneParam(text, tmp_buf);
	if (tmp_buf.empty()) {
		SendMsgToChar("Укажите цель применения.\r\n", ch);
		return;
	}

	ObjData *target = get_obj_in_list_vis(ch, tmp_buf, ch->carrying);
	if (!target) {
		SendMsgToChar(ch, "Окститесь, у вас нет такого предмета для зачаровывания.\r\n");
		return;
	}

	if (target->has_flag(EObjFlag::kSetItem)) {
		SendMsgToChar(ch, "Сетовый предмет не может быть зачарован.\r\n");
		return;
	}
	if (target->get_type() == EObjType::kEnchant) {
		SendMsgToChar(ch, "Этот предмет уже магический и не может быть зачарован.\r\n");
		return;
	}

	if (target->has_flag(EObjFlag::kNoalter)) {
		act("$o устойчив$A к вашей магии.", true, ch, target, nullptr, kToChar);
		return;
	}

	if (target->get_enchants().check(ObjectEnchant::ENCHANT_FROM_OBJ)) {
		SendMsgToChar(ch, "На %s уже наложено зачарование.\r\n",
					  target->get_PName(grammar::ECase::kAcc).c_str());
		return;
	}

	auto check_slots = obj->get_wear_flags() & target->get_wear_flags();
	if (check_slots > 0
		&& check_slots != to_underlying(EWearFlag::kTake)) {
		SendMsgToChar(ch, "Вы успешно зачаровали %s.\r\n", target->get_PName(grammar::ECase::kAcc).c_str());
		ObjectEnchant::enchant ench(obj);
		ench.apply_to_obj(target);
		if (obj->get_in_obj() && !ch->IsNpc()) {
			ch->SetFlag(EPlrFlag::kCrashSave);
		}
		ExtractObjFromWorld(obj);
	} else {
		int slots = obj->get_wear_flags();
		REMOVE_BIT(slots, EWearFlag::kTake);
		const std::string slot_names = sprintbit(slots, wear_bits);
		if (!slot_names.empty()) {
			SendMsgToChar(fmt::format("Это зачарование применяется к предметам со слотами надевания: {}\r\n",
									  slot_names), ch);
		} else {
			SendMsgToChar(ch, "Некорретное зачарование, не проставлены слоты надевания.\r\n");
		}
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
