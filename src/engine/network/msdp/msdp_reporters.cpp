#include "engine/network/msdp/msdp_notifications.h"
#include "engine/core/comm.h"
#include "msdp_reporters.h"
#include "msdp_senders.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/skills/skills.h"
#include "engine/db/world_objects.h"
#include "engine/db/world_characters.h"

#include <algorithm>
#include <sstream>
#include <unordered_map>

#include "engine/entities/obj_data.h"
#include "utils/utils_string.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/mechanics/sight.h"
#include "gameplay/mechanics/mount.h"

#include "engine/entities/char_data.h"
#include "gameplay/magic/magic.h"
#include "msdp_constants.h"
#include "engine/entities/zone.h"
#include "gameplay/core/game_limits.h"
#include "gameplay/core/experience.h"
#include "gameplay/mechanics/illumination.h"

namespace msdp {
// Reserve separate ranges for player shortcuts and opaque MSDP tokens.
// A client can continue to send @COMBAT_ID without ambiguity.
static constexpr unsigned kFirstCombatToken = 1000000000;

void CombatIds::clear_reports() {
	for (auto &[key, entry] : entries_) {
		entry.token.clear();
	}
}

void CombatIds::start(const std::shared_ptr<CharData> &viewer, const std::shared_ptr<CharData> &enemy, Time now) {
	if (!viewer || !enemy || viewer == enemy) {
		return;
	}
	if (viewer_.lock() != viewer) {
		clear();
		viewer_ = viewer;
	}
	// The game loop is single-threaded. Never encode a character UID.
	static std::uint64_t next_token = kFirstCombatToken;
	if (auto it = entries_.find(enemy.get()); it != entries_.end()
		&& now < it->second.until && !it->second.enemy.expired()) {
		it->second.until = Time::max();
		if (it->second.token.empty()) {
			it->second.token = std::to_string(next_token++);
		}
		return;
	}
	std::erase_if(entries_, [now](const auto &pair) {
		return pair.second.enemy.expired() || now >= pair.second.until;
	});
	// Reuse small numbers only after the entire encounter and all pursuits end.
	if (entries_.empty()) {
		next_number_ = 1;
	}
	const auto number = next_number_ < kFirstCombatToken ? std::to_string(next_number_++) : std::string{};
	entries_.emplace(enemy.get(), Entry{enemy, std::to_string(next_token++), number, Time::max()});
}

void CombatIds::remember(const std::shared_ptr<CharData> &viewer, const std::shared_ptr<CharData> &enemy) {
	start(viewer, enemy);
	last_ = enemy;
}

void CombatIds::finish(CharData *enemy, Time now) {
	const auto it = entries_.find(enemy);
	if (it != entries_.end() && it->second.until == Time::max()) {
		it->second.until = now + std::chrono::seconds(60);
	}
}

const CombatIds::Entry *CombatIds::lookup(CharData *viewer, CharData *enemy, Time now) const {
	const auto it = entries_.find(enemy);
	if (it == entries_.end() || now >= it->second.until || it->second.enemy.expired()
		|| viewer_.lock().get() != viewer) {
		return nullptr;
	}
	return &it->second;
}

std::shared_ptr<CharData> CombatIds::last(CharData *viewer, Time now) const {
	const auto enemy = last_.lock();
	return enemy && lookup(viewer, enemy.get(), now) ? enemy : nullptr;
}

std::string CombatIds::id(CharData *viewer, CharData *enemy, Time now) const {
	const auto *entry = lookup(viewer, enemy, now);
	return entry ? entry->token : std::string{};
}

std::string CombatIds::number(CharData *viewer, CharData *enemy, Time now) const {
	const auto *entry = lookup(viewer, enemy, now);
	return entry ? entry->number : std::string{};
}

std::shared_ptr<CharData> CombatIds::find(CharData *viewer, std::string_view token, Time now) const {
	if (!token.empty() && viewer_.lock().get() == viewer) {
		for (const auto &[key, entry] : entries_) {
			if (now < entry.until && (entry.token == token || entry.number == token)) {
				return entry.enemy.lock();
			}
		}
	}
	return nullptr;
}

std::string ViewIds::token(const void *key, const std::shared_ptr<const void> &owner, Scope scope) {
	auto &entry = entries_[key];
	if (entry.id.empty() || (entry.tracked && (entry.owner.expired() || entry.owner.lock() != owner)) || (!entry.tracked && owner)) {
		entry.owner = owner;
		entry.tracked = static_cast<bool>(owner);
		entry.id = std::to_string(next_++);
	}
	entry.scope = scope;
	entry.seen = true;
	return entry.id;
}

std::string ViewIds::character(CharData *ch) {
	return ch == viewer_ ? "0" : token(ch, character_list.get_character_by_address(ch), Scope::kRoom);
}

std::string ViewIds::object(ObjData *obj, Scope scope) {
	return token(obj, world_objects.get_by_raw_ptr(obj), scope);
}

namespace {
constexpr const char *kRoomDirections[EDirection::kMaxDirNum] = {"n", "e", "s", "w", "u", "d"};

bool CanViewRoom(const CharData *viewer) {
	if (!viewer) {
		return false;
	}
	const auto room = viewer->in_room;
	return room != kNowhere && room >= 0 && room < static_cast<RoomRnum>(world.size()) && world[room]
		&& !AFF_FLAGGED(viewer, EAffect::kBlind) && (!is_dark(room) || sight::CanSeeInDark(viewer));
}

bool CanReportRoom(const CharData *viewer) {
	return CanViewRoom(viewer) && !viewer->IsFlagged(EPrf::kBlindMode)
		&& !viewer->IsFlagged(EPlrFlag::kScriptWriter) && !ROOM_FLAGGED(viewer->in_room, ERoomFlag::kNoMapper);
}
}  // namespace

void RoomReporter::get(Variable::shared_ptr &response) {
	if (!CanReportRoom(descriptor()->character.get())) {
		return;
	}
	const auto rnum = descriptor()->character->in_room;
	RoomVnum vnum, to_vnum, from_vnum;

	if (zone_table[world[rnum]->zone_rn].copy_from_zone > 0) {
		vnum = zone_table[world[rnum]->zone_rn].copy_from_zone * 100 + world[rnum]->vnum % 100;
	} else {
		vnum = GET_ROOM_VNUM(rnum);
	}
	const auto from_rnum = descriptor()->character->get_from_room();
	// Сравниваем рнум с рнумом. Раньше тут стоял рнум прежней комнаты против внума новой, а они
	// не равны ни в одной зоне: смещение «внум минус рнум» внутри блока зон постоянно, но
	// нулевым не бывает (по миру их 813, от 100 до 289577). Значит случай, для которого ветка и
	// написана -- «комната та же, карту заново не слать», -- не срабатывал никогда, и карта
	// уходила клиенту каждый такт. Сработать могло только по совпадению, когда рнум прежней
	// комнаты случайно равен внуму новой: тогда наоборот, обновление карты терялось.
	if ((from_rnum == rnum) || (kNowhere == vnum)) {
		//добавил проверку если перемещаемся из неоткуда
		return;
	}

	const auto room_descriptor = std::make_shared<TableValue>();

	const auto exits = std::make_shared<TableValue>();
	const auto directions = world[rnum]->dir_option;
	std::string from_direction = "-";

	for (int i = 0; i < EDirection::kMaxDirNum; ++i) {
		if (directions[i]
			&& !EXIT_FLAGGED(directions[i], EExitFlag::kHidden)) {
			const auto to_rnum = directions[i]->to_room();
			if (to_rnum == kNowhere) {
				continue;
			}
			if (to_rnum == from_rnum) {
				from_direction = kRoomDirections[i];
			}
			if (zone_table[world[to_rnum]->zone_rn].copy_from_zone > 0) {
				to_vnum = zone_table[world[to_rnum]->zone_rn].copy_from_zone * 100 + world[to_rnum]->vnum % 100;
			} else {
				to_vnum = GET_ROOM_VNUM(to_rnum);
			}
			if (kNowhere != to_vnum)    // Anton Gorev (2016-05-01): Some rooms has exits that  lead to nowhere. It is a workaround.
			{
				exits->add(std::make_shared<Variable>(kRoomDirections[i],
						std::make_shared<StringValue>(std::to_string(to_vnum))));
			}
		}
	}

	/* convert string date into client's encoding */
	// output might be more than input up to 4 times (in case of utf-8) plus NULL terminator.
	std::shared_ptr<char> room_name(new char[1 + 4 * strlen(world[rnum]->name)], std::default_delete<char[]>());
	descriptor()->string_to_client_encoding(world[rnum]->name, room_name.get());

	// output might be more than input up to 4 times (in case of utf-8) plus NULL terminator.
	std::shared_ptr<char>
		zone_name(new char[4 * zone_table[world[rnum]->zone_rn].name.size()], std::default_delete<char[]>());
	descriptor()->string_to_client_encoding(zone_table[world[rnum]->zone_rn].name.c_str(), zone_name.get());

	room_descriptor->add(std::make_shared<Variable>("VNUM", std::make_shared<StringValue>(std::to_string(vnum))));
	room_descriptor->add(std::make_shared<Variable>("NAME", std::make_shared<StringValue>(room_name.get())));
	room_descriptor->add(std::make_shared<Variable>("AREA", std::make_shared<StringValue>(zone_name.get())));
	room_descriptor->add(std::make_shared<Variable>("ZONE", std::make_shared<StringValue>(std::to_string(vnum / 100))));


	if (zone_table[world[from_rnum]->zone_rn].copy_from_zone > 0) {
		from_vnum = zone_table[world[from_rnum]->zone_rn].copy_from_zone * 100 + world[from_rnum]->vnum % 100;
	} else {
		from_vnum = GET_ROOM_VNUM(from_rnum);
	}

	if (from_vnum != kNowhere) {
		room_descriptor->add(std::make_shared<Variable>("FROM_ROOM",
				std::make_shared<StringValue>(std::to_string(from_vnum))));
	}

	if (from_direction != "-") {
		room_descriptor->add(std::make_shared<Variable>("FROM_DIRECTION",
				std::make_shared<StringValue>(from_direction)));
	}

	const auto stype = SECTOR_TYPE_BY_VALUE.find(world[rnum]->sector_type);
	if (stype != SECTOR_TYPE_BY_VALUE.end()) {
		room_descriptor->add(std::make_shared<Variable>("TERRAIN",
				std::make_shared<StringValue>(stype->second)));
	}

	room_descriptor->add(std::make_shared<Variable>("EXITS", exits));

	response = std::make_shared<Variable>(constants::ROOM, room_descriptor);
}

namespace {
using ViewTable = std::shared_ptr<TableValue>;

void ViewField(const ViewTable &table, const char *key, const std::string &value) {
	table->add(std::make_shared<Variable>(key, std::make_shared<StringValue>(value)));
}

std::string ViewText(const DescriptorData *descriptor, std::string text) {
	text = utils::RemoveColors(std::move(text));
	while (!text.empty() && (text.back() == '\r' || text.back() == '\n')) {
		text.pop_back();
	}
	// In-band MSDP markers in builder / player text must never become nested fields.
	for (auto &c : text) {
		if (static_cast<unsigned char>(c) < 32 && c != '\r' && c != '\n' && c != '\t') {
			c = ' ';
		}
	}
	std::string encoded(4 * text.size() + 1, '\0');
	descriptor->string_to_client_encoding(text.c_str(), encoded.data());
	encoded.resize(std::char_traits<char>::length(encoded.c_str()));
	return encoded;
}

const char *ViewObjectKind(ObjData *obj) {
	if (IS_CORPSE(obj)) {
		return "CORPSE";
	}
	switch (obj->get_type()) {
		case EObjType::kContainer: return "CONTAINER";
		case EObjType::kFountain: return "FOUNTAIN";
		case EObjType::kLiquidContainer: return "DRINK_CONTAINER";
		case EObjType::kBook: return "BOOK";
		case EObjType::kNote: return "NOTE";
		case EObjType::kMoney: return "MONEY";
		default: return "ITEM";
	}
}

// Use the same ten-point scale for the room and the current combat opponent.
std::string CombatHealth(const CharData *ch) {
	return std::to_string(posi_value(ch->get_hit(), ch->get_real_max_hit()) * 10);
}

const char *ViewPosition(EPosition pos) {
	switch (pos) {
		case EPosition::kDead: return "DEAD";
		case EPosition::kPerish: return "MORTALLY_WOUNDED";
		case EPosition::kIncap: return "INCAPACITATED";
		case EPosition::kStun: return "STUNNED";
		case EPosition::kSleep: return "SLEEPING";
		case EPosition::kRest: return "RESTING";
		case EPosition::kSit: return "SITTING";
		case EPosition::kFight: return "FIGHTING";
		case EPosition::kStand: return "STANDING";
		default: return "";
	}
}

bool VisibleRoomCharacter(CharData *viewer, CharData *ch) {
	return ch == viewer || (ch->in_room == viewer->in_room && HERE(ch) && sight::CanSee(viewer, ch)
		&& !(mount::IsHorse(ch) && mount::IsOnHorse(ch->get_master())));
}

bool VisibleGroupMember(CharData *viewer, CharData *ch) {
	return !viewer->IsNpc() && AFF_FLAGGED(viewer, EAffect::kGroup)
		&& AFF_FLAGGED(ch, EAffect::kGroup) && group::same_group(viewer, ch);
}

// One-shot payloads go through the usual MSDP framing, but are never cached or replayed.
class Notification final : public AbstractReporter {
 public:
	Notification(const std::string &name, const ViewTable &value)
		: variable_(std::make_shared<Variable>(name, value)) {}
	void get(Variable::shared_ptr &response) override { response = variable_; }
 private:
	Variable::shared_ptr variable_;
};

bool Subscribed(CharData *viewer, const std::string &name) {
	return viewer && viewer->desc && viewer->desc->character.get() == viewer
		&& viewer->desc->msdp_subscribed(name);
}

// Choose a usable word from the displayed name. Never publish the complete alias list.
// Prefer the noun at the end of a short name ("стальной нож" -> "нож").
std::string ViewKeyword(const DescriptorData *d, const std::string &name, const std::string &aliases) {
	std::istringstream words(utils::RemoveColors(name));
	std::string word, result;
	while (words >> word) {
		if (word.find_first_of(".;!|&\r\n") == std::string::npos
			&& !is_number(word) && isname(word, aliases)) {
			result = word;
		}
	}
	if (result.empty()) {
		std::istringstream keys(aliases);
		if (keys >> word && word.find_first_of(".;!|&\r\n") == std::string::npos && !is_number(word)) {
			result = word;
		}
	}
	return ViewText(d, result);
}

const char *LockState(bool closed, bool locked) {
	if (!closed) {
		return "OPEN";
	}
	return locked ? "LOCKED" : "CLOSED";
}

const char *ContainerState(ObjData *obj) {
	if (!obj || obj->get_type() != EObjType::kContainer) {
		return "";
	}
	return LockState(IS_SET(GET_OBJ_VAL(obj, 1), EContainerFlag::kShutted),
					 IS_SET(GET_OBJ_VAL(obj, 1), EContainerFlag::kLockedUp));
}

void ObjectFields(const DescriptorData *d, ObjData *obj, const ViewTable &item) {
	ViewField(item, "NAME", ViewText(d, obj->get_short_description()));
	ViewField(item, "TYPE", ViewObjectKind(obj));
	ViewField(item, "KEYWORD", ViewKeyword(d, obj->get_short_description(), obj->get_aliases()));
	ViewField(item, "CONTAINER_STATE", ContainerState(obj));
}

// Build a row only after its final count is known (MSDP caches serialized sizes).
// Containers, corpses and quest props always remain individually addressable.
class ViewObjects {
 public:
	ViewObjects(const DescriptorData *d, ViewIds::Scope scope) : descriptor_(d), scope_(scope) {}

	void add(ObjData *obj) {
		auto *viewer = descriptor_->character.get();
		const auto appearance = scope_ == ViewIds::Scope::kRoom
			? obj->get_description() + char_get_custom_label(obj, viewer) + sight::ObjectAppearance(obj, viewer)
			: char_get_custom_label(obj, viewer);
		if (first_ && (obj->get_type() == EObjType::kContainer || first_->get_type() != obj->get_type()
			|| sight::quest_item(obj) || sight::quest_item(first_) || appearance != appearance_
			|| !IsObjsStackable(obj, first_))) {
			flush();
		}
		if (!first_) {
			first_ = obj;
			appearance_ = appearance;
		}
		ids_.push_back(descriptor_->msdp_view_ids.object(obj, scope_));
	}

	std::shared_ptr<ArrayValue> finish() {
		flush();
		return items_;
	}

 private:
	void flush() {
		if (!first_) {
			return;
		}
		auto item = std::make_shared<TableValue>();
		ObjectFields(descriptor_, first_, item);
		ViewField(item, scope_ == ViewIds::Scope::kRoom ? "DESCRIPTION" : "LABEL", ViewText(descriptor_, appearance_));
		ViewField(item, "ID", ids_.front());
		ViewField(item, "COUNT", std::to_string(ids_.size()));
		auto ids = std::make_shared<ArrayValue>();
		for (const auto &id : ids_) {
			ids->add(std::make_shared<StringValue>(id));
		}
		item->add(std::make_shared<Variable>("IDS", ids));
		items_->add(item);
		ids_.clear();
		first_ = nullptr;
	}
	const DescriptorData *descriptor_;
	ViewIds::Scope scope_;
	std::shared_ptr<ArrayValue> items_ = std::make_shared<ArrayValue>();
	ObjData *first_{};
	std::string appearance_;
	std::vector<std::string> ids_;
};

void SendContainer(CharData *viewer, ObjData *container, const char *status,
				   const std::shared_ptr<ArrayValue> &items, const std::string &detail) {
	auto view = std::make_shared<TableValue>();
	ViewField(view, "STATUS", status);
	auto &ids = viewer->desc->msdp_view_ids;
	if (container) {
		ObjectFields(viewer->desc, container, view);
		const bool on_floor = container->get_in_room() == viewer->in_room && viewer->desc->msdp_subscribed(constants::ROOM_VIEW);
		ViewField(view, "ID", ids.object(container, on_floor ? ViewIds::Scope::kRoom : ViewIds::Scope::kInspection));
	} else {
		for (const auto *key : {"NAME", "TYPE", "KEYWORD", "CONTAINER_STATE", "ID"}) {
			ViewField(view, key, "");
		}
	}
	ids.finish(ViewIds::Scope::kInspection);
	ViewField(view, "LABEL", container ? ViewText(viewer->desc, char_get_custom_label(container, viewer)) : "");
	ViewField(view, "DETAIL", ViewText(viewer->desc, detail));
	view->add(std::make_shared<Variable>("ITEMS", items));
	ReportSender(viewer->desc).send(std::make_shared<Notification>(constants::CONTAINER_VIEW, view));
}
}  // namespace

void NotifyContainer(CharData *viewer, ObjData *container, Inspection status, const std::string &detail) {
	if (!Subscribed(viewer, constants::CONTAINER_VIEW)) {
		return;
	}
	auto &ids = viewer->desc->msdp_view_ids;
	ids.observe(viewer, viewer->in_room);
	ids.begin(ViewIds::Scope::kInspection);
	ViewObjects items(viewer->desc, ViewIds::Scope::kInspection);
	const char *result = "MISSING";
	switch (status) {
		case Inspection::kOpen:
			result = "OPEN";
			for (auto *obj = container->get_contains(); obj; obj = obj->get_next_content()) {
				if (sight::CanSeeObj(viewer, obj)) {
					items.add(obj);
				}
			}
			break;
		case Inspection::kClosed: result = ContainerState(container); break;
		case Inspection::kDenied: result = "DENIED"; break;
		case Inspection::kMissing: break;
		case Inspection::kNotContainer: result = "NOT_CONTAINER"; break;
		case Inspection::kDrink: result = "DRINK"; break;
	}
	SendContainer(viewer, container, result, items.finish(), detail);
}

void NotifyDepot(CharData *viewer, ObjData *container, const std::list<std::shared_ptr<ObjData>> &contents) {
	if (!Subscribed(viewer, constants::CONTAINER_VIEW)) {
		return;
	}
	// The personal depot displays its owner's list, not the room object's contents.
	auto &ids = viewer->desc->msdp_view_ids;
	ids.observe(viewer, viewer->in_room);
	ids.begin(ViewIds::Scope::kInspection);
	ViewObjects items(viewer->desc, ViewIds::Scope::kInspection);
	for (const auto &obj : contents) {
		items.add(obj.get());
	}
	SendContainer(viewer, container, "OPEN", items.finish(), "");
}

static bool CanAddressOpponent(CharData *viewer, CharData *target) {
	return viewer && viewer->desc && viewer->desc->character.get() == viewer
		&& viewer->desc->state == EConState::kPlaying && viewer->GetPosition() > EPosition::kSleep
		&& target && target != viewer && !target->purged() && target->GetPosition() != EPosition::kDead
		&& target->in_room == viewer->in_room && GET_RACE(target) != ENpcRace::kConstruct
		&& CanViewRoom(viewer) && VisibleRoomCharacter(viewer, target);
}

std::string CombatNumber(CharData *viewer, CharData *enemy) {
	if (!viewer || !viewer->desc) {
		return {};
	}
	const auto number = viewer->desc->msdp_combat_ids.number(viewer, enemy);
	return !number.empty() && CanAddressOpponent(viewer, enemy) ? number : std::string{};
}

CharData *ResolveCombatId(CharData *viewer, std::string_view argument) {
	if (!viewer || !viewer->desc || !argument.starts_with('@')) {
		return nullptr;
	}
	const auto &ids = viewer->desc->msdp_combat_ids;
	const auto token = argument.substr(1);
	const auto target = token.empty() ? ids.last(viewer) : ids.find(viewer, token);
	if (!target || character_list.get_character_by_address(target.get()) != target
		|| !CanAddressOpponent(viewer, target.get())) {
		return nullptr;
	}
	if (!token.empty() && token != ids.number(viewer, target.get())
		&& (!CanReportRoom(viewer) || (!Subscribed(viewer, constants::ROOM_VIEW)
			&& !Subscribed(viewer, constants::ROOM_EVENT)))) {
		return nullptr;
	}
	const auto &people = world[viewer->in_room]->people;
	return std::find(people.begin(), people.end(), target.get()) != people.end() ? target.get() : nullptr;
}

static void AddCombatId(const ViewTable &row, CharData *viewer, CharData *other, bool fighting) {
	if (!viewer->desc || viewer->desc->character.get() != viewer) {
		return;
	}
	auto &ids = viewer->desc->msdp_combat_ids;
	if (fighting) {
		ids.start(viewer->desc->character, character_list.get_character_by_address(other));
	}
	const auto token = ids.id(viewer, other);
	if (!token.empty()) {
		ViewField(row, "COMBAT_ID", token);
		ViewField(row, "COMBAT_NUMBER", ids.number(viewer, other));
	}
}

void NotifyRoom(RoomEvent event, CharData *actor, CharData *target) {
	// SetEnemy sends END before replacing the old pointer. Start the grace period
	// only when the last direction of the fight ends, even if visibility was lost.
	if (event == RoomEvent::kCombatEnd) {
		const auto other = character_list.get_character_by_address(target);
		if (!other || other->GetEnemy() != actor) {
			if (actor->desc) {
				actor->desc->msdp_combat_ids.finish(target);
			}
			if (other && other->desc) {
				other->desc->msdp_combat_ids.finish(actor);
			}
		}
	}
	const auto room = actor->in_room;
	if (room == kNowhere || room < 0 || room >= static_cast<RoomRnum>(world.size()) || !world[room]) {
		return;
	}
	const auto &people = world[room]->people;
	if (event == RoomEvent::kLeave && actor->desc) {
		actor->desc->msdp_view_ids.reset();
	}
	const bool combat = event == RoomEvent::kCombatStart || event == RoomEvent::kCombatEnd;
	for (auto *viewer : people) {
		if ((!combat && viewer == actor) || !viewer->desc || viewer->desc->character.get() != viewer) {
			continue;
		}
		auto &ids = viewer->desc->msdp_view_ids;
		const bool subscribed = Subscribed(viewer, constants::ROOM_EVENT);
		const bool participant = combat && (viewer == actor || viewer == target);
		const bool start = participant && event == RoomEvent::kCombatStart;
		if ((!subscribed && !start) || viewer->in_room != room
			|| viewer->GetPosition() <= EPosition::kSleep || !CanViewRoom(viewer)) {
			if (event == RoomEvent::kLeave) {
				ids.forget(actor);
			}
			continue;
		}
		// Neither the old target of a redirect nor a character temporarily out of the
		// room may be dereferenced just because a fight pointer still refers to them.
		if (combat && (std::find(people.begin(), people.end(), target) == people.end()
			|| std::find(people.begin(), people.end(), actor) == people.end())) {
			continue;
		}
		if (!VisibleRoomCharacter(viewer, actor) || GET_RACE(actor) == ENpcRace::kConstruct
			|| (combat && (!VisibleRoomCharacter(viewer, target) || GET_RACE(target) == ENpcRace::kConstruct))) {
			if (event == RoomEvent::kLeave) {
				ids.forget(actor);
			}
			continue;
		}

		auto *other = viewer == actor ? target : actor;
		if (start && !viewer->IsNpc() && CanAddressOpponent(viewer, other)) {
			auto &combat_ids = viewer->desc->msdp_combat_ids;
			combat_ids.start(viewer->desc->character, character_list.get_character_by_address(other));
			// An attack and its immediate response form one pair. Announce a
			// change of our own target even if it was already attacking us.
			const auto number = combat_ids.number(viewer, other);
			if (!number.empty() && (viewer == actor || viewer->GetEnemy() != other)) {
				SendMsgToChar(viewer, "%s [@%s] %s\r\n", other->get_name().c_str(), number.c_str(),
					viewer == actor ? "теперь ваша цель." : "атакует вас.");
			}
		}
		if (!subscribed || !CanReportRoom(viewer)) {
			continue;
		}
		ids.observe(viewer, room);
		auto notice = std::make_shared<TableValue>();
		if (participant || !combat) {
			AddCombatId(notice, viewer, other, false);
		}
		const char *type = "";
		switch (event) {
			case RoomEvent::kEnter: type = "ENTER"; break;
			case RoomEvent::kLeave: type = "LEAVE"; break;
			case RoomEvent::kCombatStart: type = "COMBAT_START"; break;
			case RoomEvent::kCombatEnd: type = "COMBAT_END"; break;
		}
		ViewField(notice, "TYPE", type);
		ViewField(notice, "ACTOR_ID", ids.character(actor));
		if (event == RoomEvent::kLeave) {
			ids.forget(actor);
		}
		ViewField(notice, "ACTOR", ViewText(viewer->desc, actor->get_name()));
		ViewField(notice, "ACTOR_SELF", actor == viewer ? "1" : "0");
		if (combat) {
			ViewField(notice, "TARGET_ID", ids.character(target));
			ViewField(notice, "TARGET", ViewText(viewer->desc, target->get_name()));
			ViewField(notice, "TARGET_SELF", target == viewer ? "1" : "0");
		}
		ReportSender(viewer->desc).send(std::make_shared<Notification>(constants::ROOM_EVENT, notice));
	}
}

void RoomViewReporter::get(Variable::shared_ptr &response) {
	auto *viewer = descriptor()->character.get();
	if (!viewer || descriptor()->state != EConState::kPlaying) {
		return;
	}
	const auto room = viewer->in_room;
	// Unlike the map, this is a replacement snapshot. Clear the last view on loss of sight.
	const bool visible = viewer->GetPosition() > EPosition::kSleep && CanReportRoom(viewer);
	auto view = std::make_shared<TableValue>();
	auto people = std::make_shared<ArrayValue>();
	auto &tokens = descriptor()->msdp_view_ids;
	if (!visible) {
		tokens.reset();
	}
	tokens.observe(viewer, room);
	tokens.begin(ViewIds::Scope::kRoom);
	ViewObjects ground(descriptor(), ViewIds::Scope::kRoom);
	auto exits = std::make_shared<TableValue>();
	auto door_affects = std::make_shared<TableValue>();
	auto text = [this](const std::string &str) { return ViewText(descriptor(), str); };
	ViewField(view, "VISIBLE", visible ? "1" : "0");
	ViewField(view, "NAME", visible && world[room]->name ? text(world[room]->name) : "");
	ViewField(view, "DESCRIPTION", visible ? text(sight::RoomDescription(viewer)) : "");
	ViewField(view, "ROOM_AFFECTS", visible ? text(sight::RoomAffectsText(viewer, false)) : "");
	ViewField(view, "ENVIRONMENT", visible ? text(sight::RoomEnvironmentText(viewer)) : "");

	// Only link targets present in this snapshot, even if we have seen them before.
	std::unordered_map<CharData *, std::string> ids;
	std::vector<CharData *> characters;
	if (visible) {
		ids.emplace(viewer, "0");
		for (auto *obj : world[room]->contents) {
			if (obj->get_extracted_list() || obj->get_in_room() != room
				|| !sight::CanSeeObj(viewer, obj) || obj->get_description().empty()) {
				continue;
			}
			ground.add(obj);
		}
	}
	auto objects = ground.finish();
	if (visible) {
		for (auto *ch : world[room]->people) {
			if (ch == viewer || !VisibleRoomCharacter(viewer, ch)) {
				continue;
			}
			// Constructs are displayed as scenery. Do not identify them as NPCs.
			if (GET_RACE(ch) == ENpcRace::kConstruct) {
				auto item = std::make_shared<TableValue>();
				const auto id = tokens.character(ch);
				ViewField(item, "ID", id);
				ViewField(item, "COUNT", "1");
				ViewField(item, "KEYWORD", ViewKeyword(descriptor(), ch->get_name(), ch->GetCharAliases()));
				ViewField(item, "CONTAINER_STATE", "");
				auto object_ids = std::make_shared<ArrayValue>();
				object_ids->add(std::make_shared<StringValue>(id));
				item->add(std::make_shared<Variable>("IDS", object_ids));
				ViewField(item, "TYPE", "ITEM");
				ViewField(item, "NAME", text(ch->get_name()));
				ViewField(item, "DESCRIPTION", text(sight::UsesLongDescription(ch) ? ch->player_data.long_descr : ch->get_name()));
				objects->add(item);
				continue;
			}
			characters.push_back(ch);
			ids.emplace(ch, tokens.character(ch));
		}
		for (int i = 0; i < EDirection::kMaxDirNum; ++i) {
			const auto &exit = world[room]->dir_option[i];
			if (exit && exit->to_room() != kNowhere && !EXIT_FLAGGED(exit, EExitFlag::kHidden)) {
				const bool closed = EXIT_FLAGGED(exit, EExitFlag::kClosed);
				ViewField(exits, kRoomDirections[i], LockState(closed, EXIT_FLAGGED(exit, EExitFlag::kLocked)));
				if (!exit->affected.empty() && (closed || !is_dark(exit->to_room()))) {
					const auto effect = sight::DoorAffectLook(viewer, exit);
					if (!effect.empty()) {
						ViewField(door_affects, kRoomDirections[i], text(effect));
					}
				}
			}
		}
	}
	tokens.finish(ViewIds::Scope::kRoom);
	auto target_id = [&ids](CharData *ch) -> std::string {
		const auto target = ids.find(ch->GetEnemy());
		return target == ids.end() ? "" : target->second;
	};
	ViewField(view, "SELF_TARGET_ID", visible ? target_id(viewer) : "");
	for (auto *ch : characters) {
		auto person = std::make_shared<TableValue>();
		ViewField(person, "ID", ids.at(ch));
		ViewField(person, "NAME", text(ch->get_name()));
		ViewField(person, "KEYWORD", ViewKeyword(descriptor(), ch->get_name(), ch->GetCharAliases()));
		ViewField(person, "TYPE", ch->IsNpc() ? "NPC" : "PLAYER");
		const auto description = ch->IsNpc() ? (sight::UsesLongDescription(ch) ? ch->player_data.long_descr : ch->get_npc_name())
											 : ch->race_or_title();
		ViewField(person, "DESCRIPTION", text(description));
		// A client may subscribe in the middle of a fight.
		AddCombatId(person, viewer, ch, viewer->GetEnemy() == ch || ch->GetEnemy() == viewer);
		ViewField(person, "POSITION", ViewPosition(ch->GetPosition()));
		ViewField(person, "HEALTH", CombatHealth(ch));
		ViewField(person, "HEALTH_TEXT", text(sight::HealthDescription(ch)));
		const bool grouped = VisibleGroupMember(viewer, ch);
		ViewField(person, "GROUP", grouped ? (ch->has_master() ? "MEMBER" : "LEADER") : "");
		std::string owner;
		if (ch->IsNpc() && ch->has_master() && (ch->IsFlagged(EMobFlag::kCompanion) || IsCharmice(ch) || mount::IsHorse(ch))) {
			auto *master = ch->get_master();
			const auto it = ids.find(master);
			if (it != ids.end() && (master == viewer || VisibleGroupMember(viewer, master))) {
				owner = it->second;
			}
		}
		ViewField(person, "OWNER_ID", owner);
		ViewField(person, "TARGET_ID", ch->GetPosition() == EPosition::kFight ? target_id(ch) : "");
		auto affects = std::make_shared<ArrayValue>();
		for (const auto &name : sight::VisibleCharacterAffects(viewer, ch)) {
			affects->add(std::make_shared<StringValue>(name));
		}
		person->add(std::make_shared<Variable>("AFFECTS", affects));
		people->add(person);
	}
	// Child sizes are captured by Variable at construction, so attach only complete collections.
	view->add(std::make_shared<Variable>("CHARACTERS", people));
	view->add(std::make_shared<Variable>("OBJECTS", objects));
	view->add(std::make_shared<Variable>("EXITS", exits));
	view->add(std::make_shared<Variable>("DOOR_AFFECTS", door_affects));
	response = std::make_shared<Variable>(constants::ROOM_VIEW, view);
}

void GoldReporter::get(Variable::shared_ptr &response) {
	const auto gold = std::make_shared<TableValue>();

	const auto pocket_money = std::to_string(currencies::GetHand(*descriptor()->character, currencies::kGold));
	gold->add(std::make_shared<Variable>("POCKET",
			std::make_shared<StringValue>(pocket_money)));

	const auto bank_money = std::to_string(currencies::GetBank(*descriptor()->character, currencies::kGold));
	gold->add(std::make_shared<Variable>("BANK",
										 std::make_shared<StringValue>(bank_money)));

	response = std::make_shared<Variable>(constants::GOLD, gold);
}

void MaxHitReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_real_max_hit());
	response = std::make_shared<Variable>(constants::MAX_HIT,
										  std::make_shared<StringValue>(value));
}

void MaxMoveReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_real_max_move());
	response = std::make_shared<Variable>(constants::MAX_MOVE,
										  std::make_shared<StringValue>(value));
}

void MaxManaReporter::get(Variable::shared_ptr &response) {
	const auto max_mana = std::to_string(Mana(GetRealWis((descriptor()->character).get())));
	response = std::make_shared<Variable>("MAX_MANA",
										  std::make_shared<StringValue>(max_mana));
}

// Принятые в MSDP имена. Источники данных те же, что у STATE, MAX_HIT и MAX_MOVE --
// расходятся только имена, под которыми их спрашивают.
void HealthReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_hit());
	response = std::make_shared<Variable>(constants::HEALTH, std::make_shared<StringValue>(value));
}

void HealthMaxReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_real_max_hit());
	response = std::make_shared<Variable>(constants::HEALTH_MAX, std::make_shared<StringValue>(value));
}

void MovementReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_move());
	response = std::make_shared<Variable>(constants::MOVEMENT, std::make_shared<StringValue>(value));
}

void MovementMaxReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(descriptor()->character->get_real_max_move());
	response = std::make_shared<Variable>(constants::MOVEMENT_MAX, std::make_shared<StringValue>(value));
}

void ManaReporter::get(Variable::shared_ptr &response) {
	// Тому, кто маной не колдует, отвечать нечем: пустого ответа клиент и ждёт, это не ошибка
	// (см. molchanie репортёра в msdp_senders.cpp). Так же поступает и STATE -- он просто не
	// кладёт в таблицу поле CURRENT_MANA.
	if (!IS_MANA_CASTER(descriptor()->character)) {
		return;
	}
	const auto value = std::to_string(descriptor()->character->mem_queue.stored);
	response = std::make_shared<Variable>(constants::MANA, std::make_shared<StringValue>(value));
}

void ManaMaxReporter::get(Variable::shared_ptr &response) {
	if (!IS_MANA_CASTER(descriptor()->character)) {
		return;
	}
	const auto value = std::to_string(Mana(GetRealWis((descriptor()->character).get())));
	response = std::make_shared<Variable>(constants::MANA_MAX, std::make_shared<StringValue>(value));
}

void CharacterNameReporter::get(Variable::shared_ptr &response) {
	char buffer[kMaxInputLength] = {0};
	descriptor()->string_to_client_encoding(GET_NAME(descriptor()->character), buffer);
	response = std::make_shared<Variable>(constants::CHARACTER_NAME, std::make_shared<StringValue>(buffer));
}

void ServerIdReporter::get(Variable::shared_ptr &response) {
	// Имя мада латиницей: по нему клиентские скрипты отличают сервер, и перекодировать тут
	// нечего.
	response = std::make_shared<Variable>(constants::SERVER_ID, std::make_shared<StringValue>("Bylins"));
}

void ServerTimeReporter::get(Variable::shared_ptr &response) {
	const auto now = time(nullptr);
	char value[8] = {0};
	// localtime + strftime -- так время форматируют и в остальном коде (glory_misc.cpp). Через
	// localtime_r нельзя: это POSIX, и windows-сборки CI на нем падают.
	strftime(value, sizeof(value), "%H:%M", localtime(&now));
	response = std::make_shared<Variable>(constants::SERVER_TIME, std::make_shared<StringValue>(value));
}

void WorldTimeReporter::get(Variable::shared_ptr &response) {
	// Игровое время: у нас из суток значимы только часы.
	const auto value = std::to_string(time_info.hours);
	response = std::make_shared<Variable>(constants::WORLD_TIME, std::make_shared<StringValue>(value));
}

void AlignmentReporter::get(Variable::shared_ptr &response) {
	const auto value = std::to_string(alignment::GetAlignment(descriptor()->character.get()));
	response = std::make_shared<Variable>(constants::ALIGNMENT, std::make_shared<StringValue>(value));
}

void ExperienceTnlReporter::get(Variable::shared_ptr &response) {
	const auto ch = descriptor()->character.get();
	const auto value = std::to_string(experience::GetExpUntilNextLvl(ch, GetRealLevel(ch) + 1));
	response = std::make_shared<Variable>(constants::EXPERIENCE_TNL, std::make_shared<StringValue>(value));
}

void OpponentNameReporter::get(Variable::shared_ptr &response) {
	const auto enemy = descriptor()->character->GetEnemy();
	if (!enemy) {
		return;
	}
	char buffer[kMaxInputLength] = {0};
	descriptor()->string_to_client_encoding(GET_NAME(enemy), buffer);
	response = std::make_shared<Variable>(constants::OPPONENT_NAME, std::make_shared<StringValue>(buffer));
}

void OpponentLevelReporter::get(Variable::shared_ptr &response) {
	const auto enemy = descriptor()->character->GetEnemy();
	if (!enemy) {
		return;
	}
	const auto value = std::to_string(GetRealLevel(enemy));
	response = std::make_shared<Variable>(constants::OPPONENT_LEVEL, std::make_shared<StringValue>(value));
}

void OpponentHealthReporter::get(Variable::shared_ptr &response) {
	const auto enemy = descriptor()->character->GetEnemy();
	if (!enemy) {
		return;
	}
	// Процентами, а не в точных хитах, -- так же, как GROUP отдаёт жизнь согруппников. Точное
	// число было бы осведомлённостью, которой у игрока в бою нет.
	const auto value = CombatHealth(enemy);
	response = std::make_shared<Variable>(constants::OPPONENT_HEALTH, std::make_shared<StringValue>(value));
}

void OpponentHealthMaxReporter::get(Variable::shared_ptr &response) {
	const auto enemy = descriptor()->character->GetEnemy();
	if (!enemy) {
		return;
	}
	// Раз OPPONENT_HEALTH в процентах, максимум по договорённости -- сотня.
	response = std::make_shared<Variable>(constants::OPPONENT_HEALTH_MAX, std::make_shared<StringValue>("100"));
}

void LevelReporter::get(Variable::shared_ptr &response) {
	const auto level = std::to_string(GetRealLevel(descriptor()->character));
	response = std::make_shared<Variable>(constants::LEVEL,
										  std::make_shared<StringValue>(level));
}

void ExperienceReporter::get(Variable::shared_ptr &response) {
	const auto experience = std::to_string(descriptor()->character->get_exp());
	response = std::make_shared<Variable>(constants::EXPERIENCE,
										  std::make_shared<StringValue>(experience));
}

void StateReporter::get(Variable::shared_ptr &response) {
	const auto state = std::make_shared<TableValue>();

	const auto current_hp = std::to_string(descriptor()->character->get_hit());
	state->add(std::make_shared<Variable>("CURRENT_HP",
										  std::make_shared<StringValue>(current_hp)));
	const auto current_move = std::to_string(descriptor()->character->get_move());
	state->add(std::make_shared<Variable>("CURRENT_MOVE",
										  std::make_shared<StringValue>(current_move)));

	if (IS_MANA_CASTER(descriptor()->character)) {
		const auto current_mana = std::to_string(descriptor()->character->mem_queue.stored);
		state->add(std::make_shared<Variable>("CURRENT_MANA",
											  std::make_shared<StringValue>(current_mana)));
	}

	response = std::make_shared<Variable>(constants::STATE, state);
}

void GroupReporter::append_char(const std::shared_ptr<ArrayValue> &group,
								const CharData *ch,
								const CharData *character,
								const bool leader) {
	// issue #3666: член группы мог быть экстракчен (убит) в этом же пульсе, но ещё висит в
	// followers. in_room == kNowhere -- канон признак "готовится к удалению" (purged устарел).
	// Чтение статов такого = use-after-purge (SYSERR в get_wis). Пропускаем.
	if (!character || character->in_room == kNowhere) {
		return;
	}
	if (ch->IsFlagged(EPrf::kNoClones)
		&& character->IsNpc()
		&& (character->IsFlagged(EMobFlag::kClone)
			|| GET_MOB_VNUM(character) == kMobKeeper)) {
		return;
	}
	const auto member = std::make_shared<TableValue>();

	char buffer[kMaxInputLength] = {0};
	descriptor()->string_to_client_encoding(GET_NAME(character), buffer);
	member->add(std::make_shared<Variable>("NAME",
										   std::make_shared<StringValue>(buffer)));
	const auto hp_percents =
		std::to_string(posi_value(character->get_hit(), character->get_real_max_hit()) * 10);    // *10 to show percents
	member->add(std::make_shared<Variable>("HEALTH", std::make_shared<StringValue>(hp_percents)));

	const auto move_percents =
		std::to_string(posi_value(character->get_move(), character->get_real_max_move()) * 10);// *10 to show percents
	member->add(std::make_shared<Variable>("MOVE", std::make_shared<StringValue>(move_percents)));

	const bool same_room = ch->in_room == character->in_room;
	member->add(std::make_shared<Variable>("IS_HERE", std::make_shared<StringValue>(same_room ? "1" : "0")));

	const int memory = get_mem(character);
	member->add(std::make_shared<Variable>("MEM_TIME", std::make_shared<StringValue>(std::to_string(memory))));

	std::string affects;
	affects += AFF_FLAGGED(character, EAffect::kSanctuary)
			   ? "О"
			   : (AFF_FLAGGED(character, EAffect::kPrismaticAura) ? "П" : "");
	if (AFF_FLAGGED(character, EAffect::kWaterBreath)) {
		affects += "Д";
	}

	if (AFF_FLAGGED(character, EAffect::kInvisible)) {
		affects += "Н";
	}

	if (AFF_FLAGGED(character, EAffect::kSingleLight)
		|| AFF_FLAGGED(character, EAffect::kHolyLight)
		|| (GET_EQ(character, EEquipPos::kLight)
			&& GET_OBJ_VAL(GET_EQ(character, EEquipPos::kLight), 2))) {
		affects += "С";
	}

	if (AFF_FLAGGED(character, EAffect::kFly)) {
		affects += "Л";
	}

	if (!character->IsNpc() && mount::IsOnHorse(character)) {
		affects += "В";
	}

	if (character->IsNpc()
		&& IsCharmExpiring(character)) {
		affects += "Т";
	}

	descriptor()->string_to_client_encoding(affects.c_str(), buffer);
	member->add(std::make_shared<Variable>("AFFECTS", std::make_shared<StringValue>(buffer)));

	const auto leader_value = leader ? "leader" : (character->IsNpc() ? "npc" : "pc");
	member->add(std::make_shared<Variable>("ROLE", std::make_shared<StringValue>(leader_value)));

	char position[kMaxInputLength];
	sprinttype(static_cast<int>(character->GetPosition()), position_types, position);
	descriptor()->string_to_client_encoding(position, buffer);
	member->add(std::make_shared<Variable>("POSITION", std::make_shared<StringValue>(buffer)));

	group->add(member);
}

int GroupReporter::get_mem(const CharData *character) const {
	int result = 0;
	if (!character->IsNpc()
		&& ((!IS_MANA_CASTER(character) && !character->mem_queue.Empty())
			|| (IS_MANA_CASTER(character) && character->mem_queue.stored < Mana(GetRealWis(character))))) {
		auto div = CalcManaGain(character);
		if (div > 0) {
			if (!IS_MANA_CASTER(character)) {
				result = std::max(0, 1 + character->mem_queue.total - character->mem_queue.stored);
				result = result * 60 / div;
			} else {
				result = std::max(0, 1 + Mana(GetRealWis(character)) - character->mem_queue.stored);
				result = result / div;
			}
		} else {
			result = -1;
		}
	}

	return result;
}

void GroupReporter::get(Variable::shared_ptr &response) {
	/*
	format: array of tables of
	{
	"NAME" : <name>;
	"HEALTH" : <hit_percent>;
	"MOVE" : <move_percent>;
	"IS_HERE" : (1|0);
	"MEM_TIME" : <mem_time>;
	"AFFECTS" : affects;
	"ROLE" : (leader/pc/npc);
	"POSITION" : <position>
	}
	*/
	const auto group_descriptor = std::make_shared<ArrayValue>();
	const auto ch = descriptor()->character.get();
	// issue #3586: не раскрывать группу того, за кем персонаж просто следует.
	// Членство в группе -- это флаг kGroup (ставится и лидеру, и согруппникам,
	// см. group::perform_group), а не follow-отношение. Без этой проверки
	// заследовавшийся не-член получал полное состояние чужой группы. Гейт тот же,
	// что в group::print_list_group ("Но вы же не член группы!"). Не в группе --
	// отдаём пустой GROUP.
	if (ch && AFF_FLAGGED(ch, EAffect::kGroup)) {
		const auto master = ch->has_master() ? ch->get_master() : ch;
		append_char(group_descriptor, ch, master, true);
		for (auto *f : master->followers) {
			if (!AFF_FLAGGED(f, EAffect::kGroup)
				&& !(f->IsFlagged(EMobFlag::kCompanion))) {
				continue;
			}

			append_char(group_descriptor, ch, f, false);

			// followers of a ch
			if (!AFF_FLAGGED(f, EAffect::kGroup)) {
				continue;
			}

			for (auto *ff : f->followers) {
				if (!(ff->IsFlagged(EMobFlag::kCompanion))) {
					continue;
				}

				append_char(group_descriptor, ch, ff, false);
			}
		}
	}

	response = std::make_shared<Variable>(constants::GROUP, group_descriptor);
}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
