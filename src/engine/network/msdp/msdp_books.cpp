#include "engine/network/msdp/msdp_books.h"

#include "administration/privilege.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/network/msdp/msdp_parser.h"
#include "engine/ui/cmd/do_memorize.h"
#include "engine/ui/cmd/do_skills.h"
#include "engine/ui/cmd/do_spells.h"
#include "gameplay/abilities/timed_abilities.h"
#include "gameplay/classes/classes_spell_slots.h"
#include "gameplay/core/game_limits.h"
#include "gameplay/core/remort.h"
#include "gameplay/magic/spells_info.h"
#include "gameplay/skills/skills.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <string_view>
#include <vector>

namespace msdp {
namespace books {
using Clock = std::chrono::steady_clock;
using Key = std::pair<std::string_view, int>;
using Table = std::shared_ptr<TableValue>;

struct Entry
{
	std::string name;
	int rank = 0;
	int circle = 0;
	int casts = -1;
	int charges = -1;
	std::string_view reason;

	bool operator==(const Entry&) const = default;
};

struct Snapshot
{
	// Справочники перебираются по ID. Умения и способности храним в порядке KIND, ID.
	std::vector<std::pair<Key, Entry>> rows;
	std::vector<std::pair<ESpell, int>> queue;
	std::vector<int> free_slots;
	bool memory = false;
	bool paused = false;
	int seconds = -1;

	Entry& Add(std::string_view kind, int id, const char* name)
	{
		auto& [key, row] = rows.emplace_back();
		key = {kind, id};
		row.name = name;
		return row;
	}
};

struct BookCache
{
	Snapshot last;
	Clock::time_point sent;
	std::uint64_t revision = 0;
	int encoding = -1;
};

struct Subscription
{
	CharacterViewLimit requests;
	BookCache cache;
};

void ReadFeats(CharData* ch, Snapshot& book, std::time_t now)
{
	const auto& learned = ch->real_abils.Feats;
	const auto& feats = MUD::Class(ch->GetClass()).feats;
	for (std::size_t index = to_underlying(EFeat::kFirst); index < learned.size(); ++index)
	{
		if (!learned[index])
		{
			continue;
		}
		const auto id = static_cast<EFeat>(index);
		if (!feats.IsKnown(id))
		{
			continue;
		}
		const auto& info = MUD::Feat(id);
		if (info.IsInvalid())
		{
			continue;
		}
		auto& row = book.Add("FEAT", to_underlying(id), info.GetCName());
		row.reason = CanUseFeat(ch, id) ? "NONE" : "REQUIREMENTS";
		const auto* timer = info.GetTimer();
		const int left = PreviewFeatTime(ch, id, now);
		if (timer && timer->charges > 1)
		{
			row.charges = timer->ChargesLeft(remort::GetRealRemort(ch), left);
			if (!row.charges)
			{
				row.reason = "NO_CHARGES";
			}
		}
		else if (info.IsTimed() && left > 0)
		{
			row.reason = "COOLDOWN";
		}
	}
}

void ReadSkills(CharData* ch, Snapshot& book)
{
	const auto now = std::time(nullptr);
	ReadFeats(ch, book, now);
	const bool show_hidden = privilege::IsImmortal(ch);
	const bool on_arena = ROOM_FLAGGED(ch->in_room, ERoomFlag::kDominationArena);
	const bool inborn_magic = ch->HaveFeat(EFeat::kInbornMagic);
	const auto append = [&](const SkillInfo& skill)
	{
		const int level = VisibleSkillRank(ch, skill, show_hidden);
		if (level > 0)
		{
			const auto id = skill.GetId();
			auto& row = book.Add("SKILL", to_underlying(id), skill.GetName());
			row.rank = level;
			if (id == ESkill::kWarcry || id == ESkill::kTurnUndead)
			{
				row.charges = PreviewSkillCharges(ch, id, now);
				row.reason = row.charges ? "NONE" : "NO_CHARGES";
			}
		}
	};

	const auto& skills = MUD::Skills();
	// На арене и при врождённой магии доступны и неизученные умения.
	if (on_arena || inborn_magic)
	{
		std::for_each(skills.begin(), skills.end(), append);
		return;
	}
	const auto& learned = ch->GetCharSkills();
	for (const auto& [id, data] : learned)
	{
		if (data.skill_level > 0)
		{
			append(skills[id]);
		}
	}
}

void ReadMemory(CharData* ch, Snapshot& book)
{
	book.memory = true;
	book.queue = MemorizationOrder(ch);
	for (int circle = 1; circle <= kMaxMemoryCircle; ++circle)
	{
		const int slots = classes::CalcCircleSlotsAmount(ch, circle);
		if (slots > 0)
		{
			book.free_slots.resize(circle);
			book.free_slots.back() = slots;
		}
	}
	if (book.queue.empty())
	{
		return;
	}
	const int gain = CalcManaGain(ch);
	book.paused = gain <= 0;
	if (!book.paused)
	{
		const auto seconds = NextMemorizationSeconds(ch, gain);
		book.seconds = seconds >= 6000 ? seconds / 60 * 60 : seconds;
	}
}

// MemQ_slots заодно исправляет очередь и запас героя. При чтении меняем только снимок.
void OccupySlots(CharData* ch, Snapshot& book, ESpell id, int count)
{
	const auto& spell = MUD::Class(ch->GetClass()).spells[id];
	const int circle = spell.GetCircle();
	if (circle > 0 && circle <= static_cast<int>(book.free_slots.size())
		&& CalcMinSpellLvl(ch, id) <= GetRealLevel(ch) && spell.GetMinRemort() <= remort::GetRealRemort(ch))
	{
		auto& left = book.free_slots[circle - 1];
		left = std::max(0, left - count);
	}
}

std::string_view BlockCode(SpellBlock block)
{
	switch (block)
	{
		case SpellBlock::kPosition: return "POSITION";
		case SpellBlock::kSilence: return "SILENCE";
		case SpellBlock::kNoCasts: return "NO_CASTS";
		default: return "NONE";
	}
}

void ReadSpells(CharData* ch, Snapshot& book)
{
	const bool mana_caster = IS_MANA_CASTER(ch);
	if (!mana_caster && ch->GetPosition() >= EPosition::kRest)
	{
		ReadMemory(ch, book);
		for (const auto& [id, count] : book.queue)
		{
			OccupySlots(ch, book, id, count);
		}
	}
	const auto& known = ch->real_abils.SplKnw;
	for (std::size_t index = to_underlying(ESpell::kFirst); index < known.size(); ++index)
	{
		if (!known[index])
		{
			continue;
		}
		const auto id = static_cast<ESpell>(index);
		const bool learned = IS_SET(known[index], ESpellType::kKnow | ESpellType::kTemp);
		if (book.memory && learned && GET_SPELL_MEM(ch, id))
		{
			OccupySlots(ch, book, id, GET_SPELL_MEM(ch, id));
		}
		const auto listing = GetSpellListing(ch, id, false);
		if (listing == SpellListing::kHidden)
		{
			continue;
		}
		auto& row = book.Add("SPELL", to_underlying(id), MUD::Spell(id).GetCName());
		if (!mana_caster)
		{
			const auto& info = MUD::Class(ch->GetClass()).spells[id];
			row.circle = info.GetMinRemort() > remort::GetRealRemort(ch) ? kMaxMemoryCircle : info.GetCircle();
			if (book.memory && learned)
			{
				row.casts = GET_SPELL_MEM(ch, id);
				row.reason = BlockCode(VisibleSpellBlock(ch, id));
			}
		}
	}
}

void Field(const Table& table, const char* key, const std::string& value)
{
	table->add(std::make_shared<Variable>(key, std::make_shared<StringValue>(value)));
}

Table Identity(const Key& key)
{
	auto row = std::make_shared<TableValue>();
	Field(row, "KIND", std::string(key.first));
	Field(row, "ID", std::to_string(key.second));
	if (key.first == "SPELL")
	{
		Field(row, "SPELL_ID", std::to_string(key.second));
	}
	return row;
}

void WriteRows(DescriptorData* d, const Table& table, const Snapshot& book, const Snapshot& last, bool full)
{
	auto entries = std::make_shared<ArrayValue>();
	auto removed = std::make_shared<ArrayValue>();
	// Оба снимка упорядочены по KIND и ID. Сравниваем их за один проход.
	auto old = full ? last.rows.end() : last.rows.begin();
	for (const auto& [key, entry] : book.rows)
	{
		while (old != last.rows.end() && old->first < key)
		{
			removed->add(Identity(old->first));
			++old;
		}
		if (old != last.rows.end() && old->first == key)
		{
			const auto& previous = old->second;
			++old;
			if (previous == entry)
			{
				continue;
			}
		}
		auto row = Identity(key);
		Field(row, "NAME", ViewText(d, entry.name));
		if (entry.rank > 0)
		{
			Field(row, "RANK", std::to_string(entry.rank));
		}
		if (entry.circle > 0)
		{
			Field(row, "CIRCLE", std::to_string(entry.circle));
		}
		if (entry.casts >= 0)
		{
			Field(row, "CASTS_LEFT", std::to_string(entry.casts));
		}
		if (entry.charges >= 0)
		{
			Field(row, "CHARGES_LEFT", std::to_string(entry.charges));
		}
		if (!entry.reason.empty())
		{
			Field(row, "AVAILABLE", entry.reason == "NONE" ? "1" : "0");
			Field(row, "BLOCK_REASON", std::string(entry.reason));
		}
		entries->add(row);
	}
	for (; old != last.rows.end(); ++old)
	{
		removed->add(Identity(old->first));
	}
	table->add(std::make_shared<Variable>("ENTRIES", entries));
	table->add(std::make_shared<Variable>("REMOVED", removed));
}

void WriteQueue(const Table& table, const Snapshot& book)
{
	auto queue = std::make_shared<ArrayValue>();
	for (const auto& [id, count] : book.queue)
	{
		auto row = std::make_shared<TableValue>();
		Field(row, "SPELL_ID", std::to_string(to_underlying(id)));
		Field(row, "COUNT", std::to_string(count));
		queue->add(row);
	}
	table->add(std::make_shared<Variable>("QUEUE", queue));
	Field(table, "PAUSED", book.paused ? "1" : "0");
	if (book.seconds >= 0)
	{
		Field(table, "NEXT_READY_SEC", std::to_string(book.seconds));
	}
}

void WriteSlots(const Table& table, const Snapshot& book)
{
	auto slots = std::make_shared<ArrayValue>();
	int circle = 0;
	for (int free : book.free_slots)
	{
		auto row = std::make_shared<TableValue>();
		Field(row, "CIRCLE", std::to_string(++circle));
		Field(row, "FREE", std::to_string(free));
		slots->add(row);
	}
	table->add(std::make_shared<Variable>("FREE_SLOTS", slots));
}

// Клиент ведёт отсчёт сам. Уточняем время, когда прогноз разошёлся с игрой.
bool QueueChanged(const Snapshot& now, const BookCache& cache, Clock::time_point time)
{
	const auto& last = cache.last;
	if (now.queue != last.queue || now.paused != last.paused || now.memory != last.memory)
	{
		return true;
	}
	const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(time - cache.sent).count();
	const int tolerance = now.seconds >= 6000 ? 60 : 3;
	return now.seconds >= 0 && std::abs(now.seconds - std::max<std::int64_t>(0, last.seconds - elapsed)) > tolerance;
}

void Publish(DescriptorData* d, const std::string& name, Subscription& sub, bool requested, Clock::time_point time)
{
	auto& cache = sub.cache;
	const bool full = requested || cache.encoding != d->keytable;
	// Лимит действует только на полные списки. Изменения отправляем независимо от него.
	if (full)
	{
		const auto decision = sub.requests.consume(time);
		if (decision != CharacterViewLimit::Decision::kAllow)
		{
			return;
		}
	}
	Snapshot book;
	book.rows.reserve(cache.last.rows.size());
	auto* ch = d->character.get();
	if (ch->GetPosition() >= EPosition::kSleep)
	{
		if (name == kSpellbook)
		{
			ReadSpells(ch, book);
		}
		else
		{
			ReadSkills(ch, book);
		}
	}
	const bool queue_changed = QueueChanged(book, cache, time);
	const bool slots_changed = book.free_slots != cache.last.free_slots;
	const bool changed = !cache.revision || queue_changed || slots_changed || book.rows != cache.last.rows;
	if (!full && !changed)
	{
		return;
	}
	auto table = std::make_shared<TableValue>();
	const auto revision = cache.revision + changed;
	Field(table, "REV", std::to_string(revision));
	Field(table, "FULL", full ? "1" : "0");
	WriteRows(d, table, book, cache.last, full);
	if (name == kSpellbook)
	{
		Field(table, "MEMORY", book.memory ? "1" : "0");
		if (book.memory && (full || queue_changed))
		{
			WriteQueue(table, book);
		}
		if (book.memory && (full || slots_changed || !cache.last.memory))
		{
			WriteSlots(table, book);
		}
	}
	DeliverBook(d, name, table);
	if (full || queue_changed)
	{
		cache.sent = time;
	}
	else
	{
		book.seconds = cache.last.seconds;
	}
	cache.last = std::move(book);
	cache.revision = revision;
	cache.encoding = d->msdp_subscribed(name) ? d->keytable : -1;
}
}  // namespace books

struct BookState
{
	std::weak_ptr<CharData> owner;
	books::Subscription spells;
	books::Subscription skills;
};

bool IsBook(const std::string& name) noexcept
{
	return name == kSpellbook || name == kSkills;
}

// Снимки относятся к персонажу, а лимиты запросов действуют до разрыва соединения.
void ResetBooks(DescriptorData* d)
{
	if (d->msdp_books)
	{
		d->msdp_books->owner.reset();
		d->msdp_books->spells.cache = {};
		d->msdp_books->skills.cache = {};
	}
}

static bool PrepareBooks(DescriptorData* d)
{
	const auto& ch = d->character;
	if (!d->msdp_enabled() || d->state != EConState::kPlaying || !ch || ch->IsNpc() || ch->desc != d
		|| ch->in_room <= kNowhere || ch->in_room >= static_cast<RoomRnum>(world.size()) || !world[ch->in_room])
	{
		ResetBooks(d);
		return false;
	}
	if (!d->msdp_books)
	{
		d->msdp_books = std::make_shared<BookState>();
	}
	else if (d->msdp_books->owner.lock() == ch)
	{
		return true;
	}
	else
	{
		ResetBooks(d);
	}
	d->msdp_books->owner = ch;
	return true;
}

void UpdateBooks(DescriptorData* d, books::Clock::time_point now)
{
	const bool spells = d->msdp_subscribed(kSpellbook);
	const bool skills = d->msdp_subscribed(kSkills);
	if (!spells && !skills)
	{
		if (d->state != EConState::kPlaying || !d->character)
		{
			ResetBooks(d);
		}
		return;
	}
	if (PrepareBooks(d))
	{
		if (spells)
		{
			books::Publish(d, kSpellbook, d->msdp_books->spells, false, now);
		}
		if (skills)
		{
			books::Publish(d, kSkills, d->msdp_books->skills, false, now);
		}
	}
}

void UpdateBooksForPulse(DescriptorData* first, int pulse)
{
	const auto group = pulse % kPassesPerSec;
	const auto now = books::Clock::now();
	for (auto* d = first; d; d = d->next)
	{
		if (d->desc_num % kPassesPerSec == group)
		{
			UpdateBooks(d, now);
		}
	}
}

void SendBook(DescriptorData* d, const std::string& name)
{
	if (PrepareBooks(d))
	{
		auto& sub = name == kSpellbook ? d->msdp_books->spells : d->msdp_books->skills;
		books::Publish(d, name, sub, true, books::Clock::now());
	}
}

void ForgetBook(DescriptorData* d, const std::string& name)
{
	if (d->msdp_books)
	{
		auto& sub = name == kSpellbook ? d->msdp_books->spells : d->msdp_books->skills;
		sub.cache.encoding = -1;
	}
}
}  // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
