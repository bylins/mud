#include "gameplay/mechanics/auto_bag.h"
#include "engine/network/msdp/msdp_view_ids.h"
#include "engine/db/world_objects.h"
#include "gameplay/fight/pk.h"
#include "administration/privilege.h"
#include <fmt/format.h>

#include "engine/ui/cmd/do_remove.h"
#include "gameplay/mechanics/sight.h"

#include "engine/entities/char_data.h"
#include "engine/core/char_equip_flags.h"
#include "engine/core/obj_handler.h"
#include "engine/core/target_resolver.h"
#include "gameplay/mechanics/equipment.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/clans/house.h"

void RemoveEquipment(CharData *ch, int pos, bool skip_total) {
	ObjData *obj;

	if (!(obj = GET_EQ(ch, pos))) {
		log("SYSERR: RemoveEquipment: bad pos %d passed.", pos);
	} else {
		/*
			   if (IS_OBJ_STAT(obj, ITEM_NODROP))
			   act("Вы не можете снять $o3!", false, ch, obj, 0, TO_CHAR);
			   else
			 */
		if (ch->GetCarryingQuantity() >= CAN_CARRY_N(ch)) {
			act("$p: Вы не можете нести столько вещей!", false, ch, obj, nullptr, kToChar);
		} else {
			if (!remove_otrigger(obj, ch)) {
				return;
			}
			if (ch->GetEnemy() && (obj->get_type() == EObjType::kWeapon || pos == EEquipPos::kShield)) {
				ch->setSkillCooldown(ESkill::kGlobalCooldown, 2);
			}
			act("Вы прекратили использовать $o3.", false, ch, obj, nullptr, kToChar);
			act("$n прекратил$g использовать $o3.",
				true, ch, obj, nullptr, kToRoom | kToArenaListen);
			CharEquipFlags flags{CharEquipFlag::show_msg};
			if (skip_total) {
				flags.set(CharEquipFlag::skip_total);
			}
			PlaceObjToInventory(UnequipChar(ch, pos, flags), ch);
		}
	}
}

namespace {
void RemoveToBag(CharData *ch, const char *name, ObjData *target) {
	ItemSelection request;
	std::string rest;
	if (!request.Parse(ch, name, rest)) {
		return;
	}
	if (!rest.empty()) {
		SendMsgToChar("Формат: снять [количество] предмет в сумку.\r\n", ch);
		return;
	}
	std::vector<std::pair<int, ObjData::shared_ptr>> selected;
	auto add = [&](int pos) {
		if (auto item = world_objects.get_by_raw_ptr(GET_EQ(ch, pos))) {
			selected.emplace_back(pos, item);
		}
	};
	if (request.amount && !msdp::IsViewTarget(ch, request.name)) {
		// Порядок совпадает с «снять 2.кольцо».
		int ordinal = get_number(request.name);
		if (ordinal <= 0 || request.name.empty() || msdp::IsViewTarget(ch, request.name)) {
			SendMsgToChar("Укажите название предмета.\r\n", ch);
			return;
		}
		for (int pos = 0; pos < EEquipPos::kNumEquipPos && static_cast<int>(selected.size()) < request.amount; ++pos) {
			auto *obj = GET_EQ(ch, pos);
			if (obj && obj != target && sight::CanSeeObj(ch, obj)
				&& (isname(request.name, obj->get_aliases()) || CHECK_CUSTOM_LABEL(request.name, obj, ch))
				&& --ordinal <= 0) {
				add(pos);
			}
		}
	} else if (request.mode == kFindIndiv) {
		int pos;
		if (get_object_in_equip_vis(ch, request.name, ch->equipment, &pos)) {
			add(pos);
		} else if (request.name == "правая") {
			add(EEquipPos::kWield);
		} else if (request.name == "левая") {
			add(EEquipPos::kHold);
		}
	} else {
		// Колчан снимается до лука. Саму надетую сумку оставляем на месте.
		for (int i = EEquipPos::kNumEquipPos - 1; i >= 0; --i) {
			auto *obj = GET_EQ(ch, i);
			if (obj && obj != target && sight::CanSeeObj(ch, obj)
				&& (request.mode == kFindAll || isname(request.name, obj->get_aliases())
					|| CHECK_CUSTOM_LABEL(request.name, obj, ch))) {
				add(i);
			}
		}
	}
	if (selected.empty()) {
		SendMsgToChar("На вас нет подходящих вещей.\r\n", ch);
		return;
	}

	int done = 0, full = 0;
	const auto room = ch->in_room;
	for (const auto &[pos, ref] : selected) {
		if (ch->purged() || ch->in_room != room || !auto_bag::IsOpenBagOf(ch, target)) {
			break;
		}
		auto *obj = ref.get();
		if (obj == target) {
			SendMsgToChar("Нельзя положить сумку в саму себя.\r\n", ch);
			continue;
		}
		if (pos == EEquipPos::kBoths && GET_EQ(ch, EEquipPos::kQuiver)) {
			SendMsgToChar("Сначала снимите колчан.\r\n", ch);
			continue;
		}
		auto valid = [&]() {
			if (ch->purged() || ch->in_room != room || obj->get_extracted_list() || GET_EQ(ch, pos) != obj
				|| !auto_bag::IsOpenBagOf(ch, target)) {
				return false;
			}
			const auto fit = CheckBagFit(obj, target);
			if (fit != BagFit::kFits) {
				if (fit == BagFit::kFull) {
					++full;
				}
				act("Вы не можете положить $o3 в $O3.", false, ch, obj, target, kToChar);
				return false;
			}
			if (target->get_carried_by() == ch && !privilege::IsImmortal(ch)
				&& ch->GetCarryingWeight() + obj->get_weight() > CAN_CARRY_W(ch)) {
				SendMsgToChar("Вы не можете нести такой вес.\r\n", ch);
				return false;
			}
			return true;
		};
		if (!valid() || !remove_otrigger(obj, ch) || !valid()
			|| !bloody::handle_transfer(ch, nullptr, obj, target) || !valid()
			|| !drop_otrigger(obj, ch, kOtrigPutContainer) || !valid()
			|| !put_otrigger(obj, ch, target) || !valid()) {
			continue;
		}
		if (ch->GetEnemy() && (obj->get_type() == EObjType::kWeapon || pos == EEquipPos::kShield)) {
			ch->setSkillCooldown(ESkill::kGlobalCooldown, 2);
		}
		if (UnequipChar(ch, pos, CharEquipFlags{CharEquipFlag::show_msg}) != obj) {
			continue;
		}
		PlaceObjIntoObj(obj, target);
		if (!ch->IsNpc()) {
			ch->SetFlag(EPlrFlag::kCrashSave);
		}
		act("Вы сняли $o3 и положили в $O3.", false, ch, obj, target, kToChar);
		act("$n снял$g $o3 и положил$g в $O3.", true, ch, obj, target, kToRoom | kToArenaListen);
		++done;
	}
	auto_bag::ReportBatch(ch, "Снято", selected.size(), done, full);
}
}  // namespace

void do_remove(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	int i, dotmode, found;
	ObjData *obj;

	char name[kMaxInputLength];
	one_argument(argument, name);

	if (!*name) {
		SendMsgToChar("Снять что?\r\n", ch);
		return;
	}
	auto_bag::BagArgument target;
	if (!target.Parse(ch, argument, auto_bag::Direction::kInto, 2)) {
		return;
	}
	if (target.bag) {
		RemoveToBag(ch, target.args.c_str(), target.bag.get());
		return;
	}
	dotmode = ParseAllPrefix(name);
	if (dotmode == kFindAlldot && msdp::IsViewTarget(ch, name)) {
		SendMsgToChar("По идентификатору можно выбрать только одну вещь.\r\n", ch);
		return;
	}

	if (dotmode == kFindAll) {
		found = 0;
		for (i = 0; i < EEquipPos::kNumEquipPos; i++) {
			if (GET_EQ(ch, i)) {
				RemoveEquipment(ch, i, true);
				found = 1;
			}
		}
		if (!found) {
			SendMsgToChar("На вас не надето предметов этого типа.\r\n", ch);
			return;
		}
		ch->obj_bonus().update(ch);
		affect_total(ch);
	} else if (dotmode == kFindAlldot) {
		if (!*name) {
			SendMsgToChar("Снять все вещи какого типа?\r\n", ch);
			return;
		} else {
			found = 0;
			for (i = 0; i < EEquipPos::kNumEquipPos; i++) {
				if (GET_EQ(ch, i)
					&& sight::CanSeeObj(ch, GET_EQ(ch, i))
					&& (isname(name, GET_EQ(ch, i)->get_aliases())
						|| CHECK_CUSTOM_LABEL(name, GET_EQ(ch, i), ch))) {
					RemoveEquipment(ch, i, true);
					found = 1;
				}
			}
			if (!found) {
				SendMsgToChar(fmt::format("Вы не используете ни одного '{}'.\r\n", name), ch);
				return;
			}
			ch->obj_bonus().update(ch);
			affect_total(ch);
		}
	} else        // Returns object pointer but we don't need it, just true/false.
	{
		if (!get_object_in_equip_vis(ch, name, ch->equipment, &i)) {
			// если предмет не найден, то возможно игрок ввел "левая" или "правая"
			if (!str_cmp("правая", name)) {
				if (!GET_EQ(ch, EEquipPos::kWield)) {
					SendMsgToChar("В правой руке ничего нет.\r\n", ch);
				} else {
					RemoveEquipment(ch, EEquipPos::kWield);
				}
			} else if (!str_cmp("левая", name)) {
				if (!GET_EQ(ch, EEquipPos::kHold))
					SendMsgToChar("В левой руке ничего нет.\r\n", ch);
				else
					RemoveEquipment(ch, EEquipPos::kHold);
			} else {
				SendMsgToChar(fmt::format("Вы не используете '{}'.\r\n", name), ch);
				return;
			}
		} else {
			RemoveEquipment(ch, i);
		}
	}
	//мы что-то да снимали. значит проверю я доп слот
	if ((obj = GET_EQ(ch, EEquipPos::kQuiver)) && !GET_EQ(ch, EEquipPos::kBoths)) {
		SendMsgToChar("Нету лука, нет и стрел.\r\n", ch);
		act("$n прекратил$g использовать $o3.", false, ch, obj, nullptr, kToRoom);
		PlaceObjToInventory(UnequipChar(ch, EEquipPos::kQuiver, CharEquipFlags()), ch);
		return;
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
