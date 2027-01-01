#include "engine/network/msdp/msdp_books.h"

#include "administration/privilege.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/network/msdp/msdp_parser.h"
#include "engine/ui/cmd/do_memorize.h"
#include "engine/ui/cmd/do_spells.h"
#include "gameplay/abilities/timed_abilities.h"
#include "gameplay/classes/classes_spell_slots.h"
#include "gameplay/core/game_limits.h"
#include "gameplay/core/remort.h"
#include "gameplay/magic/spells_info.h"
#include "gameplay/mechanics/magic_item.h"
#include "gameplay/skills/skills.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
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

struct Subscription
{
	CharacterViewLimit requests;
	Snapshot last;
	Clock::time_point sent;
	std::uint64_t revision = 0;
	int encoding = -1;
};

void ReadSkills(CharData* ch, Snapshot& book)
{
	for (const auto& feat : MUD::Class(ch->GetClass()).feats)
	{
		const auto id = feat.GetId();
		if (ch->HaveFeat(id) && !MUD::Feat(id).IsInvalid())
		{
			auto& row = book.Add("FEAT", to_underlying(id), MUD::Feat(id).GetCName());
			row.reason = CanUseFeat(ch, id) ? "NONE" : "REQUIREMENTS";
			const auto* timer = MUD::Feat(id).GetTimer();
			if (timer && timer->charges > 1)
			{
				row.charges = FeatChargesLeft(ch, id);
				if (!row.charges)
				{
					row.reason = "NO_CHARGES";
				}
			}
			else if (MUD::Feat(id).IsTimed() && IsTimedByFeat(ch, id) > 0)
			{
				row.reason = "COOLDOWN";
			}
		}
	}
	for (const auto& skill : MUD::Skills())
	{
		if (skill.IsInvalid() || (skill.IsFlagged(ESkillFlag::kHidden) && !privilege::IsImmortal(ch)))
		{
			continue;
		}
		const auto id = skill.GetId();
		const auto level = GetSkill(ch, id);
		if (level > 0)
		{
			auto& row = book.Add("SKILL", to_underlying(id), skill.GetName());
			row.rank = level;
			if (id == ESkill::kWarcry || id == ESkill::kTurnUndead)
			{
				row.charges = SkillChargesLeft(ch, id);
				row.reason = row.charges ? "NONE" : "NO_CHARGES";
			}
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
	if (!IS_MANA_CASTER(ch) && ch->GetPosition() >= EPosition::kRest)
	{
		ReadMemory(ch, book);
		for (const auto& [id, count] : book.queue)
		{
			OccupySlots(ch, book, id, count);
		}
	}
	for (const auto& spell : MUD::Spells())
	{
		const auto id = spell.GetId();
		if (!GET_SPELL_TYPE(ch, id))
		{
			continue;
		}
		const bool learned = IS_SET(GET_SPELL_TYPE(ch, id), ESpellType::kKnow | ESpellType::kTemp);
		if (book.memory && learned && GET_SPELL_MEM(ch, id))
		{
			OccupySlots(ch, book, id, GET_SPELL_MEM(ch, id));
		}
		if (!ListedSpell(ch, id, false) || (IS_MANA_CASTER(ch) && !HasRunesForSpell(ch, id)))
		{
			continue;
		}
		auto& row = book.Add("SPELL", to_underlying(id), spell.GetCName());
		if (!IS_MANA_CASTER(ch))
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

const Entry* FindEntry(const Snapshot& book, const Key& key)
{
	const auto it = std::lower_bound(book.rows.begin(), book.rows.end(), key, [](const auto& row, const Key& target)
	{
		return row.first < target;
	});
	return it != book.rows.end() && it->first == key ? &it->second : nullptr;
}

void WriteRows(DescriptorData* d, const Table& table, const Snapshot& book, const Snapshot& last, bool full)
{
	auto entries = std::make_shared<ArrayValue>();
	auto removed = std::make_shared<ArrayValue>();
	for (const auto& [key, entry] : book.rows)
	{
		const auto* old = full ? nullptr : FindEntry(last, key);
		if (old && *old == entry)
		{
			continue;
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
	if (!full)
	{
		for (const auto& item : last.rows)
		{
			if (!FindEntry(book, item.first))
			{
				removed->add(Identity(item.first));
			}
		}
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
bool QueueChanged(const Snapshot& now, const Subscription& sub, Clock::time_point time)
{
	const auto& last = sub.last;
	if (now.queue != last.queue || now.paused != last.paused || now.memory != last.memory)
	{
		return true;
	}
	const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(time - sub.sent).count();
	const int tolerance = now.seconds >= 6000 ? 60 : 3;
	return now.seconds >= 0 && std::abs(now.seconds - std::max<std::int64_t>(0, last.seconds - elapsed)) > tolerance;
}

void Publish(DescriptorData* d, const std::string& name, Subscription& sub, bool requested)
{
	const auto time = Clock::now();
	const bool full = requested || sub.encoding != d->keytable;
	if (full && sub.requests.consume(time) != CharacterViewLimit::Decision::kAllow)
	{
		return;
	}
	Snapshot book;
	book.rows.reserve(sub.last.rows.size());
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
	const bool queue_changed = QueueChanged(book, sub, time);
	const bool slots_changed = book.free_slots != sub.last.free_slots;
	const bool changed = !sub.revision || queue_changed || slots_changed || book.rows != sub.last.rows;
	if (!full && !changed)
	{
		return;
	}
	auto table = std::make_shared<TableValue>();
	const auto revision = sub.revision + changed;
	Field(table, "REV", std::to_string(revision));
	Field(table, "FULL", full ? "1" : "0");
	WriteRows(d, table, book, sub.last, full);
	if (name == kSpellbook)
	{
		Field(table, "MEMORY", book.memory ? "1" : "0");
		if (book.memory && (full || queue_changed))
		{
			WriteQueue(table, book);
		}
		if (book.memory && (full || slots_changed || !sub.last.memory))
		{
			WriteSlots(table, book);
		}
	}
	DeliverBook(d, name, table);
	if (full || queue_changed)
	{
		sub.sent = time;
	}
	else
	{
		book.seconds = sub.last.seconds;
	}
	sub.last = std::move(book);
	sub.revision = revision;
	sub.encoding = d->msdp_subscribed(name) ? d->keytable : -1;
}
}  // namespace books

struct BookState
{
	std::weak_ptr<CharData> owner;
	books::Subscription spells;
	books::Subscription skills;
};

bool IsBook(const std::string& name)
{
	return name == kSpellbook || name == kSkills;
}

static bool PrepareBooks(DescriptorData* d)
{
	const auto& ch = d->character;
	if (!d->msdp_enabled() || d->state != EConState::kPlaying || !ch || ch->IsNpc() || ch->desc != d
		|| ch->in_room <= kNowhere || ch->in_room >= static_cast<RoomRnum>(world.size()) || !world[ch->in_room])
	{
		d->msdp_books.reset();
		return false;
	}
	if (!d->msdp_books || d->msdp_books->owner.lock() != ch)
	{
		d->msdp_books = std::make_shared<BookState>();
		d->msdp_books->owner = ch;
	}
	return true;
}

void UpdateBooks(DescriptorData* d)
{
	const bool spells = d->msdp_subscribed(kSpellbook);
	const bool skills = d->msdp_subscribed(kSkills);
	if (!spells && !skills)
	{
		if (d->state != EConState::kPlaying || !d->character)
		{
			d->msdp_books.reset();
		}
		return;
	}
	if (PrepareBooks(d))
	{
		if (spells)
		{
			books::Publish(d, kSpellbook, d->msdp_books->spells, false);
		}
		if (skills)
		{
			books::Publish(d, kSkills, d->msdp_books->skills, false);
		}
	}
}

void UpdateBooksForPulse(DescriptorData* first, int pulse)
{
	const auto group = pulse % kPassesPerSec;
	for (auto* d = first; d; d = d->next)
	{
		if (d->desc_num % kPassesPerSec == group)
		{
			UpdateBooks(d);
		}
	}
}

void SendBook(DescriptorData* d, const std::string& name)
{
	if (PrepareBooks(d))
	{
		auto& sub = name == kSpellbook ? d->msdp_books->spells : d->msdp_books->skills;
		books::Publish(d, name, sub, true);
	}
}

void ForgetBook(DescriptorData* d, const std::string& name)
{
	if (d->msdp_books)
	{
		auto& sub = name == kSpellbook ? d->msdp_books->spells : d->msdp_books->skills;
		sub.encoding = -1;
	}
}
}  // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
