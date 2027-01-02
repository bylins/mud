#include "utils/mud_string.h"
#include "engine/network/msdp/msdp_loot.h"
#include "gameplay/mechanics/auto_bag.h"

#include <algorithm>
#include <fmt/format.h>

#include "engine/core/obj_handler.h"
#include "engine/db/global_objects.h"
#include "engine/db/world_objects.h"
#include "engine/entities/char_data.h"
#include "engine/network/msdp/msdp_view_ids.h"
#include "gameplay/clans/house.h"
#include "gameplay/fight/pk.h"
#include "gameplay/magic/magic.h"
#include "gameplay/mechanics/depot.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/mechanics/sight.h"
#include "utils/native_text.h"
#include "utils/utils_string.h"

namespace auto_bag {
namespace {
using State = player_special_data::EBagState;

std::string Key(std::string name) {
	utils::Trim(name);
	native_text::to_lower(name);
	std::replace(name.begin(), name.end(), ' ', '.');
	return name;
}

bool Closed(ObjData *bag) {
	return IS_SET(bag->GetValue(ObjVal::EValueKey::kContainerFlags), EContainerFlag::kShutted);
}

struct Match {
	ObjData *bag = nullptr;
	State state = State::kMissing;

	void Add(ObjData *obj) {
		if (bag) {
			state = State::kAmbiguous;
			return;
		}
		bag = obj;
		state = Closed(obj) ? State::kClosed : State::kReady;
	}
};

Match Find(CharData *ch, const std::string &key) {
	Match by_label, by_name;
	const bool by_id = msdp::IsViewTarget(ch, key);
	auto check = [&](ObjData *obj) {
		if (!obj || !IsBag(obj) || !sight::CanSeeObj(ch, obj)) {
			return;
		}
		if (by_id) {
			if (msdp::MatchesViewTarget(ch, obj, key)) {
				by_name.Add(obj);
			}
			return;
		}
		const auto label = obj->get_custom_label();
		if (label && label->author == ch->get_uid() && label->clan_abbrev.empty()
			&& Key(label->text_label) == key) {
			by_label.Add(obj);
		} else if (!by_label.bag && isname(key, obj->get_aliases())) {
			by_name.Add(obj);
		}
	};
	for (auto *obj = ch->carrying; obj; obj = obj->get_next_content()) {
		check(obj);
	}
	for (int i = 0; i < EEquipPos::kNumEquipPos; ++i) {
		check(ch->equipment[i]);
	}
	// Даже закрытая сумка или дубликат метки не должны перенаправить продажу в другую сумку.
	return by_label.bag ? by_label : by_name;
}

const char *Reason(State state) {
	switch (state) {
		case State::kMissing: return "не найдена";
		case State::kAmbiguous: return "не определена однозначно";
		case State::kClosed: return "закрыта";
		case State::kFull: return "не вмещает предмет";
		case State::kReady: return "доступна";
	}
	return "";
}

void Notify(CharData *ch, State state) {
	auto &pc = *ch->player_specials;
	if (pc.auto_bag_state == state) {
		return;
	}
	pc.auto_bag_state = state;
	if (state == State::kReady) {
		SendMsgToChar(fmt::format("Автосумка «{}» снова доступна.\r\n", pc.auto_bag_label), ch);
	} else {
		SendMsgToChar(fmt::format("Автосумка «{}» {}. Добыча пойдет в инвентарь, если там есть место.\r\n",
			pc.auto_bag_label, Reason(state)), ch);
	}
}
}  // namespace

void Refresh(CharData *ch) {
	if (!ch->IsNpc() && !ch->player_specials->auto_bag_label.empty()) {
		const auto found = Find(ch, ch->player_specials->auto_bag_label);
		if (found.state != State::kReady || ch->player_specials->auto_bag_state != State::kFull) {
			Notify(ch, found.state);
		}
	}
}

void SetMode(CharData *ch, std::string label) {
	if (ch->IsNpc()) {
		return;
	}
	auto &pc = *ch->player_specials;
	label = Key(label);
	if (!label.empty()) {
		if (label == "нет" || label == "off") {
			label.clear();
		} else {
			for (auto letter : native_text::chars(label)) {
				if (!native_text::is_alnum_char(letter.data()) && letter != "." && letter != "-" && letter != "_") {
					SendMsgToChar("Укажите название или личную метку сумки без специальных символов.\r\n", ch);
					return;
				}
			}
			if (native_text::char_count(label) > 32 || label.front() == '.' || label.back() == '.') {
				SendMsgToChar("Укажите название или метку сумки длиной до 32 символов.\r\n", ch);
				return;
			}
		}
		pc.auto_bag_label = label;
		pc.auto_bag_state = State::kReady;
		ch->SetFlag(EPlrFlag::kCrashSave);
	}
	if (pc.auto_bag_label.empty()) {
		SendMsgToChar("Автосумка выключена.\r\n", ch);
		return;
	}
	auto found = Find(ch, pc.auto_bag_label);
	if (found.state == State::kReady && found.bag->get_weight() >= found.bag->GetValue(ObjVal::EValueKey::kCarryWeight)) {
		found.state = State::kFull;
	}
	pc.auto_bag_state = found.state;
	SendMsgToChar(fmt::format("Автосумка «{}» {}.{}\r\n", pc.auto_bag_label, Reason(found.state),
		found.state == State::kReady ? "" : " Добыча пойдет в инвентарь, если там есть место."), ch);
}

bool IsBag(ObjData *obj) {
	return obj->get_type() == EObjType::kContainer && !IS_CORPSE(obj) && !system_obj::is_purse(obj)
		&& !Clan::is_clan_chest(obj) && !ClanSystem::is_ingr_chest(obj) && !Depot::is_depot(obj);
}

bool IsOpenBagOf(CharData *ch, ObjData *bag) {
	return bag && !bag->get_extracted_list() && !bag->get_in_obj() && IsBag(bag) && !Closed(bag)
		&& (bag->get_carried_by() == ch || bag->get_worn_by() == ch);
}

ObjData *FindOpenBag(CharData *ch, const std::string &name) {
	const auto found = Find(ch, Key(name));
	if (found.state != State::kReady) {
		SendMsgToChar(fmt::format("Сумка «{}» {}.\r\n", name, Reason(found.state)), ch);
		return nullptr;
	}
	return found.bag;
}

bool BagArgument::Parse(CharData *ch, const char *argument, Direction direction, size_t max_words) {
	bag.reset();
	args = argument;
	std::vector<std::string> words;
	SplitArgument(argument, words);
	for (size_t i = 1; i < words.size(); ++i) {
		const bool from = words[i] == "из" || words[i] == "from";
		const bool into = words[i] == "в" || words[i] == "into" || words[i] == "to";
		if (!from && !into) {
			continue;
		}
		if (i > max_words || words.size() != i + 2 || from != (direction == Direction::kFrom)) {
			SendMsgToChar(direction == Direction::kFrom
				? "В конце команды укажите «из сумки».\r\n"
				: "В конце команды укажите «в сумку».\r\n", ch);
			return false;
		}
		bag = world_objects.get_by_raw_ptr(FindOpenBag(ch, words.back()));
		if (!bag) {
			return false;
		}
		args = words.front();
		for (size_t j = 1; j < i; ++j) {
			args += " " + words[j];
		}
		break;
	}
	return true;
}

void ReportBatch(CharData *ch, const char *action, std::size_t selected, int done, int full) {
	const int total = static_cast<int>(selected);
	if (ch->purged() || ch->IsNpc() || total < 2) {
		return;
	}
	auto message = fmt::format("{} {} из {}.", action, done, total);
	if (full) {
		message += fmt::format(" Не поместилось {}.", full);
	}
	if (total > done + full) {
		message += fmt::format(" Пропущено {}.", total - done - full);
	}
	SendMsgToChar(message + "\r\n", ch);
}

Pickup TryPickup(CharData *ch, ObjData *obj, ObjData *corpse, const char *target) {
	// Coins and purses must go through get_check_money (tax, autosplit, currencies).
	if (ch->IsNpc() || obj->get_type() == EObjType::kMoney || system_obj::is_purse(obj)) {
		return Pickup::kInventory;
	}
	const bool automatic = !target;
	ObjData *bag = nullptr;
	if (automatic) {
		const auto &label = ch->player_specials->auto_bag_label;
		if (label.empty()) {
			return Pickup::kInventory;
		}
		auto found = Find(ch, label);
		if (found.state == State::kReady && CheckBagFit(obj, found.bag) == BagFit::kFull) {
			found.state = State::kFull;
		}
		Notify(ch, found.state);
		if (found.state != State::kReady) {
			return Pickup::kInventory;
		}
		bag = found.bag;
	} else {
		if (!*target) {
			return Pickup::kInventory;
		}
		bag = FindOpenBag(ch, target);
		if (!bag) {
			return Pickup::kDenied;
		}
	}
	if (CheckBagFit(obj, bag) != BagFit::kFits) {
		if (automatic) {
			return Pickup::kInventory;
		}
		act("Вы не можете положить $o3 в $O3.", false, ch, obj, bag, kToChar);
		return Pickup::kDenied;
	}
	if (!CanTakeIntoBag(ch, obj)) {
		return Pickup::kDenied;
	}

	// A script may move or destroy either object. Keep both alive and verify
	// ownership again before detaching anything from the source.
	const auto item_ref = world_objects.get_by_raw_ptr(obj);
	const auto bag_ref = world_objects.get_by_raw_ptr(bag);
	const auto source_ref = corpse ? world_objects.get_by_raw_ptr(corpse) : nullptr;
	auto valid = [&]() {
		return !ch->purged() && !obj->get_extracted_list() && !bag->get_extracted_list() && IsBag(bag)
			&& (bag->get_carried_by() == ch || bag->get_worn_by() == ch)
			&& (corpse ? !corpse->get_extracted_list() && IS_CORPSE(corpse) && corpse->get_in_room() == ch->in_room
				&& obj->get_in_obj() == corpse : obj->get_in_room() == ch->in_room)
			&& !Closed(bag) && CheckBagFit(obj, bag) == BagFit::kFits;
	};
	if (!item_ref || !bag_ref || (corpse && !source_ref) || !valid()
		|| !get_otrigger(obj, ch) || !valid()
		|| !bloody::handle_transfer(nullptr, ch, obj) || !bloody::handle_transfer(ch, nullptr, obj, bag)
		|| !drop_otrigger(obj, ch, kOtrigPutContainer) || !valid()
		|| !put_otrigger(obj, ch, bag) || !valid() || !CanTakeIntoBag(ch, obj)) {
		return Pickup::kDenied;
	}
	if (corpse) {
		RemoveObjFromObj(obj);
	} else {
		RemoveObjFromRoom(obj);
	}
	const auto loot = obj->loot_source;
	PreparePlayerPickup(ch, obj);
	PlaceObjIntoObj(obj, bag);
	if (!corpse) {
		RunObjAffectTrigger(obj, ch, talents_actions::EActionTrigger::kGet);
	}
	if (!ch->purged() && !obj->get_extracted_list() && obj->get_in_obj() == bag) {
		msdp::ReceiveLoot(ch, obj, bag, loot);
		act(corpse ? "Вы взяли $o3 из трупа и положили в $O3." : "Вы подняли $o3 и положили в $O3.",
			false, ch, obj, bag, kToChar);
		act("$n положил$g $o3 в $O3.", true, ch, obj, bag, kToRoom | kToArenaListen);
	}
	return Pickup::kStored;
}
}  // namespace auto_bag
