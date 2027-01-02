/**
\file inventory.cpp - a part of the Bylins engine.
\brief Inventory mechanic: carrying capacity, stacking, taking/putting objects.
\details issue.handler-cleaning (Bucket 2): gathered from handler.cpp (carry/stack),
 utils_char_obj.inl (CanTakeObj), base_stats (CAN_CARRY_N/W) and the do_inventory command.
*/

#include <charconv>
#include <fmt/format.h>

#include "engine/core/target_resolver.h"
#include "engine/network/msdp/msdp_view_ids.h"
#include "engine/db/world_objects.h"
#include "gameplay/clans/house.h"
#include "utils/utils_parse.h"
#include "utils/utils_string.h"

#include "gameplay/mechanics/inventory.h"

#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/core/obj_handler.h"
#include "engine/core/utils_char_obj.inl"
#include "utils/utils.h"
#include "utils/backtrace.h"
#include "administration/privilege.h"
#include "gameplay/mechanics/named_stuff.h"
#include "gameplay/core/base_stats.h"
#include "gameplay/abilities/feats.h"
#include "gameplay/mechanics/sight.h"
#include "engine/db/global_objects.h"
#include "engine/db/obj_prototypes.h"

// file-local helpers (were file-local in handler.cpp)
static bool IsLabelledObjsStackable(ObjData *obj_one, ObjData *obj_two);

bool ItemSelection::Parse(CharData *ch, const char *argument, std::string &remains) {
	name = utils::ExtractFirstArgumentLower(argument, remains);
	if (name.empty()) {
		SendMsgToChar("Укажите предмет.\r\n", ch);
		return false;
	}

	amount = 0;
	if (is_number(name)) {
		if (std::from_chars(name.data(), name.data() + name.size(), amount).ec != std::errc{} || amount < 1) {
			SendMsgToChar("Укажите положительное количество предметов.\r\n", ch);
			return false;
		}
		name = utils::ExtractFirstArgumentLower(remains, remains);
		if (name.empty()) {
			SendMsgToChar("Укажите предмет после количества.\r\n", ch);
			return false;
		}
	}

	mode = ParseAllPrefix(name);
	if (msdp::IsViewTarget(ch, name) && (amount > 1 || mode != kFindIndiv)) {
		SendMsgToChar("По идентификатору можно выбрать только одну вещь.\r\n", ch);
		return false;
	}
	if (amount && mode != kFindIndiv) {
		SendMsgToChar("Укажите количество или «все».\r\n", ch);
		return false;
	}
	if (mode == kFindAlldot && name.empty()) {
		SendMsgToChar("Укажите тип предметов после «все.».\r\n", ch);
		return false;
	}
	return true;
}

namespace {
template <typename Next>
std::vector<ObjData::shared_ptr> CollectItems(CharData *ch, const ItemSelection &request, Next next) {
	// Сохраняем выбор до первого триггера: он может изменить и следующий элемент списка.
	std::vector<ObjData::shared_ptr> selected;
	auto what = request.name;
	const auto mode = request.mode;
	int remaining = request.amount ? request.amount : 1;
	const bool by_id = msdp::IsViewTarget(ch, what);
	int ordinal = mode == kFindIndiv && !by_id ? get_number(what) : 1;
	if (ordinal < 1 || what.empty() || by_id != msdp::IsViewTarget(ch, what)
		|| (by_id && (mode != kFindIndiv || remaining != 1))) {
		return selected;
	}
	while (auto *obj = next()) {
		if (obj->get_extracted_list() || !sight::CanSeeObj(ch, obj)) {
			continue;
		}
		if (by_id ? !msdp::MatchesViewTarget(ch, obj, what)
			: mode != kFindAll && !isname(what, obj->get_aliases()) && !CHECK_CUSTOM_LABEL(what, obj, ch)) {
			continue;
		}
		if (ordinal > 1) {
			--ordinal;
			continue;
		}
		if (auto ref = world_objects.get_by_raw_ptr(obj)) {
			selected.push_back(ref);
			if (mode == kFindIndiv && --remaining == 0) {
				break;
			}
		}
	}
	return selected;
}
}  // namespace

std::vector<ObjData::shared_ptr> ItemSelection::Collect(CharData *ch, ObjData *first) const {
	return CollectItems(ch, *this, [&]() {
		auto *item = first;
		if (first) {
			first = first->get_next_content();
		}
		return item;
	});
}

std::vector<ObjData::shared_ptr> ItemSelection::CollectInRoom(CharData *ch) const {
	const auto &items = world[ch->in_room]->contents;
	auto it = items.begin();
	return CollectItems(ch, *this, [&]() { return it == items.end() ? nullptr : *it++; });
}

int CAN_CARRY_N(const CharData *ch) {
	int n = 5 + GetRealDex(ch) / 2 + GetRealLevel(ch) / 2;
	if (ch->HaveFeat(EFeat::kJuggler)) {
		n += GetRealLevel(ch) / 2;
		if (CanUseFeat(ch, EFeat::kThrifty)) {
			n += 5;
		}
	}
	if (CanUseFeat(ch, EFeat::kThrifty)) {
		n += 5;
	}
	return std::max(n, 1);
}

int CAN_CARRY_W(const CharData *ch) {
	return (str_bonus(GetRealStr(ch), STR_CARRY_W) * (ch->HaveFeat(EFeat::kPorter) ? 110 : 100)) / 100;
}


bool IsInventoryFull(const CharData *ch) {
	return ch->GetCarryingQuantity() >= CAN_CARRY_N(ch) && !privilege::IsImmortal(ch);
}

BagFit CheckBagFit(ObjData *obj, ObjData *bag) {
	if (bag->get_weight() + obj->get_weight() > bag->GetValue(ObjVal::EValueKey::kCarryWeight)) {
		return BagFit::kFull;
	}
	if (obj->get_type() == EObjType::kContainer && obj->get_contains()) {
		return BagFit::kNotEmpty;
	}
	// Обычный контейнер в комнате -- не постоянное хранилище, поэтому
	// нерентуемость предмета (kRepopDecay/kNorent/rent_off<0 -> is_unrentable())
	// не должна мешать положить его внутрь. Постоянные хранилища (рент/depot/
	// сундук клана) обработаны выше и сами применяют is_unrentable(). Здесь
	// возвращаем прежнюю узкую проверку: блокируем только zone-decay и ключи
	// (анти-стеш). См. issue #3371: в квесте зоны 65 гнездо (obj 6505,
	// kRepopDecay) нужно положить в молодое дерево (obj 6504) -- расширенная
	// проверка is_unrentable() это сломала.
	if (obj->has_flag(EObjFlag::kNodrop) || obj->has_flag(EObjFlag::kZonedecay)
		|| obj->get_type() == EObjType::kKey) {
		return BagFit::kForbidden;
	}
	return BagFit::kFits;
}

bool CanTakeObj(CharData *ch, ObjData *obj) {
	if (IsInventoryFull(ch)
		&& obj->get_type() != EObjType::kMoney) {
		act("$p: Вы не можете нести столько вещей.", false, ch, obj, nullptr, kToChar);
		return false;
	}
	return CanTakeIntoBag(ch, obj);
}

// The new item takes up no inventory slot inside a bag. All other checks apply.
bool CanTakeIntoBag(CharData *ch, ObjData *obj) {
	if ((ch->GetCarryingWeight() + obj->get_weight()) > CAN_CARRY_W(ch)
		&& obj->get_type() != EObjType::kMoney
		// бессмертные вес не считают -- иначе тяжёлый труп с вещами не поднять
		&& !privilege::IsImmortal(ch)) {
		act("$p: Вы не в состоянии нести еще и $S.", false, ch, obj, nullptr, kToChar);
		return false;
	} else if (!(CAN_WEAR(obj, EWearFlag::kTake))) {
		act("$p: Вы не можете взять $S.", false, ch, obj, nullptr, kToChar);
		return false;
	} else if (invalid_anti_class(ch, obj)) {
		act("$p: Эта вещь не предназначена для вас!", false, ch, obj, nullptr, kToChar);
		return false;
	} else if (NamedStuff::check_named(ch, obj, false)) {
		if (!NamedStuff::wear_msg(ch, obj))
			act("$p: Эта вещь не предназначена для вас!", false, ch, obj, nullptr, kToChar);
		return false;
	}
	return true;
}

bool IsLabelledObjsStackable(ObjData *obj_one, ObjData *obj_two) {
	// без меток стокаются
	if (!obj_one->get_custom_label() && !obj_two->get_custom_label())
		return true;

	if (obj_one->get_custom_label() && obj_two->get_custom_label()) {
		// с разными типами меток не стокаются
		if (!obj_one->get_custom_label()->clan_abbrev.empty() != !obj_two->get_custom_label()->clan_abbrev.empty()) {
			return false;
		} else {
			// обе метки клановые один клан, текст совпадает -- стокается
			if (!obj_one->get_custom_label()->clan_abbrev.empty() && !obj_two->get_custom_label()->clan_abbrev.empty()
				&& obj_one->get_custom_label()->clan_abbrev == obj_two->get_custom_label()->clan_abbrev
				&& !obj_one->get_custom_label()->text_label.empty() && !obj_two->get_custom_label()->text_label.empty()
				&& obj_one->get_custom_label()->text_label == obj_two->get_custom_label()->text_label) {
				return true;
			}

			// обе метки личные, один автор, текст совпадает -- стокается
			if (obj_one->get_custom_label()->author == obj_two->get_custom_label()->author
				&& !obj_one->get_custom_label()->text_label.empty() && !obj_two->get_custom_label()->text_label.empty()
				&& obj_one->get_custom_label()->text_label == obj_two->get_custom_label()->text_label) {
				return true;
			}
		}
	}

	return false;
}

bool IsObjsStackable(ObjData *obj_one, ObjData *obj_two) {
	if (GET_OBJ_VNUM(obj_one) != GET_OBJ_VNUM(obj_two)
		|| strcmp(obj_one->get_short_description().c_str(), obj_two->get_short_description().c_str())
		|| (obj_one->get_type() == EObjType::kLiquidContainer
			&& obj_one->GetValue(ObjVal::EValueKey::kLiquidType) != obj_two->GetValue(ObjVal::EValueKey::kLiquidType))
		|| (obj_one->get_type() == EObjType::kContainer
			&& (obj_one->get_contains() || obj_two->get_contains()))
		|| GET_OBJ_VNUM(obj_two) == -1
		|| (obj_one->get_type() == EObjType::kBook
			&& obj_one->GetValue(ObjVal::EValueKey::kBookContent) != obj_two->GetValue(ObjVal::EValueKey::kBookContent))
		|| !IsLabelledObjsStackable(obj_one, obj_two)) {
		return false;
	}

	return true;
}


void ArrangeObjs(ObjData *obj, ObjData **list_start) {
	// AL: пофиксил Ж)
	// Krodo: пофиксили третий раз, не сортируем у мобов в инве Ж)

	// begin - первый предмет в исходном списке
	// end - последний предмет в перемещаемом интервале
	// before - последний предмет перед началом интервала
	ObjData *p, *begin, *end, *before;

	obj->set_next_content(begin = *list_start);
	*list_start = obj;

	// похожий предмет уже первый в списке или список пустой
	if (!begin || IsObjsStackable(begin, obj)) {
		return;
	}

	before = p = begin;

	while (p && !IsObjsStackable(p, obj)) {
		before = p;
		p = p->get_next_content();
	}

	// нет похожих предметов
	if (!p) {
		return;
	}

	end = p;

	while (p && IsObjsStackable(p, obj)) {
		end = p;
		p = p->get_next_content();
	}

	end->set_next_content(begin);
	obj->set_next_content(before->get_next_content());
	before->set_next_content(p); // будет 0 если после перемещаемых ничего не лежало
}

// Both direct pickup into a container and the inventory path must track the
// same UID, duplicate detection and decay timer, without adding a temporary slot.
void PreparePlayerPickup(CharData *ch, ObjData *object) {
	if (object->get_unique_id() != 0 && object->get_timer() > 0) {
		int inworld = 1;
		// Объект готов для проверки. Ищем в мире такой же.
		// По индексу UID, а не обходом внума: у трав и снежинок их в мире десятки тысяч.
		world_objects.foreach_with_unique_id(object->get_unique_id(), [&inworld, object](ObjData *i) {
			if (i != object // Не оно же
				&& GET_OBJ_VNUM(i) == GET_OBJ_VNUM(object)
				&& i->get_timer() > 0) // Целенький
			{
				inworld++;
			}
		});

		if (inworld > 1) // У объекта есть как минимум одна копия
		{
			mudlog(fmt::format(
					"Copy detected and prepared to extract! Object {} (UID={}, VNUM={}), holder {}. In world {}.",
					object->get_PName(grammar::ECase::kNom),
					object->get_unique_id(),
					GET_OBJ_VNUM(object),
					GET_NAME(ch),
					inworld),
				   BRF, kLvlImmortal, SYSLOG, true);
			act("$o0 замигал$Q и вы увидели медленно проступившие руны 'DUPE'.", false, ch, object, nullptr, kToChar);
			object->set_timer(0);
			object->set_extra_flag(EObjFlag::kNosell); // Ибо нефиг
		}
	} // Назначаем UID
	else {
		InitUid(object);
		log("%s obj_to_char %s #%d|%ld",
			GET_NAME(ch),
			object->get_PName(grammar::ECase::kNom).c_str(),
			GET_OBJ_VNUM(object),
			object->get_unique_id());
	}
	object->set_extra_flag(EObjFlag::kTicktimer);    // start timer unconditionally when character picks item up.
	world_objects.decay_manager().insert(object);
	if (!ch->IsNpc()) {
		ch->SetFlag(EPlrFlag::kCrashSave);
	}
}

void PlaceObjToInventory(ObjData *object, CharData *ch) {
	if (!world_objects.get_by_raw_ptr(object)) {
		std::stringstream ss;
		ss << "SYSERR: Object at address 0x" << object
		   << " is not in the world but we have attempt to put it into character '" << ch->get_name()
		   << "'. Object won't be placed into character's inventory.";
		mudlog(ss.str().c_str(), NRM, kLvlImplementator, SYSLOG, true);
		debug::backtrace(runtime_config.logs(ERRLOG).handle());

		return;
	}

	int may_carry = true;
	if (object && ch) {
		if (invalid_anti_class(ch, object) || NamedStuff::check_named(ch, object, false))
			may_carry = false;
		if (!may_carry) {
			act("Вас обожгло при попытке взять $o3.", false, ch, object, nullptr, kToChar);
			act("$n попытал$u взять $o3 - и чудом не сгорел$g.", false, ch, object, nullptr, kToRoom);
			PlaceObjToRoom(object, ch->in_room);
			return;
		}
		if (!ch->IsNpc() || (ch->has_master() && !ch->get_master()->IsNpc())) {
			PreparePlayerPickup(ch, object);
			ArrangeObjs(object, &ch->carrying);
		} else {
			// Вот эта муть, чтобы временно обойти завязку магазинов на порядке предметов в инве моба // Krodo
			object->set_next_content(ch->carrying);
			ch->carrying = object;
		}

		object->loot_source.reset();
		object->set_carried_by(ch);
		object->set_in_room(kNowhere);
		IS_CARRYING_W(ch) += object->get_weight();
		IS_CARRYING_N(ch)++;

		if (!ch->IsNpc()) {
			log("obj_to_char: %s -> %d", ch->get_name().c_str(), GET_OBJ_VNUM(object));
		}
	} else
		log("SYSERR: NULL obj (%p) or char (%p) passed to obj_to_char.", object, ch);
}

void RemoveObjFromChar(ObjData *object, bool need_log) {
	if (!object || !object->get_carried_by()) {
		log("SYSERR: NULL object or owner passed to obj_from_char");
		return;
	}
	if (need_log) {
		LogObjLife("RemoveObjFromChar", object);
	}
	object->remove_me_from_contains_list(object->get_carried_by()->carrying);

	// set flag for crash-save system, but not on mobs!
	if (!object->get_carried_by()->IsNpc()) {
		object->get_carried_by()->SetFlag(EPlrFlag::kCrashSave);
		if (need_log) {
			log("obj_from_char: %s -> %d", object->get_carried_by()->get_name().c_str(), GET_OBJ_VNUM(object));
		}
	} else {
		// issue #3563: трейс ухода из инвентаря чармиса игрока (игрок -- ветка выше)
		const std::string who = ObjHolderLogDesc(object->get_carried_by());
		if (!who.empty()) {
			log("obj_from_char: %s -> %d", who.c_str(), GET_OBJ_VNUM(object));
		}
	}

	IS_CARRYING_W(object->get_carried_by()) -= object->get_weight();
	IS_CARRYING_N(object->get_carried_by())--;
	object->set_carried_by(nullptr);
	object->set_next_content(nullptr);
}

void can_carry_obj(CharData *ch, ObjData *obj) {
	if (IsInventoryFull(ch)) {
		SendMsgToChar("Вы не можете нести столько предметов.", ch);
		PlaceObjToRoom(obj, ch->in_room);
		CheckObjDecay(obj);
	} else {
		if (obj->get_weight() + ch->GetCarryingWeight() > CAN_CARRY_W(ch)) {
			SendMsgToChar(fmt::format("Вам слишком тяжело нести еще и {}.", obj->get_PName(grammar::ECase::kAcc)), ch);
			PlaceObjToRoom(obj, ch->in_room);
			// obj_decay(obj);
		} else {
			PlaceObjToInventory(obj, ch);
		}
	}
}

void ShowInventory(CharData *ch) {
	SendMsgToChar("Вы несете:\r\n", ch);
	sight::list_obj_to_char(ch->carrying, ch, 1, 2);
}


// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
