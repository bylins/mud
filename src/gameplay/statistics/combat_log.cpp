#include "combat_log.h"

#include "engine/core/comm.h"
#include "engine/db/global_objects.h"
#include "engine/db/world_characters.h"
#include "engine/entities/char_data.h"
#include "engine/network/descriptor_data.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/sight.h"

#include <fmt/format.h>
#include <utility>

namespace combat_log {
// Вложенный триггер может выполнить другую команду и даже удалить исполнителя.
// При выходе восстанавливаем только контекст команды, не обращаясь к персонажу.
static thread_local Action* current = nullptr;

Action::Action(CharData* actor) : actor_(actor), previous_(std::exchange(current, this))
{
}

Action::~Action()
{
	current = previous_;
}

std::string Action::Id(const CharData* source, std::uint64_t event)
{
	if (!current || current->actor_ != source)
	{
		return {};
	}
	if (!current->first_)
	{
		current->first_ = event;
	}
	return "S" + std::to_string(current->first_);
}

namespace {
bool VisibleMember(CharData* viewer, CharData* member)
{
	const bool together = group::same_group(viewer, member);
	if (!together || viewer->in_room != member->in_room)
	{
		return false;
	}
	return sight::CanSee(viewer, member);
}

bool Playing(const CharData* viewer)
{
	const auto* d = viewer->desc;
	return d && d->state == EConState::kPlaying && d->character.get() == viewer;
}

void Count(const Result& result, bool heal)
{
	auto* source = result.source;
	const bool grouped = AFF_FLAGGED(source, EAffect::kGroup);
	if (!grouped || !result.amount || source->in_room == kNowhere)
	{
		return;
	}
	const auto owner = character_list.get_character_by_address(source);
	if (!owner)
	{
		return;
	}
	// Бой относится к наблюдателю. Лекарь может сам не держать противника.
	for (auto* viewer : world[source->in_room]->people)
	{
		const bool playing = Playing(viewer);
		if (!playing)
		{
			continue;
		}
		const bool fighting = viewer->GetEnemy() != nullptr;
		if (!fighting)
		{
			continue;
		}
		const bool visible = VisibleMember(viewer, source);
		if (visible)
		{
			auto& totals = viewer->desc->combat_journal.members[owner];
			auto& value = heal ? totals.healing : totals.damage;
			value += result.amount;
		}
	}
}

void Deliver(CharData* viewer, const Result& result, const char* label)
{
	if (!Playing(viewer))
	{
		return;
	}
	auto* d = viewer->desc;
	if (d->combat_journal.show_events)
	{
		const auto* role = viewer == result.source ? "Вы" : "По вам";
		const auto* crit = result.critical ? " (критический удар)" : "";
		SendMsgToChar(fmt::format("{} — {}{} {}, поглощено {}.\r\n",
			role, label, crit, result.amount, result.absorbed), viewer);
	}
	msdp::SendCombatResult(viewer, result);
}

void Record(const Result& result, const char* label, bool heal)
{
	Count(result, heal);
	Deliver(result.source, result, label);
	if (result.target != result.source)
	{
		Deliver(result.target, result, label);
	}
}
} // namespace

void DamageDone(CharData* source, CharData* target, int amount, int absorbed, bool critical)
{
	if (amount > 0)
	{
		Record({source, target, "HIT", amount, absorbed, critical}, "урон", false);
	}
	else if (absorbed > 0)
	{
		Record({source, target, "ABSORB", 0, absorbed, false}, "полное поглощение", false);
	}
	else
	{
		Record({source, target, "MISS", 0, 0, false}, "промах", false);
	}
}

void HealDone(CharData* source, CharData* target, int amount)
{
	Record({source, target, "HEAL", amount, 0, false}, "лечение", true);
}

Totals MemberTotals(const CharData* viewer, const CharData* member)
{
	const auto& members = viewer->desc->combat_journal.members;
	const auto it = members.find(character_list.get_character_by_address(member));
	return it == members.end() ? Totals{} : it->second;
}

void PrintFight(CharData* viewer)
{
	const bool grouped = AFF_FLAGGED(viewer, EAffect::kGroup);
	if (!grouped)
	{
		SendMsgToChar("Вы не состоите в группе.\r\n", viewer);
		return;
	}
	const auto fight = viewer->GetFightId();
	if (!fight)
	{
		SendMsgToChar("Вы ещё не вступали в бой.\r\n", viewer);
		return;
	}
	SendMsgToChar(fmt::format("Бой №{}. Урон и лечение группы.\r\n", fight), viewer);
	for (const auto& [owner, totals] : viewer->desc->combat_journal.members)
	{
		const auto member = owner.lock();
		if (!member)
		{
			continue;
		}
		const bool visible = VisibleMember(viewer, member.get());
		if (visible)
		{
			SendMsgToChar(fmt::format("{} — урон {}, лечение {}.\r\n",
				GET_NAME(member.get()), totals.damage, totals.healing), viewer);
		}
	}
}
} // namespace combat_log

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
