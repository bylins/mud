#include "msdp_loot.h"

#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/obj_data.h"
#include "engine/entities/room_data.h"
#include "engine/network/descriptor_data.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/inventory.h"
#include "gameplay/mechanics/sight.h"
#include "msdp_books.h"
#include "msdp_constants.h"
#include "msdp_senders.h"

#include <map>
#include <vector>

namespace msdp {
using LootViewer = std::weak_ptr<CharData>;

struct LootFight
{
	std::map<LootViewer, std::string, std::owner_less<>> participants;
};

struct LootSource
{
	std::shared_ptr<const LootFight> fight;
	std::map<LootViewer, std::string, std::owner_less<>> shown;
};

namespace loot {
using Table = std::shared_ptr<TableValue>;

void Field(const Table& row, const char* name, const std::string& value)
{
	row->add(std::make_shared<Variable>(name, std::make_shared<StringValue>(value)));
}

class Packet final : public AbstractReporter
{
 public:
	explicit Packet(const Table& data) : value_(std::make_shared<Variable>(constants::LOOT_EVENT, data)) {}
	void get(Variable::shared_ptr& response) override
	{
		response = value_;
	}

 private:
	Variable::shared_ptr value_;
};

bool Subscribed(CharData* viewer)
{
	auto* d = viewer->desc;
	if (!d || d->character.get() != viewer)
	{
		return false;
	}
	return d->msdp_subscribed(constants::LOOT_EVENT);
}

bool Participated(CharData* viewer, CharData* victim, CharData* owner)
{
	return viewer == owner || viewer->GetEnemy() == victim || victim->GetEnemy() == viewer
		|| group::same_group(viewer, owner);
}

void FillEvent(const Table& row, DescriptorData* d, const std::string& fight, const std::string& kind, ObjData* item)
{
	Field(row, "EVENT_ID", std::to_string(++d->msdp_event_id));
	Field(row, "SEQ", std::to_string(++d->msdp_event_seq));
	Field(row, "FIGHT_ID", fight);
	Field(row, "KIND", kind);
	Field(row, "ITEM_NAME", ViewText(d, item->get_short_description()));
}

std::string Drop(DescriptorData* d, const std::string& fight, ObjData* first, std::size_t count)
{
	const auto row = std::make_shared<TableValue>();
	FillEvent(row, d, fight, "DROP", first);
	const auto id = std::to_string(d->msdp_event_id);
	Field(row, "DROP_ID", id);
	Field(row, "COUNT", std::to_string(count));
	ReportSender(d).send(std::make_shared<Packet>(row));
	return id;
}

bool Mark(CharData* victim, ObjData* item)
{
	const bool purse = system_obj::is_purse(item);
	if (item->get_type() == EObjType::kMoney || purse)
	{
		return false;
	}
	item->loot_source = std::make_shared<LootSource>();
	item->loot_source->fight = victim->loot_fight;
	return true;
}

bool SameStack(ObjData* first, ObjData* item)
{
	if (first->get_type() != item->get_type())
	{
		return false;
	}
	const bool quest = sight::quest_item(first) || sight::quest_item(item);
	if (first->get_type() == EObjType::kContainer || quest)
	{
		return false;
	}
	return IsObjsStackable(first, item);
}

void ShowStack(DescriptorData* d, std::vector<ObjData*>& stack)
{
	if (stack.empty())
	{
		return;
	}
	auto* first = stack.front();
	const auto& fight = first->loot_source->fight->participants.at(d->character);
	const auto id = Drop(d, fight, first, stack.size());
	for (auto* item : stack)
	{
		item->loot_source->shown.emplace(d->character, id);
	}
	stack.clear();
}

bool Unseen(DescriptorData* d, ObjData* item)
{
	const auto& source = item->loot_source;
	return source && source->fight->participants.contains(d->character)
		&& !source->shown.contains(d->character) && sight::CanSeeObj(d->character.get(), item);
}
} // namespace loot

LootBattle::LootBattle(CharData* victim, CharData* killer) : victim_(victim)
{
	if (!killer || !victim->IsNpc() || victim->in_room == kNowhere)
	{
		return;
	}
	auto* owner = killer->IsNpc() ? killer->get_master() : killer;
	for (auto* viewer : world[victim->in_room]->people)
	{
		const bool subscribed = loot::Subscribed(viewer);
		if (!subscribed)
		{
			continue;
		}
		const bool participated = loot::Participated(viewer, victim, owner);
		if (!participated)
		{
			continue;
		}
		if (!victim->loot_fight)
		{
			victim->loot_fight = std::make_shared<LootFight>();
		}
		auto& fight = victim->loot_fight->participants[viewer->desc->character];
		const bool fighting = viewer->GetEnemy() != nullptr;
		if (fighting)
		{
			fight = std::to_string(viewer->GetFightId());
		}
	}
}

LootBattle::~LootBattle()
{
	victim_->loot_fight.reset();
}

void MarkCorpseLoot(CharData* victim, ObjData* corpse)
{
	if (!victim->loot_fight || !corpse)
	{
		return;
	}
	// Вещи, которые потом подложат в труп, не относятся к этому бою.
	for (auto* item = corpse->get_contains(); item; item = item->get_next_content())
	{
		loot::Mark(victim, item);
	}
}

void MarkGroundLoot(CharData* victim, ObjData* item)
{
	if (!victim->loot_fight || item->get_in_room() != victim->in_room)
	{
		return;
	}
	const bool marked = loot::Mark(victim, item);
	if (!marked)
	{
		return;
	}
	for (const auto& [who, fight] : victim->loot_fight->participants)
	{
		const auto viewer = who.lock();
		if (!viewer || viewer->in_room != victim->in_room || viewer->GetPosition() <= EPosition::kSleep)
		{
			continue;
		}
		const bool subscribed = loot::Subscribed(viewer.get());
		const bool visible = sight::CanSeeObj(viewer.get(), item);
		if (subscribed && visible)
		{
			item->loot_source->shown.emplace(who, loot::Drop(viewer->desc, fight, item, 1));
		}
	}
}

void InspectLoot(CharData* viewer, ObjData* container)
{
	const bool subscribed = loot::Subscribed(viewer);
	if (!subscribed || !container)
	{
		return;
	}
	const bool corpse = IS_CORPSE(container);
	if (!corpse)
	{
		return;
	}
	std::vector<ObjData*> stack;
	for (auto* item = container->get_contains(); item; item = item->get_next_content())
	{
		const bool unseen = loot::Unseen(viewer->desc, item);
		if (!unseen)
		{
			continue;
		}
		if (!stack.empty())
		{
			const bool same = loot::SameStack(stack.front(), item);
			if (!same)
			{
				loot::ShowStack(viewer->desc, stack);
			}
		}
		stack.push_back(item);
	}
	loot::ShowStack(viewer->desc, stack);
}

void ReceiveLoot(CharData* viewer, ObjData* item, ObjData* bag, const std::shared_ptr<LootSource>& source)
{
	if (!source)
	{
		return;
	}
	const bool subscribed = loot::Subscribed(viewer);
	if (!subscribed)
	{
		return;
	}
	auto* d = viewer->desc;
	const auto& members = source->fight->participants;
	const auto member = members.find(d->character);
	if (member == members.end())
	{
		return;
	}
	auto& drop = source->shown[d->character];
	// Автоподбор может сработать до осмотра. Тогда показываем только уже взятую вещь.
	if (drop.empty())
	{
		drop = loot::Drop(d, member->second, item, 1);
	}
	auto& ids = d->msdp_view_ids;
	ids.observe(viewer, viewer->in_room);
	const auto row = std::make_shared<TableValue>();
	loot::FillEvent(row, d, member->second, "RECEIVE", item);
	loot::Field(row, "DROP_ID", drop);
	loot::Field(row, "ITEM_ID", ids.object(item, bag ? ViewIds::Scope::kBags : ViewIds::Scope::kInventory));
	loot::Field(row, "RECEIVED_COUNT", "1");
	loot::Field(row, "RECEIVED_BY_ME", "1");
	loot::Field(row, "DESTINATION", bag ? "CONTAINER" : "INVENTORY");
	if (bag)
	{
		loot::Field(row, "CONTAINER_ID", ids.object(bag, ViewIds::Scope::kInventory));
	}
	ReportSender(d).send(std::make_shared<loot::Packet>(row));
}
} // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
