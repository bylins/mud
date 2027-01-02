#include "msdp_kills.h"

#include "engine/core/comm.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_player.h"
#include "engine/entities/obj_data.h"
#include "engine/network/descriptor_data.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/mechanics/mob_races.h"
#include "gameplay/mechanics/sight.h"
#include "msdp_books.h"
#include "msdp_constants.h"
#include "msdp_senders.h"

#include <fmt/format.h>

namespace msdp {
namespace kills {
using Table = std::shared_ptr<TableValue>;

void Field(const Table& row, const char* name, const std::string& value)
{
	row->add(std::make_shared<Variable>(name, std::make_shared<StringValue>(value)));
}

// Повторная отправка читает готовый пакет. Номер и суммы не пересчитываются.
class Packet final : public AbstractReporter
{
 public:
	explicit Packet(Variable::shared_ptr value) : value_(std::move(value)) {}
	void get(Variable::shared_ptr& response) override
	{
		response = value_;
	}
 private:
	Variable::shared_ptr value_;
};

std::shared_ptr<Packet> Wrap(const std::string& name, const Value::shared_ptr& data)
{
	return std::make_shared<Packet>(std::make_shared<Variable>(name, data));
}

std::uint64_t Fight(const CharData* viewer)
{
	return viewer->GetEnemy() ? viewer->GetFightId() : 0;
}

Table Event(DescriptorData* d, std::uint64_t fight)
{
	auto result = std::make_shared<TableValue>();
	Field(result, "EVENT_ID", std::to_string(++d->msdp_event_id));
	Field(result, "SEQ", std::to_string(++d->msdp_event_seq));
	std::string fight_id;
	if (fight)
	{
		fight_id = std::to_string(fight);
	}
	Field(result, "FIGHT_ID", fight_id);
	return result;
}

bool Connected(CharData* viewer)
{
	const auto* d = viewer->desc;
	return d && d->state == EConState::kPlaying && d->character.get() == viewer;
}

void Reward(CharData* viewer, std::uint64_t fight, long xp, int currency, long amount)
{
	auto* d = viewer->desc;
	if (d->kills.details)
	{
		if (xp)
		{
			SendMsgToChar(fmt::format("Получено опыта за бой: {}.\r\n", xp), viewer);
		}
		else
		{
			SendMsgToChar(fmt::format("Ваша доля за бой: {} {}.\r\n",
				amount, MUD::Currency(currency).GetNameWithAmount(amount)), viewer);
		}
	}
	const bool subscribed = d->msdp_subscribed(constants::REWARD_EVENT);
	if (!subscribed)
	{
		return;
	}
	const auto event = Event(d, fight);
	Field(event, "CATEGORY", "REWARD");
	Field(event, "XP_GAINED", std::to_string(xp));
	auto money = std::make_shared<ArrayValue>();
	if (amount)
	{
		auto row = std::make_shared<TableValue>();
		Field(row, "CURRENCY", currencies::TextIdByVnum(currency));
		Field(row, "AMOUNT", std::to_string(amount));
		money->add(row);
	}
	event->add(std::make_shared<Variable>("MONEY", money));
	ReportSender(d).send(Wrap(constants::REWARD_EVENT, event));
}

CharData* Owner(CharData* killer)
{
	return killer->IsNpc() ? killer->get_master() : killer;
}

bool Eligible(CharData* viewer, CharData* owner, CharData* victim)
{
	if (!Connected(viewer))
	{
		return false;
	}
	return viewer == owner || viewer->GetEnemy() == victim || victim->GetEnemy() == viewer
		|| group::same_group(viewer, owner);
}

const char* YesNo(bool value)
{
	return value ? "да" : "нет";
}

bool Visible(CharData* viewer, CharData* victim)
{
	return GET_RACE(victim) != ENpcRace::kConstruct && sight::CanSee(viewer, victim);
}
} // namespace kills

void UpdateKillProgress(DescriptorData* d, bool requested)
{
	const auto* player = dynamic_cast<const Player*>(d->character.get());
	if (!player || d->state != EConState::kPlaying)
	{
		return;
	}
	const auto& history = player->KillHistory();
	auto& state = d->kills;
	const auto version = history.Revision();
	if (!requested && state.revision == version)
	{
		return;
	}
	MobMax::mobmax_stats_t stats;
	history.get_stats(stats);
	auto rows = std::make_shared<ArrayValue>();
	for (const auto& [level, count] : stats)
	{
		auto row = std::make_shared<TableValue>();
		kills::Field(row, "MOB_LEVEL", std::to_string(level));
		kills::Field(row, "KILLS", std::to_string(count));
		kills::Field(row, "LIMIT", std::to_string(get_max_kills(level)));
		rows->add(row);
	}
	if (requested)
	{
		state.progress.clear();
	}
	ReportSender(d).send_if_changed(kills::Wrap(constants::KILL_PROGRESS, rows), state.progress);
	state.revision = version;
}

std::shared_ptr<AbstractReporter> KillPacket(CharData* viewer, CharData* victim, bool participated, bool last_hit, bool credited)
{
	auto* d = viewer->desc;
	const auto event = kills::Event(d, kills::Fight(viewer));
	kills::Field(event, "PARTICIPATED", participated ? "1" : "0");
	kills::Field(event, "LAST_HIT", last_hit ? "1" : "0");
	kills::Field(event, "CREDITED", credited ? "1" : "0");
	const bool visible = kills::Visible(viewer, victim);
	if (visible)
	{
		// Одинаковые видимые имена получают один код. Внутренний номер прототипа не раскрываем.
		const auto name = ViewText(d, victim->get_name());
		auto& codes = d->kills.species;
		const auto code = codes.try_emplace(name, codes.size() + 1).first->second;
		kills::Field(event, "SPECIES_ID", std::to_string(code));
		kills::Field(event, "NAME", name);
	}
	return kills::Wrap(constants::KILL_EVENT, event);
}

void NotifyKill(CharData* victim, CharData* killer, const std::set<CharData*>& credited)
{
	auto* owner = kills::Owner(killer);
	for (auto* viewer : world[victim->in_room]->people)
	{
		const bool eligible = kills::Eligible(viewer, owner, victim);
		if (!eligible)
		{
			continue;
		}
		auto* d = viewer->desc;
		const bool last_hit = viewer == killer;
		const bool participated = viewer == owner || viewer->GetEnemy() == victim || victim->GetEnemy() == viewer;
		const bool credit = credited.contains(viewer);
		if (d->kills.details)
		{
			const auto name = kills::Visible(viewer, victim) ? victim->get_name() : "кто-то";
			SendMsgToChar(fmt::format("Победа над противником ({}). Участие: {}, последний удар: {}, зачёт: {}.\r\n",
				name, kills::YesNo(participated), kills::YesNo(last_hit), kills::YesNo(credit)), viewer);
		}
		const bool subscribed = d->msdp_subscribed(constants::KILL_EVENT);
		if (subscribed)
		{
			ReportSender(d).send(KillPacket(viewer, victim, participated, last_hit, credit));
		}
	}
}

void ExperienceReceived(CharData* player, long before)
{
	const auto gained = player->get_exp() - before;
	if (gained > 0 && kills::Connected(player))
	{
		kills::Reward(player, kills::Fight(player), gained, 0, 0);
	}
}

BattleShares BattleParticipants(CharData* victim, CharData* killer)
{
	BattleShares shares;
	if (!killer || !victim->IsNpc() || victim->in_room == kNowhere)
	{
		return shares;
	}
	auto* owner = kills::Owner(killer);
	for (auto* viewer : world[victim->in_room]->people)
	{
		const bool eligible = kills::Eligible(viewer, owner, victim);
		if (eligible)
		{
			shares.push_back({viewer->desc->character, kills::Fight(viewer)});
		}
	}
	return shares;
}

void MarkBattleMoney(ObjData* corpse, const BattleShares& shares)
{
	if (!corpse || shares.empty())
	{
		return;
	}
	for (auto* item = corpse->get_contains(); item; item = item->get_next_content())
	{
		if (item->get_type() == EObjType::kMoney)
		{
			item->battle_shares = std::make_shared<BattleShares>(shares);
		}
	}
}

void BeginPickup(BattleShares& shares, int currency)
{
	for (auto& share : shares)
	{
		if (const auto player = share.player.lock())
		{
			share.before = currencies::GetHand(*player, currency);
		}
	}
}

void EndPickup(const BattleShares& shares, int currency)
{
	for (const auto& share : shares)
	{
		const auto player = share.player.lock();
		if (!player)
		{
			continue;
		}
		const auto amount = currencies::GetHand(*player, currency) - share.before;
		if (amount <= 0)
		{
			continue;
		}
		const bool connected = kills::Connected(player.get());
		if (connected)
		{
			kills::Reward(player.get(), share.fight, 0, currency, amount);
		}
	}
}
} // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
