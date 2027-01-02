#include "journal.h"

#include "administration/accounts.h"
#include "engine/core/comm.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_player.h"
#include "engine/entities/obj_data.h"
#include "gameplay/core/experience.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/mechanics/auto_bag.h"
#include "gameplay/mechanics/sight.h"
#include "utils/buffered_file_writer.h"
#include "engine/network/msdp/msdp_books.h"
#include "engine/network/msdp/msdp_constants.h"
#include "engine/network/msdp/msdp_senders.h"

#include <algorithm>
#include <fmt/format.h>
#include <sstream>

namespace journal {
namespace {
using Counts = std::map<int, int>;
using Table = std::shared_ptr<msdp::TableValue>;

void Field(const Table& row, const char* name, const std::string& value)
{
	row->add(std::make_shared<msdp::Variable>(name, std::make_shared<msdp::StringValue>(value)));
}

std::string Number(int id)
{
	if (id < 0)
	{
		return fmt::format("D{}", -static_cast<long long>(id));
	}
	return std::to_string(id);
}

void Reward(Player* player, int id, long xp, const std::string& currency, long amount)
{
	auto* d = player->desc;
	if (!d || d->character.get() != player || (xp == 0 && amount == 0))
	{
		return;
	}
	const bool subscribed = d->msdp_subscribed(msdp::constants::REWARD_EVENT);
	if (!subscribed)
	{
		return;
	}
	auto event = std::make_shared<msdp::TableValue>();
	Field(event, "EVENT_ID", std::to_string(++d->msdp_event_id));
	Field(event, "SEQ", std::to_string(++d->msdp_event_seq));
	Field(event, "CATEGORY", "REWARD");
	Field(event, "QUEST_ID", Number(id));
	Field(event, "XP_GAINED", std::to_string(xp));
	auto money = std::make_shared<msdp::ArrayValue>();
	if (amount > 0)
	{
		auto row = std::make_shared<msdp::TableValue>();
		Field(row, "CURRENCY", currency);
		Field(row, "AMOUNT", std::to_string(amount));
		money->add(row);
	}
	event->add(std::make_shared<msdp::Variable>("MONEY", money));
	msdp::DeliverBook(d, msdp::constants::REWARD_EVENT, event);
}

class Snapshot final : public msdp::AbstractReporter
{
public:
	explicit Snapshot(const std::shared_ptr<msdp::ArrayValue>& rows)
		: value_(std::make_shared<msdp::Variable>(kState, rows))
	{
	}

	void get(msdp::Variable::shared_ptr& response) override
	{
		response = value_;
	}

private:
	msdp::Variable::shared_ptr value_;
};

bool Label(std::istringstream& in, std::string& label)
{
	std::getline(in >> std::ws, label);
	return !label.empty() && label.size() <= 240;
}

bool ReadStage(Journal& entries, int id, int stage, std::istringstream& in)
{
	std::string title;
	const bool valid = Label(in, title);
	if (!valid)
	{
		return false;
	}
	auto& entry = entries[id];
	if (entry.completed || entry.stage > stage)
	{
		return false;
	}
	if (entry.stage != stage)
	{
		entry.goals.clear();
		entry.stage = stage;
	}
	entry.title = std::move(title);
	return true;
}

bool ReadGoal(Entry& entry, std::istringstream& in)
{
	int key{};
	Objective goal;
	in >> key >> goal.prototype >> goal.required >> goal.turned >> goal.credited;
	const bool valid = Label(in, goal.name);
	if (!valid || key <= 0 || goal.prototype < 0 || goal.required <= 0
		|| goal.turned < 0 || goal.credited < 0 || goal.credited > goal.required)
	{
		return false;
	}
	// Сценарий передаёт итоговые числа. Повторный разговор не удваивает сдачу.
	entry.goals[key] = std::move(goal);
	return true;
}

bool Finish(Player& player, int id, Entry& entry, std::istringstream& in)
{
	int xp{};
	int currency{};
	int amount{};
	in >> xp >> currency >> amount;
	const bool valid = in && in.eof();
	if (!valid || xp < 0 || currency < 0 || amount < 0)
	{
		return false;
	}
	const auto& info = MUD::Currency(currency);
	if (amount > 0 && !info.IsValid())
	{
		return false;
	}
	for (const auto& [key, goal] : entry.goals)
	{
		if (goal.credited < goal.required)
		{
			return false;
		}
	}
	// Смена уровня может сохранить героя прямо во время выдачи награды.
	entry.completed = true;
	const long before = player.get_exp();
	if (xp > 0)
	{
		experience::EndowExpToChar(&player, xp);
	}
	const auto earned = std::max(0L, player.get_exp() - before);
	long paid = 0;
	if (amount > 0)
	{
		paid = currencies::AddHand(player, currency, amount, true);
	}
	if (amount > 0 && paid == 0 && earned == 0)
	{
		entry.completed = false;
		return false;
	}
	if (earned > 0)
	{
		SendMsgToChar(fmt::format("За задание «{}» вы получили {} опыта.\r\n", entry.title, earned), &player);
	}
	Reward(&player, id, earned, info.GetTextId(), paid);
	return true;
}

void SetDaily(Journal& entries, int id, const std::string& title, bool completed)
{
	// У поручения и задания зоны могут совпасть номера.
	auto& entry = entries[-id];
	entry.stage = 1;
	entry.title = title;
	entry.completed = completed;
	entry.goals.clear();
}

bool Parse(Journal& entries, Player* player, const std::string& command)
{
	const auto bad = command.find_first_of("\r\n~\0", 0, 4);
	if (bad != std::string::npos)
	{
		return false;
	}
	std::istringstream in(command);
	std::string op;
	int id{};
	int stage{};
	in >> op >> id;
	const bool daily = op == "daily";
	if (daily)
	{
		const bool valid = in && in.eof();
		if (!player || !valid || id <= 0)
		{
			return false;
		}
		const auto& quests = MUD::daily_quests();
		const auto quest = quests.find(id);
		const bool known = quest != quests.end();
		const auto account = player->get_account();
		if (!known || !account)
		{
			return false;
		}
		const bool available = account->quest_is_available(id);
		if (!available)
		{
			return false;
		}
		SetDaily(entries, id, quest->second.desk, false);
		return true;
	}
	in >> stage;
	const bool parsed = !in.fail();
	if (!parsed || id == 0 || stage <= 0 || (player && id < 0))
	{
		return false;
	}
	const bool start = op == "stage";
	if (start)
	{
		return ReadStage(entries, id, stage, in);
	}
	const auto found = entries.find(id);
	if (found == entries.end())
	{
		return false;
	}
	auto& entry = found->second;
	if (entry.completed || entry.stage != stage)
	{
		return false;
	}
	const bool objective = op == "goal";
	if (objective)
	{
		return ReadGoal(entry, in);
	}
	if (!player)
	{
		// При загрузке только восстанавливаем отметку. Награду уже выдали.
		entry.completed = op == "done";
		return entry.completed;
	}
	return op == "finish" && Finish(*player, id, entry, in);
}

void CountItem(Player* player, ObjData* item, Counts& counts)
{
	const bool visible = sight::CanSeeObj(player, item);
	if (!visible)
	{
		return;
	}
	const auto found = counts.find(item->get_vnum());
	if (found != counts.end())
	{
		++found->second;
	}
	const bool bag = auto_bag::IsBag(item);
	if (!bag)
	{
		return;
	}
	const auto flags = item->GetValue(ObjVal::EValueKey::kContainerFlags);
	if (IS_SET(flags, EContainerFlag::kShutted) || IS_SET(flags, EContainerFlag::kLockedUp))
	{
		return;
	}
	for (auto* child = item->get_contains(); child; child = child->get_next_content())
	{
		CountItem(player, child, counts);
	}
}
} // namespace

void Save(const Journal& entries, BufferedFileWriter& file)
{
	for (const auto& [id, entry] : entries)
	{
		file.printf("QLog: stage %d %d %s\n", id, entry.stage, entry.title.c_str());
		for (const auto& [key, goal] : entry.goals)
		{
			file.printf("QLog: goal %d %d %d %d %d %d %d %s\n", id, entry.stage, key,
				goal.prototype, goal.required, goal.turned, goal.credited, goal.name.c_str());
		}
		if (entry.completed)
		{
			file.printf("QLog: done %d %d\n", id, entry.stage);
		}
	}
}

void Restore(Journal& entries, const std::string& line)
{
	Parse(entries, nullptr, line);
}

bool Apply(CharData* ch, const std::string& command)
{
	auto* player = dynamic_cast<Player*>(ch);
	if (!player || player->in_room == kNowhere)
	{
		return false;
	}
	return Parse(player->quest_journal, player, command);
}

void DailyPaid(CharData* ch, int id, const std::string& title, long amount)
{
	auto* player = dynamic_cast<Player*>(ch);
	if (!player || id <= 0)
	{
		return;
	}
	SetDaily(player->quest_journal, id, title, true);
	Reward(player, -id, 0, currencies::kCopperGrivnaId, amount);
}

void Collect(Player* player, Counts& counts)
{
	for (const auto& [id, entry] : player->quest_journal)
	{
		if (!entry.completed)
		{
			for (const auto& [key, goal] : entry.goals)
			{
				if (goal.prototype > 0)
				{
					counts.emplace(goal.prototype, 0);
				}
			}
		}
	}
	if (counts.empty())
	{
		return;
	}
	for (auto* item = player->carrying; item; item = item->get_next_content())
	{
		CountItem(player, item, counts);
	}
	for (int slot = 0; slot < EEquipPos::kNumEquipPos; ++slot)
	{
		if (auto* item = GET_EQ(player, slot))
		{
			CountItem(player, item, counts);
		}
	}
}

void Show(CharData* ch)
{
	auto* player = dynamic_cast<Player*>(ch);
	if (!player)
	{
		return;
	}
	const bool empty = player->quest_journal.empty();
	if (empty)
	{
		SendMsgToChar("В вашем журнале пока нет поручений.\r\n", ch);
		return;
	}
	Counts counts;
	Collect(player, counts);
	std::string text;
	for (const auto& [id, entry] : player->quest_journal)
	{
		text += fmt::format("{} (этап {}) — {}.\r\n", entry.title, entry.stage,
			entry.completed ? "выполнено" : "в работе");
		for (const auto& [key, goal] : entry.goals)
		{
			text += fmt::format("  {} — требуется {}", goal.name, goal.required);
			if (!entry.completed && goal.prototype > 0)
			{
				text += fmt::format(", при себе {}", counts.at(goal.prototype));
			}
			text += fmt::format(", сдано {}, зачтено {}.\r\n", goal.turned, goal.credited);
		}
	}
	SendMsgToChar(text, player);
}

void Update(DescriptorData* d, bool requested)
{
	const bool subscribed = d->msdp_subscribed(kState);
	if (!requested && !subscribed)
	{
		return;
	}
	auto* player = dynamic_cast<Player*>(d->character.get());
	if (!player || player->desc != d || d->state != EConState::kPlaying || player->in_room == kNowhere)
	{
		return;
	}
	Counts counts;
	Collect(player, counts);
	auto rows = std::make_shared<msdp::ArrayValue>();
	for (const auto& [id, entry] : player->quest_journal)
	{
		auto row = std::make_shared<msdp::TableValue>();
		Field(row, "QUEST_ID", Number(id));
		Field(row, "TITLE", msdp::ViewText(d, entry.title));
		Field(row, "STATUS", entry.completed ? "COMPLETED" : "ACTIVE");
		Field(row, "STAGE_ID", std::to_string(entry.stage));
		auto goals = std::make_shared<msdp::ArrayValue>();
		for (const auto& [key, goal] : entry.goals)
		{
			auto item = std::make_shared<msdp::TableValue>();
			Field(item, "ID", std::to_string(key));
			Field(item, "NAME", msdp::ViewText(d, goal.name));
			Field(item, "REQUIRED", std::to_string(goal.required));
			if (!entry.completed && goal.prototype > 0)
			{
				Field(item, "COLLECTED", std::to_string(counts.at(goal.prototype)));
			}
			Field(item, "TURNED_IN", std::to_string(goal.turned));
			Field(item, "CREDITED", std::to_string(goal.credited));
			goals->add(item);
		}
		row->add(std::make_shared<msdp::Variable>("OBJECTIVES", goals));
		rows->add(row);
	}
	if (requested)
	{
		d->msdp_last_quests.clear();
	}
	msdp::ReportSender(d).send_if_changed(std::make_shared<Snapshot>(rows), d->msdp_last_quests);
}
} // namespace journal

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
