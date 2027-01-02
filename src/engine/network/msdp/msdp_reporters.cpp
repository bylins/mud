#include "engine/network/msdp/msdp_loot.h"
#include "engine/network/msdp/msdp_notifications.h"
#include "engine/network/msdp/msdp_books.h"
#include "msdp_reporters.h"
#include "engine/network/msdp/msdp_services.h"
#include "msdp_actions.h"
#include "engine/core/iosystem.h"
#include "engine/core/comm.h"
#include "msdp_senders.h"
#include "msdp_trade.h"
#include "engine/ui/cmd/do_affects.h"
#include <map>
#include "engine/db/global_objects.h"
#include <charconv>
#include <chrono>
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/statistics/combat_log.h"
#include "gameplay/mechanics/auto_bag.h"
#include "gameplay/clans/house.h"
#include "gameplay/skills/skills.h"
#include "engine/db/world_objects.h"
#include "engine/db/world_characters.h"

#include <algorithm>
#include <charconv>
#include <sstream>
#include <span>
#include <unordered_map>

#include "engine/entities/obj_data.h"
#include "utils/utils_string.h"
#include "utils/native_text.h"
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
void ViewIds::observe(const CharData *viewer, int room) {
	const bool valid = room >= 0 && static_cast<size_t>(room) < world.size() && world[room];
	const int zone = valid ? world[room]->zone_rn : -1;
	if (viewer_ != viewer || zone_ != zone || !valid) {
		reset();
	} else if (room_ != room) {
		leave_room();
	}
	viewer_ = viewer;
	room_ = room;
	zone_ = zone;
}

// Убираем номера погибших мобов при обновлении комнаты, чтобы не обходить всех игроков при каждой смерти.
// По старому номеру уже нельзя выбрать моба, даже если очистка ещё не прошла.
void ViewIds::prune_mobs() {
	if (mobs_.empty() || ++prune_tick_ < 15) {
		return;
	}
	prune_tick_ = 0;
	std::erase_if(mobs_, [](const auto &pair) {
		const auto mob = pair.second.owner.lock();
		return !mob || mob->purged() || mob->get_uid() != pair.first;
	});
}

std::string ViewIds::token(const void *key, const std::shared_ptr<const void> &owner, Scope scope,
						   std::uint64_t remembered) {
	auto &entry = entries_[key];
	if (entry.id.empty() || (entry.tracked && (entry.owner.expired() || entry.owner.lock() != owner)) || (!entry.tracked && owner)) {
		entry.owner = owner;
		entry.tracked = static_cast<bool>(owner);
		entry.id = std::to_string(remembered ? remembered : next_++);
	}
	entry.scope = scope;
	entry.seen = true;
	return entry.id;
}

std::string ViewIds::character(CharData *ch) {
	if (ch == viewer_) {
		return "0";
	}
	const auto owner = character_list.get_character_by_address(ch);
	if (!owner || !ch->IsNpc() || GET_RACE(ch) == ENpcRace::kConstruct
		|| ch->purged() || ch->get_uid() <= 0 || zone_ < 0) {
		return token(ch, owner, Scope::kRoom);
	}
	auto &saved = mobs_[ch->get_uid()];
	if (saved.owner.lock() != owner) {
		saved = {owner, next_++};
	}
	return token(ch, owner, Scope::kRoom, saved.id);
}

std::string ViewIds::object(ObjData *obj, Scope scope) {
	const auto owner = world_objects.get_by_raw_ptr(obj);
	const auto id = token(obj, owner, scope);
	entries_.at(obj).item = owner;
	return id;
}

void ViewIds::finish(Scope scope) {
	std::erase_if(entries_, [this, scope](const auto &pair) {
		const auto &entry = pair.second;
		if (entry.scope != scope || entry.seen) {
			return false;
		}
		// При переносе вещь может исчезнуть из одного списка раньше, чем появится в другом.
		// Сохраняем номер, но выбрать вещь можно лишь тогда, когда игрок снова её увидит.
		auto item = entry.item.lock();
		if (!item || item->get_extracted_list()) {
			return true;
		}
		auto *root = item.get();
		while (root->get_in_obj()) {
			root = root->get_in_obj();
		}
		return root->get_carried_by() != viewer_ && root->get_worn_by() != viewer_
			&& (room_ == kNowhere || root->get_in_room() != room_);
	});
}

namespace {
constexpr const char *kRoomDirections[EDirection::kMaxDirNum] = {"n", "e", "s", "w", "u", "d"};

bool CanReportRoom(const CharData *viewer) {
	if (!viewer) {
		return false;
	}
	const auto room = viewer->in_room;
	return room != kNowhere && room >= 0 && room < static_cast<RoomRnum>(world.size()) && world[room]
		&& !viewer->IsFlagged(EPrf::kBlindMode) && !AFF_FLAGGED(viewer, EAffect::kBlind)
		&& !viewer->IsFlagged(EPlrFlag::kScriptWriter) && !ROOM_FLAGGED(room, ERoomFlag::kNoMapper)
		&& (!is_dark(room) || sight::CanSeeInDark(viewer));
}

// В копии зоны показываем номер комнаты оригинала, как на карте.
RoomVnum MapRoomNumber(RoomRnum room) {
	// После обновления мира прежняя комната или выход могут уже не существовать.
	if (!ValidRnum(room) || !world[room]) {
		return kNowhere;
	}
	const auto *location = world[room];
	const auto zone = static_cast<size_t>(location->zone_rn);
	if (zone < zone_table.size() && zone_table[zone].copy_from_zone > 0) {
		return zone_table[zone].copy_from_zone * 100 + location->vnum % 100;
	}
	return location->vnum;
}

std::string VisibleRoomId(const CharData *viewer) {
	if (!CanReportRoom(viewer) || viewer->GetPosition() <= EPosition::kSleep) {
		return {};
	}
	const auto number = MapRoomNumber(viewer->in_room);
	return number == kNowhere ? "" : std::to_string(number);
}
}  // namespace

void RoomReporter::get(Variable::shared_ptr &response) {
	if (!CanReportRoom(descriptor()->character.get())) {
		return;
	}
	const auto rnum = descriptor()->character->in_room;
	const auto vnum = MapRoomNumber(rnum);
	const auto from_rnum = descriptor()->character->get_from_room();
	// Сравниваем рнум с рнумом. Раньше тут стоял рнум прежней комнаты против внума новой, а они
	// не равны ни в одной зоне: смещение «внум минус рнум» внутри блока зон постоянно, но
	// нулевым не бывает (по миру их 813, от 100 до 289577). Значит случай, для которого ветка и
	// написана -- «комната та же, карту заново не слать», -- не срабатывал никогда, и карта
	// уходила клиенту каждый такт. Сработать могло только по совпадению, когда рнум прежней
	// комнаты случайно равен внуму новой: тогда наоборот, обновление карты терялось.
	if (from_rnum == rnum || vnum == kNowhere || static_cast<size_t>(world[rnum]->zone_rn) >= zone_table.size()) {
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
			const auto to_vnum = MapRoomNumber(to_rnum);
			if (to_vnum == kNowhere) {
				continue;
			}
			if (to_rnum == from_rnum) {
				from_direction = kRoomDirections[i];
			}
			exits->add(std::make_shared<Variable>(kRoomDirections[i],
					std::make_shared<StringValue>(std::to_string(to_vnum))));
		}
	}

	/* convert string date into client's encoding */
	// output might be more than input up to 4 times (in case of utf-8) plus NULL terminator.
	std::shared_ptr<char> room_name(new char[1 + 4 * strlen(world[rnum]->name)], std::default_delete<char[]>());
	descriptor()->string_to_client_encoding(world[rnum]->name, room_name.get());

	// output might be more than input up to 4 times (in case of utf-8) plus NULL terminator.
	std::shared_ptr<char>
		zone_name(new char[1 + 4 * zone_table[world[rnum]->zone_rn].name.size()], std::default_delete<char[]>());
	descriptor()->string_to_client_encoding(zone_table[world[rnum]->zone_rn].name.c_str(), zone_name.get());

	room_descriptor->add(std::make_shared<Variable>("VNUM", std::make_shared<StringValue>(std::to_string(vnum))));
	room_descriptor->add(std::make_shared<Variable>("NAME", std::make_shared<StringValue>(room_name.get())));
	room_descriptor->add(std::make_shared<Variable>("AREA", std::make_shared<StringValue>(zone_name.get())));
	room_descriptor->add(std::make_shared<Variable>("ZONE", std::make_shared<StringValue>(std::to_string(vnum / 100))));


	const auto from_vnum = MapRoomNumber(from_rnum);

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

}  // namespace

std::string ViewText(const DescriptorData* descriptor, std::string text)
{
	text = utils::RemoveColors(std::move(text));
	while (!text.empty() && (text.back() == '\r' || text.back() == '\n')) {
		text.pop_back();
	}
	// Убираем из текста служебные символы MSDP, чтобы клиент не принял их за новые поля.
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

namespace {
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

// В комнате показываем здоровье с тем же шагом в 10%, что и в бою.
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

const char *ViewActivity(CharData *ch) {
	switch (sight::VisibleActivity(ch).kind) {
		case sight::Activity::kRiding: return "RIDING";
		case sight::Activity::kFlyingMount: return "FLYING_MOUNT";
		case sight::Activity::kTethered: return "TETHERED";
		case sight::Activity::kFlying: return "FLYING";
		case sight::Activity::kSwimming: return "SWIMMING";
		case sight::Activity::kFighting: return "FIGHTING";
		default: return "";
	}
}

bool VisibleRoomCharacter(CharData *viewer, CharData *ch) {
	return ch == viewer || (ch->in_room == viewer->in_room && HERE(ch) && sight::CanSee(viewer, ch)
		&& !(mount::IsHorse(ch) && mount::IsOnHorse(ch->get_master())));
}

bool CanViewRoom(CharData* viewer)
{
	return viewer->GetPosition() > EPosition::kSleep && CanReportRoom(viewer);
}

std::string RoomCharacterId(const DescriptorData* descriptor, const CharData* candidate)
{
	auto* viewer = descriptor->character.get();
	if (!candidate || !CanViewRoom(viewer))
	{
		return {};
	}
	// Цель могла покинуть комнату до смены противника. Сначала ищем ее среди присутствующих.
	const auto& people = world[viewer->in_room]->people;
	const auto it = std::find(people.begin(), people.end(), candidate);
	if (it == people.end() || !VisibleRoomCharacter(viewer, *it) || GET_RACE(*it) == ENpcRace::kConstruct)
	{
		return {};
	}
	auto& ids = descriptor->msdp_view_ids;
	ids.observe(viewer, viewer->in_room);
	return ids.character(*it);
}

bool VisibleGroupMember(CharData *viewer, CharData *ch) {
	return !viewer->IsNpc() && AFF_FLAGGED(viewer, EAffect::kGroup)
		&& AFF_FLAGGED(ch, EAffect::kGroup) && group::same_group(viewer, ch);
}

// Событие отправляем один раз. Повторный запрос его не воспроизводит.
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

// Берём последнее подходящее слово из видимого названия, например «нож» из «стальной нож».
// В полном списке имён могут быть служебные слова.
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

// Оставляем одно слово, чтобы за ним можно было указать направление.
// Для «старой двери» подойдёт команда «отпереть дверь запад».
std::string DoorKeyword(const ExitData &exit) {
	if (!exit.keyword || !exit.vkeyword) {
		return "дверь";
	}
	for (const auto *aliases : {exit.keyword, exit.vkeyword}) {
		std::istringstream words(utils::RemoveColors(aliases));
		std::string word, result;
		while (words >> word) {
			const char *p = word.c_str();
			while (*p && (native_text::is_alnum_char(p) || *p == '-')) {
				p += native_text::char_bytes(p);
			}
			if (!*p && !is_number(word) && isname(word, aliases)) {
				result = word;
			}
		}
		if (!result.empty()) {
			return result;
		}
	}
	return {};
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
	const auto flags = obj->GetValue(ObjVal::EValueKey::kContainerFlags);
	const bool locked = IS_SET(flags, EContainerFlag::kLockedUp);
	return LockState(locked || IS_SET(flags, EContainerFlag::kShutted), locked);
}

void ObjectFields(const DescriptorData *d, ObjData *obj, const ViewTable &item) {
	ViewField(item, "NAME", ViewText(d, obj->get_short_description()));
	ViewField(item, "TYPE", ViewObjectKind(obj));
	ViewField(item, "KEYWORD", ViewKeyword(d, obj->get_short_description(), obj->get_aliases()));
	ViewField(item, "CONTAINER_STATE", ContainerState(obj));
}

// В названии вещи ищем слова, которые игрок может использовать в командах.
// Служебные имена из прототипа ему не показываем.
void InventoryFields(const DescriptorData *d, ObjData *obj, const ViewTable &row) {
	ViewField(row, "WEIGHT", std::to_string(obj->get_weight()));
	ViewField(row, "WEIGHT_UNIT", "GAME_UNIT");
	auto aliases = std::make_shared<ArrayValue>();
	std::istringstream words(utils::RemoveColors(obj->get_short_description()));
	std::string word;
	while (words >> word) {
		if (word.find_first_of(".;!|&\r\n") == std::string::npos
			&& !is_number(word) && isname(word, obj->get_aliases())) {
			aliases->add(std::make_shared<StringValue>(ViewText(d, word)));
		}
	}
	if (AUTH_CUSTOM_LABEL(obj, d->character.get())) {
		aliases->add(std::make_shared<StringValue>(ViewText(d, obj->get_custom_label()->text_label)));
	}
	row->add(std::make_shared<Variable>("ALIASES", aliases));
}

bool CanGroup(ObjData *first, ObjData *obj, ViewIds::Scope scope) {
	return obj->get_type() != EObjType::kContainer && first->get_type() == obj->get_type()
		&& !sight::quest_item(obj) && !sight::quest_item(first)
		&& (scope != ViewIds::Scope::kInventory
			|| (first->get_weight() == obj->get_weight() && first->get_aliases() == obj->get_aliases()))
		&& IsObjsStackable(obj, first);
}

// Сначала считаем вещи в стопке, потому что размер сообщения запоминается при его создании.
// Сумки, трупы и квестовые предметы показываем по отдельности.
class ViewObjects {
 public:
	ViewObjects(const DescriptorData *d, ViewIds::Scope scope) : descriptor_(d), scope_(scope) {}

	void add(ObjData *obj) {
		auto *viewer = descriptor_->character.get();
		const auto appearance = scope_ == ViewIds::Scope::kRoom
			? obj->get_description() + char_get_custom_label(obj, viewer) + sight::ObjectAppearance(obj, viewer)
			: char_get_custom_label(obj, viewer);
		if (first_ && (appearance != appearance_ || !CanGroup(first_, obj, scope_))) {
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
		if (scope_ == ViewIds::Scope::kInventory) {
			InventoryFields(descriptor_, first_, item);
		}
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

std::shared_ptr<Notification> ContainerPacket(CharData *viewer, ObjData *container, const std::string &id,
											 const char *status, const std::shared_ptr<ArrayValue> &items,
											 const std::string &detail, const std::string &parent = {}) {
	auto view = std::make_shared<TableValue>();
	ViewField(view, "STATUS", status);
	ViewField(view, "ID", id);
	ViewField(view, "PARENT_ID", parent);
	if (container) {
		ObjectFields(viewer->desc, container, view);
	} else {
		for (const auto *key : {"NAME", "TYPE", "KEYWORD", "CONTAINER_STATE"}) {
			ViewField(view, key, "");
		}
	}
	ViewField(view, "LABEL", container ? ViewText(viewer->desc, char_get_custom_label(container, viewer)) : "");
	ViewField(view, "DETAIL", ViewText(viewer->desc, detail));
	view->add(std::make_shared<Variable>("ITEMS", items));
	return std::make_shared<Notification>(constants::CONTAINER_VIEW, view);
}

void SendContainer(CharData *viewer, ObjData *container, const char *status,
				   const std::shared_ptr<ArrayValue> &items, const std::string &detail) {
	auto &ids = viewer->desc->msdp_view_ids;
	std::string id;
	if (container) {
		const bool on_floor = container->get_in_room() == viewer->in_room && viewer->desc->msdp_subscribed(constants::ROOM_VIEW);
		const bool carried = (container->get_carried_by() == viewer || container->get_worn_by() == viewer)
			&& viewer->desc->msdp_subscribed(constants::INVENTORY_VIEW);
		const auto scope = on_floor ? ViewIds::Scope::kRoom
			: carried ? ViewIds::Scope::kInventory : ViewIds::Scope::kInspection;
		id = ids.object(container, scope);
	}
	ids.finish(ViewIds::Scope::kInspection);
	ReportSender(viewer->desc).send(ContainerPacket(viewer, container, id, status, items, detail));
}
}  // namespace

void DeliverBook(DescriptorData* d, const std::string& name, const std::shared_ptr<TableValue>& table)
{
	// Книга уже сверена со снимком, вторую копию пакета хранить незачем.
	ReportSender(d).send(std::make_shared<Notification>(name, table));
}

bool ViewTargetsEnabled(const CharData *viewer) {
	return viewer && viewer->desc && viewer->desc->msdp_view_ids.has_issued_ids()
		&& viewer->desc->character.get() == viewer && viewer->desc->state == EConState::kPlaying;
}

namespace {
bool CurrentViewTarget(CharData *viewer, const void *candidate, std::string_view arg) {
	return ViewTargetsEnabled(viewer) && viewer->in_room != kNowhere
		&& viewer->desc->msdp_view_ids.matches(viewer, viewer->in_room, candidate, arg);
}

}  // namespace

bool CanAddressCharacter(CharData* viewer, CharData* candidate)
{
	return !candidate->purged() && viewer->GetPosition() > EPosition::kSleep && CanReportRoom(viewer)
		&& GET_RACE(candidate) != ENpcRace::kConstruct && VisibleRoomCharacter(viewer, candidate);
}

bool MatchesViewTarget(CharData *viewer, CharData *candidate, std::string_view arg) {
	return candidate && CurrentViewTarget(viewer, candidate, arg) && CanAddressCharacter(viewer, candidate);
}

namespace {
// Личные сообщения и ответы торговцев могут содержать уже раскрытые цвета ANSI.
std::string EventText(const DescriptorData* descriptor, const char* text)
{
	const auto length = std::strlen(text);
	const auto* end = text + length;
	std::string plain;
	plain.reserve(length);
	while (text != end)
	{
		if (*text == '\033')
		{
			text += utils::AnsiEscapeLength(text, end);
		}
		else
		{
			plain += *text++;
		}
	}
	return ViewText(descriptor, std::move(plain));
}

// Номер из снимка действителен только пока игрок видит и комнату, и источник сообщения.
std::string_view EventSourceId(CharData* viewer, CharData* source, bool room_visible)
{
	if (source == viewer)
	{
		return "0";
	}
	if (!source || !room_visible || source->in_room != viewer->in_room)
	{
		return {};
	}
	const bool targets_enabled = ViewTargetsEnabled(viewer);
	if (!targets_enabled)
	{
		return {};
	}
	const auto id = viewer->desc->msdp_view_ids.current_id(viewer, viewer->in_room, source);
	if (id.empty())
	{
		return {};
	}
	// После осмотра персонаж мог стать невидимым.
	const bool still_visible = CanAddressCharacter(viewer, source);
	return still_visible ? id : std::string_view{};
}

struct EventChannel {
	const char *category;
	const std::string *specialized;
};

EventChannel ChannelFor(Category category) {
	switch (category) {
		case Category::kRoom: return {"ROOM", nullptr};
		case Category::kSpeech: return {"SPEECH", nullptr};
		case Category::kTell: return {"TELL", nullptr};
		case Category::kCombat: return {"COMBAT", &constants::COMBAT_EVENT};
		case Category::kPayment: return {"PAYMENT", &constants::PAYMENT_EVENT};
		case Category::kReward: return {"REWARD", &constants::REWARD_EVENT};
		default: return {nullptr, nullptr};
	}
}
}  // namespace

void SendGame(const CharData *recipient, Category category, const char *text, CharData *source) {
	if (!recipient || !recipient->desc || !text || !*text) {
		return;
	}
	auto *d = recipient->desc;
	const auto channel = ChannelFor(category);
	if (!channel.category || !d->msdp_enabled() || d->character.get() != recipient) {
		SendMsgToChar(text, recipient);
		return;
	}
	const bool general = d->msdp_subscribed(constants::GAME_EVENT);
	const bool specialized = channel.specialized && d->msdp_subscribed(*channel.specialized);
	if (!general && !specialized) {
		SendMsgToChar(text, recipient);
		return;
	}

	auto *viewer = d->character.get();
	const auto room_id = category == Category::kTell && (!source || source->in_room != viewer->in_room)
		? std::string{} : VisibleRoomId(viewer);
	const std::string source_id(EventSourceId(viewer, source, !room_id.empty()));

	iosystem::PrepareGameEvent(d, text);
	// Обе подписки получают один номер сообщения. Нумеруем только доставки этому игроку.
	const auto event_id = std::to_string(++d->msdp_event_id);
	const auto body = EventText(d, text);
	auto deliver = [&](const std::string &name) {
		auto fields = std::make_shared<TableValue>();
		ViewField(fields, "EVENT_ID", event_id);
		ViewField(fields, "SEQ", std::to_string(++d->msdp_event_seq));
		ViewField(fields, "CATEGORY", channel.category);
		ViewField(fields, "TEXT", body);
		if (!room_id.empty()) {
			ViewField(fields, "ROOM_ID", room_id);
		}
		if (!source_id.empty()) {
			ViewField(fields, "SOURCE_ID", source_id);
		}
		// Отправитель ставит пакет в очередь соединения без сравнения с предыдущим.
		ReportSender(d).send(std::make_shared<Notification>(name, fields));
	};
	if (general) {
		deliver(constants::GAME_EVENT);
	}
	if (specialized) {
		deliver(*channel.specialized);
	}
}

void SendCombatResult(CharData* viewer, const combat_log::Result& result)
{
	auto* d = viewer->desc;
	const bool subscribed = d->msdp_subscribed(constants::COMBAT_EVENT);
	if (!subscribed)
	{
		return;
	}
	ReportSender(d).send(CombatPacket(viewer, result));
}

AbstractReporter::shared_ptr CombatPacket(CharData* viewer, const combat_log::Result& result)
{
	auto* d = viewer->desc;
	const auto event = ++d->msdp_event_id;
	const auto fight = viewer->GetEnemy() ? viewer->GetFightId() : 0;
	std::string action;
	if (viewer == result.source)
	{
		// Номер запроса известен и при исполнении отложенного заклинания в следующем раунде.
		const auto request = CurrentActionId(viewer);
		action = request ? std::to_string(request) : combat_log::Action::Id(viewer, event);
	}
	const auto room = VisibleRoomId(viewer);
	const std::string source(EventSourceId(viewer, result.source, !room.empty()));
	const std::string target(EventSourceId(viewer, result.target, !room.empty()));
	auto fields = std::make_shared<TableValue>();
	ViewField(fields, "EVENT_ID", std::to_string(event));
	ViewField(fields, "SEQ", std::to_string(++d->msdp_event_seq));
	ViewField(fields, "CATEGORY", "COMBAT");
	ViewField(fields, "FIGHT_ID", fight ? std::to_string(fight) : "");
	ViewField(fields, "ACTION_ID", action);
	ViewField(fields, "KIND", result.kind);
	ViewField(fields, "AMOUNT", std::to_string(result.amount));
	ViewField(fields, "ABSORBED", std::to_string(result.absorbed));
	ViewField(fields, "CRIT", result.critical ? "1" : "0");
	if (!source.empty())
	{
		ViewField(fields, "SOURCE_ID", source);
	}
	if (!target.empty())
	{
		ViewField(fields, "TARGET_ID", target);
	}
	return std::make_shared<Notification>(constants::COMBAT_EVENT, fields);
}

Variable::shared_ptr CharacterView(DescriptorData *descriptor, const std::string &id) {
	if (!descriptor || !descriptor->msdp_enabled() || descriptor->state != EConState::kPlaying) {
		return {};
	}
	auto *viewer = descriptor->character.get();
	if (!viewer || viewer->desc != descriptor) {
		return {};
	}

	// Неверные и устаревшие номера тоже расходуют лимит запросов.
	const auto decision = descriptor->msdp_character_view_limit.consume();
	if (decision == CharacterViewLimit::Decision::kDrop) {
		return {};
	}
	auto view = std::make_shared<TableValue>();
	auto reply = [&view](const char *status) {
		ViewField(view, "STATUS", status);
		return std::make_shared<Variable>(constants::CHARACTER_VIEW, view);
	};
	if (decision == CharacterViewLimit::Decision::kNotify) {
		return reply("RATE_LIMITED");
	}
	if (id.empty() || id.size() > 20 || id.front() == '0') {
		return reply("INVALID_ID");
	}
	std::uint64_t number{};
	const auto end = id.data() + id.size();
	const auto parsed = std::from_chars(id.data(), end, number);
	if (parsed.ec != std::errc{} || parsed.ptr != end) {
		return reply("INVALID_ID");
	}
	ViewField(view, "ID", id);
	if (viewer->GetPosition() > EPosition::kSleep && CanReportRoom(viewer)) {
		const auto token = "@" + id;
		for (auto *target : world[viewer->in_room]->people) {
			if (target != viewer && MatchesViewTarget(viewer, target, token)) {
				ViewField(view, "NAME", ViewText(descriptor, target->get_name()));
				ViewField(view, "FULL_DESCRIPTION", ViewText(descriptor, sight::CharacterDescription(target)));
				return reply("OK");
			}
		}
	}
	return reply("UNAVAILABLE");
}

bool MatchesViewTarget(CharData *viewer, ObjData *candidate, std::string_view arg) {
	if (!candidate || !CurrentViewTarget(viewer, candidate, arg)
		|| candidate->get_extracted_list() || !sight::CanSeeObj(viewer, candidate)) {
		return false;
	}
	// После осмотра сумку могли закрыть или отдать, а вещь перенести в другую комнату.
	// Перед действием заново проверяем доступ к вещи.
	auto *root = candidate;
	while (auto *parent = root->get_in_obj()) {
		if (parent->get_extracted_list() || !sight::CanSeeObj(viewer, parent)
			|| parent->get_type() != EObjType::kContainer
			|| IS_SET(parent->GetValue(ObjVal::EValueKey::kContainerFlags), EContainerFlag::kShutted)
			|| IS_SET(parent->GetValue(ObjVal::EValueKey::kContainerFlags), EContainerFlag::kLockedUp)) {
			return false;
		}
		root = parent;
	}
	if (root->get_worn_by() || root->get_carried_by()) {
		return root->get_worn_by() == viewer || root->get_carried_by() == viewer;
	}
	return root->get_in_room() == viewer->in_room && viewer->GetPosition() > EPosition::kSleep
		&& CanReportRoom(viewer);
}

bool MatchesDepotTarget(CharData *viewer, ObjData *candidate, std::string_view arg) {
	return candidate && CurrentViewTarget(viewer, candidate, arg) && !candidate->get_extracted_list();
}

void InventoryViewReporter::get(Variable::shared_ptr &response) {
	auto *viewer = descriptor()->character.get();
	if (!viewer || descriptor()->state != EConState::kPlaying || viewer->in_room == kNowhere) {
		return;
	}
	auto &ids = descriptor()->msdp_view_ids;
	ids.observe(viewer, viewer->in_room);
	ids.begin(ViewIds::Scope::kInventory);
	ViewObjects items(descriptor(), ViewIds::Scope::kInventory);
	for (auto *obj = viewer->carrying; obj; obj = obj->get_next_content()) {
		if (!obj->get_extracted_list() && sight::CanSeeObj(viewer, obj)) {
			items.add(obj);
		}
	}
	auto equipment = std::make_shared<ArrayValue>();
	for (int slot = 0; slot < EEquipPos::kNumEquipPos; ++slot) {
		auto *obj = GET_EQ(viewer, slot);
		auto row = std::make_shared<TableValue>();
		ViewField(row, "SLOT", std::to_string(slot));
		if (!obj || obj->get_extracted_list() || !sight::CanSeeObj(viewer, obj)) {
			equipment->add(row);
			continue;
		}
		ObjectFields(descriptor(), obj, row);
		InventoryFields(descriptor(), obj, row);
		ViewField(row, "ID", ids.object(obj, ViewIds::Scope::kInventory));
		ViewField(row, "LABEL", ViewText(descriptor(), char_get_custom_label(obj, viewer)));
		equipment->add(row);
	}
	auto view = std::make_shared<TableValue>();
	view->add(std::make_shared<Variable>("ITEMS", items.finish()));
	view->add(std::make_shared<Variable>("EQUIPMENT", equipment));
	ids.finish(ViewIds::Scope::kInventory);
	response = std::make_shared<Variable>(constants::INVENTORY_VIEW, view);
}

std::optional<Quote> TradeSnapshot::find(std::string_view argument) const {
	const bool by_id = argument.starts_with('@');
	if (by_id) {
		argument.remove_prefix(1);
	}
	if (argument.empty() || (by_id && argument.front() == '0')) {
		return {};
	}
	std::uint64_t value = 0;
	const auto end = argument.data() + argument.size();
	const auto parsed = std::from_chars(argument.data(), end, value);
	if (parsed.ec != std::errc{} || parsed.ptr != end || (by_id && !value)) {
		return {};
	}
	for (const auto &quote : quotes) {
		if (by_id ? quote.id == value : (quote.primary && static_cast<std::uint64_t>(quote.number) == value)) {
			return quote;
		}
	}
	return {};
}

bool TradeSubscribed(const CharData *buyer) {
	return buyer && buyer->desc && buyer->desc->character.get() == buyer
		&& buyer->desc->msdp_subscribed(constants::TRADE_VIEW);
}

std::optional<Quote> FindQuote(const CharData *buyer, Market market, CharData *keeper, const std::string &currency,
							   std::string_view argument) {
	if (!TradeSubscribed(buyer)) {
		return {};
	}
	const auto &snapshot = buyer->desc->msdp_trade.get(market);
	if ((market == Market::kShop) != (keeper != nullptr) || snapshot.buyer.lock().get() != buyer || snapshot.currency != currency
		|| (keeper && (snapshot.keeper.lock().get() != keeper || keeper->in_room != buyer->in_room))) {
		return {};
	}
	return snapshot.find(argument);
}

TradeList::TradeList(const CharData *buyer, Market market, CharData *keeper, const std::string &currency)
	: buyer_(buyer), market_(market), keeper_(keeper) {
	if (!TradeSubscribed(buyer)) {
		return;
	}
	snapshot_.buyer = buyer->desc->character;
	if (keeper) {
		snapshot_.keeper = character_list.get_character_by_address(keeper);
	}
	snapshot_.currency = currency;
	items_ = std::make_shared<ArrayValue>();
}

void TradeList::add(trade::OfferKey key, int number, const std::string &name, long price,
					int count, const char *kind, bool primary, const std::string &condition) {
	if (!items_) {
		return;
	}
	// Every row in a new list gets a fresh token. Only the issuing descriptor
	// can resolve it. Never expose internal keys, object UIDs or prototype numbers.
	static std::uint64_t next = std::chrono::duration_cast<std::chrono::microseconds>(
		std::chrono::system_clock::now().time_since_epoch()).count();
	const auto id = next++;
	snapshot_.quotes.push_back({key, id, number, price, primary});
	auto row = std::make_shared<TableValue>();
	ViewField(row, "ID", std::to_string(id));
	ViewField(row, "NUMBER", std::to_string(number));
	ViewField(row, "KIND", kind);
	ViewField(row, "PRIMARY", primary ? "1" : "0");
	ViewField(row, "NAME", ViewText(buyer_->desc, name));
	ViewField(row, "PRICE", std::to_string(price));
	ViewField(row, "COUNT", std::to_string(count));
	ViewField(row, "CONDITION", ViewText(buyer_->desc, condition));
	items_->add(row);
}

void TradeList::send() {
	if (!items_ || !TradeSubscribed(buyer_)) {
		return;
	}
	auto *d = buyer_->desc;
	auto view = std::make_shared<TableValue>();
	const auto *type = market_ == Market::kShop ? "SHOP" : (market_ == Market::kAuction ? "AUCTION" : "BAZAAR");
	ViewField(view, "TYPE", type);
	ViewField(view, "KEEPER", keeper_ ? ViewText(d, keeper_->get_name()) : "");
	ViewField(view, "CURRENCY", snapshot_.currency);
	const auto &currency = MUD::Currencies().FindAvailableItem(snapshot_.currency);
	ViewField(view, "CURRENCY_NAME", ViewText(d, currency.GetPluralName(grammar::ECase::kNom)));
	view->add(std::make_shared<Variable>("ITEMS", items_));
	d->msdp_trade.get(market_) = std::move(snapshot_);
	ReportSender(d).send(std::make_shared<Notification>(constants::TRADE_VIEW, view));
}

// Автоматически обновляем только личные сумки. Доступ к сундукам и хранилищам проверяем при осмотре.
static void UpdateBags(DescriptorData *descriptor) {
	auto *viewer = descriptor->character.get();
	auto &ids = descriptor->msdp_view_ids;
	ReportSender sender(descriptor);
	std::unordered_map<std::string, std::string> current;
	ids.begin(ViewIds::Scope::kBags);
	auto visit = [&](auto &self, ObjData *obj, const std::string &parent) -> void {
		if (!obj || obj->get_extracted_list() || !auto_bag::IsBag(obj) || !sight::CanSeeObj(viewer, obj)) {
			return;
		}
		const auto scope = parent.empty() ? ViewIds::Scope::kInventory : ViewIds::Scope::kBags;
		const auto id = ids.object(obj, scope);
		auto [it, added] = current.try_emplace(id);
		if (!added) {
			return;
		}
		auto &last = it->second;
		if (auto old = ids.bags.extract(id)) {
			last = std::move(old.mapped());
		}
		const auto *state = ContainerState(obj);
		const bool open = std::string_view(state) == "OPEN";
		ViewObjects items(descriptor, ViewIds::Scope::kBags);
		if (open) {
			for (auto *child = obj->get_contains(); child; child = child->get_next_content()) {
				if (!child->get_extracted_list() && sight::CanSeeObj(viewer, child)) {
					items.add(child);
				}
			}
		}
		sender.send_if_changed(ContainerPacket(viewer, obj, id, state, items.finish(), "", parent), last);
		if (open) {
			for (auto *child = obj->get_contains(); child; child = child->get_next_content()) {
				self(self, child, id);
			}
		}
	};
	for (auto *obj = viewer->carrying; obj; obj = obj->get_next_content()) {
		visit(visit, obj, "");
	}
	for (int slot = 0; slot < EEquipPos::kNumEquipPos; ++slot) {
		visit(visit, GET_EQ(viewer, slot), "");
	}
	ids.finish(ViewIds::Scope::kBags);
	for (const auto &[id, last] : ids.bags) {
		sender.send(ContainerPacket(viewer, nullptr, id, "MISSING", std::make_shared<ArrayValue>(), ""));
	}
	ids.bags = std::move(current);
}

struct AffectSnapshot
{
	struct Entry
	{
		std::uint64_t id = 0;
		VisibleAffect row;
		bool seen = false;
		bool changed = false;
	};

	using Key = std::weak_ptr<Affect<EApply>>;
	std::map<Key, Entry, std::owner_less<Key>> rows;
	std::weak_ptr<CharData> owner;
	std::uint64_t next_id = 0;
	std::uint64_t revision = 0;
	int encoding = -1;
};

// При продлении движок иногда заменяет аффект. Для игрока это тот же эффект.
void KeepAffectId(CharData* ch, const Affect<EApply>::shared_ptr& previous, const Affect<EApply>::shared_ptr& current)
{
	if (!ch->desc || !ch->desc->msdp_affects)
	{
		return;
	}
	auto& rows = ch->desc->msdp_affects->rows;
	auto entry = rows.extract(previous);
	if (!entry.empty())
	{
		entry.key() = current;
		rows.insert(std::move(entry));
	}
}

static ViewTable AffectFields(DescriptorData* d, const AffectSnapshot::Entry& entry)
{
	const auto& row = entry.row;
	auto effect = std::make_shared<TableValue>();
	ViewField(effect, "EFFECT_ID", std::to_string(entry.id));
	ViewField(effect, "NAME", ViewText(d, row.name));
	ViewField(effect, "STACKS", std::to_string(row.stacks));
	if (!row.source.empty())
	{
		ViewField(effect, "SOURCE", ViewText(d, row.source));
	}
	if (!row.slot.empty())
	{
		ViewField(effect, "SLOT", ViewText(d, row.slot));
	}
	if (!row.stat.empty())
	{
		ViewField(effect, "STAT", row.stat);
		ViewField(effect, "DELTA", std::to_string(row.delta));
	}
	ViewField(effect, "PERMANENT", row.hours < 0 ? "1" : "0");
	if (row.hours >= 0)
	{
		ViewField(effect, "TIME_LEFT", row.hours == 0 ? "<1" : std::to_string(row.hours));
		ViewField(effect, "TIME_UNIT", "MUD_HOUR");
	}
	return effect;
}

void SendAffects(DescriptorData* d, bool requested)
{
	auto* ch = d->character.get();
	if (!d->msdp_enabled() || d->state != EConState::kPlaying || !ch || ch->desc != d
		|| ch->IsNpc() || ch->in_room == kNowhere || ch->purged())
	{
		d->msdp_affects.reset();
		return;
	}
	if (!d->msdp_affects)
	{
		d->msdp_affects = std::make_shared<AffectSnapshot>();
	}
	auto& snapshot = *d->msdp_affects;
	const bool new_owner = snapshot.owner.lock() != d->character;
	if (new_owner)
	{
		snapshot.rows.clear();
		snapshot.owner = d->character;
	}
	const bool full = requested || new_owner || snapshot.encoding != d->keytable;
	snapshot.encoding = d->keytable;
	bool changed = new_owner;
	for (const auto& affect : ch->affected)
	{
		auto& entry = snapshot.rows[affect];
		entry.seen = true;
		auto row = DescribeAffect(ch, affect);
		entry.changed = entry.id == 0 || entry.row != row;
		if (entry.changed)
		{
			if (entry.id == 0)
			{
				entry.id = ++snapshot.next_id;
			}
			entry.row = std::move(row);
			changed = true;
		}
	}

	std::vector<std::uint64_t> removed;
	for (auto it = snapshot.rows.begin(); it != snapshot.rows.end();)
	{
		if (!it->second.seen)
		{
			removed.push_back(it->second.id);
			it = snapshot.rows.erase(it);
			changed = true;
		}
		else
		{
			it->second.seen = false;
			++it;
		}
	}
	if (changed)
	{
		++snapshot.revision;
	}
	else if (!full)
	{
		return;
	}

	auto view = std::make_shared<TableValue>();
	ViewField(view, "REV", std::to_string(snapshot.revision));
	ViewField(view, "FULL", full ? "1" : "0");
	auto effects = std::make_shared<ArrayValue>();
	for (const auto& affect : ch->affected)
	{
		const auto& entry = snapshot.rows.at(affect);
		if (full || entry.changed)
		{
			effects->add(AffectFields(d, entry));
		}
	}
	auto expired = std::make_shared<ArrayValue>();
	if (!full)
	{
		for (const auto id : removed)
		{
			expired->add(std::make_shared<StringValue>(std::to_string(id)));
		}
	}
	view->add(std::make_shared<Variable>("EFFECTS", effects));
	view->add(std::make_shared<Variable>("REMOVED", expired));
	ReportSender(d).send(std::make_shared<Notification>(constants::AFFECTS, view));
}

void UpdateItems(DescriptorData *descriptor) {
	auto *viewer = descriptor->character.get();
	auto &ids = descriptor->msdp_view_ids;
	// Без подписки на инвентарь игрок получает содержимое сумки только при осмотре.
	const bool bags = descriptor->msdp_subscribed(constants::CONTAINER_VIEW);
	std::vector<ViewIds::ItemState> current;
	current.reserve(ids.items.size());
	auto collect = [&](auto &self, ObjData *obj, int slot, std::string parent) -> void {
		const auto scope = parent.empty() ? ViewIds::Scope::kInventory : ViewIds::Scope::kBags;
		ObjData *first = nullptr;
		for (; obj; obj = slot < 0 ? obj->get_next_content() : nullptr) {
			if (obj->get_extracted_list() || !sight::CanSeeObj(viewer, obj)) {
				continue;
			}
			const bool stacked = first && CanGroup(first, obj, scope);
			if (!stacked) {
				first = obj;
			}
			const bool bag = bags && auto_bag::IsBag(obj);
			const auto id = ids.object(obj, scope);
			const std::string_view state = ContainerState(obj);
			current.push_back({id, parent, obj->get_short_description(), obj->get_aliases(),
				obj->get_custom_label() ? char_get_custom_label(obj, viewer) : "",
				ViewObjectKind(obj), state, slot, obj->get_weight(), stacked, bag});
			if (bag && state == "OPEN") {
				self(self, obj->get_contains(), -1, id);
			}
		}
	};
	collect(collect, viewer->carrying, -1, {});
	for (int slot = 0; slot < EEquipPos::kNumEquipPos; ++slot) {
		collect(collect, GET_EQ(viewer, slot), slot, {});
	}
	if (ids.encoding == descriptor->keytable && current == ids.items) {
		return;
	}
	ReportSender(descriptor).send_if_changed(InventoryViewReporter::create(descriptor), ids.inventory);
	if (bags) {
		UpdateBags(descriptor);
	}
	ids.items = std::move(current);
	ids.encoding = descriptor->keytable;
}

void NotifyContainer(CharData *viewer, ObjData *container, Inspection status, const std::string &detail) {
	if (viewer && status == Inspection::kOpen)
	{
		InspectLoot(viewer, container);
	}
	if (!Subscribed(viewer, constants::CONTAINER_VIEW)) {
		return;
	}
	auto &ids = viewer->desc->msdp_view_ids;
	ids.observe(viewer, viewer->in_room);
	ids.begin(ViewIds::Scope::kInspection);
	const bool personal = container && (container->get_carried_by() == viewer || container->get_worn_by() == viewer)
		&& viewer->desc->msdp_subscribed(constants::INVENTORY_VIEW) && auto_bag::IsBag(container);
	ViewObjects items(viewer->desc, personal ? ViewIds::Scope::kBags : ViewIds::Scope::kInspection);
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
	// В хранилище игрок видит свой список вещей, хотя сундук в комнате один для всех.
	auto &ids = viewer->desc->msdp_view_ids;
	ids.observe(viewer, viewer->in_room);
	ids.begin(ViewIds::Scope::kInspection);
	ViewObjects items(viewer->desc, ViewIds::Scope::kInspection);
	for (const auto &obj : contents) {
		items.add(obj.get());
	}
	SendContainer(viewer, container, "OPEN", items.finish(), "");
}

void NotifyRoom(RoomEvent event, CharData *actor, CharData *target) {
	const auto room = actor->in_room;
	if (room == kNowhere || room < 0 || room >= static_cast<RoomRnum>(world.size()) || !world[room]) {
		return;
	}
	const auto &people = world[room]->people;
	if (actor->desc && actor->desc->msdp_view_ids.has_issued_ids()) {
		auto &ids = actor->desc->msdp_view_ids;
		if (event == RoomEvent::kLeave) {
			ids.leave_room();
		} else if (event == RoomEvent::kEnter) {
			// Преследование заканчивается, даже если игрок успел выйти из зоны и вернуться между обновлениями.
			ids.observe(actor, room);
		}
	}
	if (event == RoomEvent::kLeave && actor->desc) {
		ForgetServices(actor->desc, actor);
		actor->desc->msdp_trade.shop = {};
	}
	const bool combat = event == RoomEvent::kCombatStart || event == RoomEvent::kCombatEnd;
	for (auto *viewer : people) {
		if ((!combat && viewer == actor) || !viewer->desc || viewer->desc->character.get() != viewer) {
			continue;
		}
		if (event == RoomEvent::kLeave)
		{
			ForgetServices(viewer->desc, actor);
		}
		auto &ids = viewer->desc->msdp_view_ids;
		if (!Subscribed(viewer, constants::ROOM_EVENT) || viewer->in_room != room
			|| viewer->GetPosition() <= EPosition::kSleep || !CanReportRoom(viewer)) {
			if (event == RoomEvent::kLeave) {
				ids.forget(actor);
			}
			continue;
		}
		ids.observe(viewer, room);
		// После смены противника в бою может остаться ссылка на прежнюю цель.
		// Проверяем, что персонаж ещё находится в комнате.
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

		auto notice = std::make_shared<TableValue>();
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
	// Если игрок перестал видеть комнату, очищаем прежние данные у клиента.
	const bool visible = CanViewRoom(viewer);
	auto view = std::make_shared<TableValue>();
	auto people = std::make_shared<ArrayValue>();
	auto &tokens = descriptor()->msdp_view_ids;
	// В темноте сбрасываем только номера целей в комнате. Номера вещей при себе сохраняем.
	tokens.observe(viewer, room);
	tokens.begin(ViewIds::Scope::kRoom);
	ViewObjects ground(descriptor(), ViewIds::Scope::kRoom);
	auto exits = std::make_shared<TableValue>();
	auto doors = std::make_shared<TableValue>();
	auto door_affects = std::make_shared<TableValue>();
	auto text = [this](const std::string &str) { return ViewText(descriptor(), str); };
	ViewField(view, "VISIBLE", visible ? "1" : "0");
	ViewField(view, "ROOM_ID", VisibleRoomId(viewer));
	ViewField(view, "NAME", visible && world[room]->name ? text(world[room]->name) : "");
	ViewField(view, "DESCRIPTION", visible ? text(sight::RoomDescription(viewer)) : "");
	ViewField(view, "ROOM_AFFECTS", visible ? text(sight::RoomAffectsText(viewer, false)) : "");
	ViewField(view, "ENVIRONMENT", visible ? text(sight::RoomEnvironmentText(viewer)) : "");

	// Показываем цель боя, только если игрок видит её сейчас.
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
			// Конструкты выглядят как предметы. Не раскрываем игроку, что это мобы.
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
				if (closed && EXIT_FLAGGED(exit, EExitFlag::kHasDoor)) {
					ViewField(doors, kRoomDirections[i], text(DoorKeyword(*exit)));
				}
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
		ViewField(person, "TYPE", ch->IsNpc() ? "NPC" : "PLAYER");
		ViewField(person, "LEVEL", std::to_string(GetRealLevel(ch)));
		const auto description = ch->IsNpc() ? (sight::UsesLongDescription(ch) ? ch->player_data.long_descr : ch->get_npc_name())
											 : ch->race_or_title();
		ViewField(person, "DESCRIPTION", text(description));
		ViewField(person, "POSITION", ViewPosition(ch->GetPosition()));
		ViewField(person, "ACTIVITY", ViewActivity(ch));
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
		DescribeServices(viewer, ch, person);
		people->add(person);
	}
	// Добавляем готовые списки, чтобы при создании поля сразу учесть их полный размер.
	view->add(std::make_shared<Variable>("CHARACTERS", people));
	view->add(std::make_shared<Variable>("OBJECTS", objects));
	view->add(std::make_shared<Variable>("EXITS", exits));
	view->add(std::make_shared<Variable>("DOORS", doors));
	view->add(std::make_shared<Variable>("DOOR_AFFECTS", door_affects));
	// Сравниваем только видимые поля до добавления REV. У SEND и подписки одна версия.
	auto &room_state = descriptor()->msdp_room;
	std::string payload(view->required_size(), '\0');
	view->serialize(payload.data(), payload.size());
	if (room_state.payload != payload) {
		room_state.payload = std::move(payload);
		++room_state.revision;
	}
	if (changes_only_ && room_state.delivered == room_state.revision) {
		return;
	}
	ViewField(view, "REV", std::to_string(room_state.revision));
	room_state.delivered = room_state.revision;
	response = std::make_shared<Variable>(constants::ROOM_VIEW, view);
}

void CombatStateReporter::get(Variable::shared_ptr& response)
{
	const auto* viewer = descriptor()->character.get();
	if (!viewer || descriptor()->state != EConState::kPlaying)
	{
		return;
	}
	auto state = std::make_shared<TableValue>();
	const auto id = viewer->GetFightId();
	ViewField(state, "FIGHT_ID", id == 0 ? "" : std::to_string(id));
	ViewField(state, "ACTIVE", viewer->GetEnemy() ? "1" : "0");
	ViewField(state, "TARGET_ID", RoomCharacterId(descriptor(), viewer->GetEnemy()));
	response = std::make_shared<Variable>(constants::COMBAT_STATE, state);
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

static void GroupEffects(const ViewTable& member, const char* field, std::span<const group::EffectMark> marks)
{
	auto codes = std::make_shared<ArrayValue>();
	for (const auto& mark : marks)
	{
		if (mark.active)
		{
			codes->add(std::make_shared<StringValue>(mark.code));
		}
	}
	member->add(std::make_shared<Variable>(field, codes));
}

void GroupReporter::append_char(const std::shared_ptr<ArrayValue> &group,
								const CharData *ch,
								CharData* character,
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

	const auto status = group::GetMemberStatus(character);
	// Сохраняем прежние буквы и их порядок для клиентов, читающих AFFECTS.
	std::string affects;
	for (const auto& mark : status.buffs)
	{
		if (mark.active)
		{
			affects += mark.letter;
		}
	}
	if (status.mounted)
	{
		affects += "В";
	}
	if (status.charm_expiring)
	{
		affects += "Т";
	}
	ViewField(member, "AFFECTS", ViewText(descriptor(), affects));
	const auto leader_value = leader ? "leader" : (character->IsNpc() ? "npc" : "pc");
	member->add(std::make_shared<Variable>("ROLE", std::make_shared<StringValue>(leader_value)));

	char position[kMaxInputLength];
	sprinttype(static_cast<int>(character->GetPosition()), position_types, position);
	descriptor()->string_to_client_encoding(position, buffer);
	member->add(std::make_shared<Variable>("POSITION", std::make_shared<StringValue>(buffer)));

	// Старые клиенты читают первые восемь полей по порядку. Расширения идут после POSITION.
	const auto member_id = RoomCharacterId(descriptor(), character);
	const bool shows_target = !member_id.empty() && (character == ch || character->GetPosition() == EPosition::kFight);
	ViewField(member, "MEMBER_ID", member_id);
	ViewField(member, "TARGET_ID", shows_target ? RoomCharacterId(descriptor(), character->GetEnemy()) : "");

	const auto fight = ch->GetFightId();
	const bool visible = character == ch || !member_id.empty();
	const auto totals = visible ? combat_log::MemberTotals(ch, character) : combat_log::Totals{};
	ViewField(member, "FIGHT_ID", fight ? std::to_string(fight) : "");
	ViewField(member, "DAMAGE_DONE", std::to_string(totals.damage));
	ViewField(member, "HEAL_DONE", std::to_string(totals.healing));

	GroupEffects(member, "BUFFS", status.buffs);
	GroupEffects(member, "DEBUFFS", status.debuffs);
	ViewField(member, "MOUNTED", status.mounted ? "1" : "0");
	if (character->IsNpc())
	{
		ViewField(member, "CHARM_EXPIRING", status.charm_expiring ? "1" : "0");
	}
	else
	{
		ViewField(member, "SKIRMISHER", status.skirmisher ? "1" : "0");
	}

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

void GroupReporter::append_members(const std::shared_ptr<ArrayValue>& members, CharData* viewer)
{
	auto* master = viewer->has_master() ? viewer->get_master() : viewer;
	// За лидером могут по-прежнему следовать, когда он уже вышел из группы.
	const bool leader_in_group = AFF_FLAGGED(master, EAffect::kGroup);
	if (leader_in_group)
	{
		append_char(members, viewer, master, true);
	}
	// Чужих спутников показываем только тем, кто включил их в вывод команды «группа».
	const bool show_others = viewer->IsFlagged(EPrf::kShowGroup);
	const auto append_companion = [&](CharData* pet)
	{
		if (pet->IsFlagged(EMobFlag::kCompanion))
		{
			append_char(members, viewer, pet, false);
		}
	};
	for (auto* follower : master->followers)
	{
		const bool grouped = AFF_FLAGGED(follower, EAffect::kGroup);
		if (!grouped)
		{
			if (viewer == master || show_others)
			{
				append_companion(follower);
			}
			continue;
		}
		append_char(members, viewer, follower, false);
		if (follower != viewer && !show_others)
		{
			continue;
		}
		for (auto* pet : follower->followers)
		{
			append_companion(pet);
		}
	}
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
	"AFFECTS" : <буквы аффектов>;
	"ROLE" : (leader/pc/npc);
	"POSITION" : <position>;
	"MEMBER_ID" : <номер участника в комнате>;
	"TARGET_ID" : <номер видимой цели>;
	"FIGHT_ID", "DAMAGE_DONE", "HEAL_DONE" : <бой, нанесённый урон и лечение>;
	"BUFFS", "DEBUFFS" : <списки видимых эффектов>;
	"MOUNTED", "SKIRMISHER" (игрок), "CHARM_EXPIRING" (NPC) : (1|0);
	}
	*/
	RoomDarknessScope darkness;
	const auto group_descriptor = std::make_shared<ArrayValue>();
	const auto ch = descriptor()->character.get();
	// issue #3586: не раскрывать группу того, за кем персонаж просто следует.
	// Членство в группе -- это флаг kGroup (ставится и лидеру, и согруппникам,
	// см. group::perform_group), а не follow-отношение. Без этой проверки
	// заследовавшийся не-член получал полное состояние чужой группы. Гейт тот же,
	// что в group::print_list_group ("Но вы же не член группы!"). Не в группе --
	// отдаём пустой GROUP.
	if (ch && AFF_FLAGGED(ch, EAffect::kGroup)) {
		append_members(group_descriptor, ch);
	}

	response = std::make_shared<Variable>(constants::GROUP, group_descriptor);
}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
