#include "engine/network/msdp/msdp_services.h"
#include "engine/network/msdp/msdp_actions.h"

#include "engine/core/iosystem.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/room_data.h"
#include "engine/network/msdp/msdp_senders.h"
#include "engine/ui/interpreter.h"
#include "gameplay/ai/spec_procs.h"
#include "gameplay/economics/currency_storage.h"
#include "gameplay/magic/spells_info.h"

#include <algorithm>
#include <charconv>
#include <map>
#include <utility>

namespace msdp {
namespace actions {
using Id = std::uint64_t;

struct Request
{
	Id id = 0;
	Id fight = 0;
	std::string command;
	std::string target;
	Id spell = 0;
	std::string item;
	Id offer = 0;
	Id revision = 0;
	bool Service() const { return !item.empty(); }
	bool operator==(const Request&) const = default;
};

bool Number(const std::string& value, Id& number)
{
	if (value.empty() || (value.size() > 1 && value.front() == '0'))
	{
		return false;
	}
	const auto end = value.data() + value.size();
	const auto parsed = std::from_chars(value.data(), end, number);
	return parsed.ec == std::errc{} && parsed.ptr == end;
}

bool Parse(const Variable& variable, Request& request)
{
	const auto table = std::dynamic_pointer_cast<TableValue>(variable.value());
	if (!table)
	{
		return false;
	}
	std::map<std::string, std::string> fields;
	for (const auto& field : table->fields())
	{
		const auto value = std::dynamic_pointer_cast<StringValue>(field->value());
		if (!value || value->value().size() > 20 || !fields.emplace(field->name(), value->value()).second)
		{
			return false;
		}
	}
	if (!Number(fields["ACTION_ID"], request.id) || !request.id)
	{
		return false;
	}
	request.command = fields["COMMAND"];
	if (request.command == "REPAIR_QUOTE" || request.command == "REPAIR")
	{
		request.target = fields["PROVIDER_ID"];
		request.item = fields["ITEM_ID"];
		Id provider = 0;
		Id item = 0;
		if (!Number(request.target, provider) || !provider || !Number(request.item, item) || !item)
		{
			return false;
		}
		if (request.command == "REPAIR_QUOTE")
		{
			return fields.size() == 4;
		}
		return fields.size() == 6 && Number(fields["OFFER_ID"], request.offer) && request.offer
			&& Number(fields["REV"], request.revision) && request.revision;
	}
	if (!Number(fields["FIGHT_ID"], request.fight))
	{
		return false;
	}
	request.target = fields["TARGET_ID"];
	Id target = 0;
	if (request.target != "SELF" && (!Number(request.target, target) || !target))
	{
		return false;
	}
	if (request.command == "CAST")
	{
		return fields.size() == 5 && Number(fields["SPELL_ID"], request.spell) && request.spell > 0
			&& request.spell <= to_underlying(ESpell::kLast);
	}
	return fields.size() == 4 && request.target != "SELF"
		&& (request.command == "HIT" || request.command == "BACKSTAB");
}

struct Repair
{
	Id offer = 0;
	Id revision = 0;
	int damage = 0;
	int price = 0;
};

struct Action
{
	Repair repair;
	Request request;
	Id generation = 0;
	Id event = 0;
	Id fight = 0;
	std::string result = "REJECTED";
	std::string reason = "UNAVAILABLE";
	bool spent = false;
};

class Reply final : public AbstractReporter
{
 public:
	explicit Reply(const char* name) : name_(name) {}
	void Add(const char* key, const std::string& value)
	{
		fields_->add(std::make_shared<Variable>(key, std::make_shared<StringValue>(value)));
	}
	void get(Variable::shared_ptr& response) override
	{
		response = std::make_shared<Variable>(name_, fields_);
	}
 private:
	std::string name_;
	std::shared_ptr<TableValue> fields_ = std::make_shared<TableValue>();
};

void Status(DescriptorData* d, Id id, const char* reason)
{
	auto reply = std::make_shared<Reply>("ACTION_RESULT");
	reply->Add("ACTION_ID", std::to_string(id));
	reply->Add("RESULT", std::string_view(reason) == "PENDING" ? "PENDING" : "REJECTED");
	reply->Add("REASON", reason);
	reply->Add("BLOCK_REASON", reason);
	ReportSender(d).send(reply);
}

// Повторный ответ относится к тому же событию, но получает свой номер доставки.
void Send(DescriptorData* d, const Action& action)
{
	if (action.request.Service())
	{
		auto reply = std::make_shared<Reply>("ACTION_RESULT");
		reply->Add("ACTION_ID", std::to_string(action.request.id));
		reply->Add("RESULT", action.result);
		reply->Add("REASON", action.reason);
		reply->Add("SERVICE", "REPAIR");
		reply->Add("PROVIDER_ID", action.request.target);
		if (action.result == "SUCCESS")
		{
			reply->Add("AMOUNT", std::to_string(action.repair.damage));
			reply->Add("ITEM_ID", action.request.item);
			reply->Add("OFFER_ID", std::to_string(action.repair.offer));
			reply->Add("REV", std::to_string(action.repair.revision));
			reply->Add("TOTAL", std::to_string(action.repair.price));
			reply->Add("CURRENCY", currencies::kGold);
		}
		else
		{
			reply->Add("BLOCK_REASON", action.reason);
		}
		return ReportSender(d).send(reply);
	}
	auto reply = std::make_shared<Reply>("COMBAT_EVENT");
	reply->Add("CATEGORY", "COMBAT");
	reply->Add("EVENT_ID", std::to_string(action.event));
	reply->Add("SEQ", std::to_string(++d->msdp_event_seq));
	reply->Add("FIGHT_ID", std::to_string(action.fight));
	reply->Add("ACTION_ID", std::to_string(action.request.id));
	reply->Add("RESULT", action.result);
	reply->Add("REASON", action.reason);
	reply->Add("SPENT", action.spent ? "1" : "0");
	ReportSender(d).send(reply);
}

bool Playing(const DescriptorData* d)
{
	return d && d->msdp_enabled() && d->state == EConState::kPlaying && d->character
		&& d->character->desc == d && !d->character->IsNpc() && !d->character->purged()
		&& d->character->in_room > kNowhere && d->character->in_room < static_cast<RoomRnum>(world.size())
		&& world[d->character->in_room];
}

CharData* Target(CharData* ch, const Request& request)
{
	if (request.target == "SELF")
	{
		return ch;
	}
	const auto token = "@" + request.target;
	for (auto* candidate : world[ch->in_room]->people)
	{
		if (candidate != ch && MatchesViewTarget(ch, candidate, token))
		{
			return candidate;
		}
	}
	return nullptr;
}

// Команду строит сервер. Ввод клиента ограничен видом действия и номерами.
std::string Command(CharData* ch, const Request& request)
{
	if (request.Service())
	{
		int number = 0;
		for (auto* keeper : world[ch->in_room]->people)
		{
			if (keeper->IsNpc() && specials::IsShopkeeper(keeper))
			{
				++number;
				if (MatchesViewTarget(ch, keeper, "@" + request.target))
				{
					return std::to_string(number) + ".чинить ? @" + request.item;
				}
			}
		}
		return {};
	}
	const auto target = request.target == "SELF" ? std::string("я") : "@" + request.target;
	if (request.command != "CAST")
	{
		return (request.command == "HIT" ? "ударить " : "заколоть ") + target;
	}
	const auto spell = static_cast<ESpell>(request.spell);
	if (!IS_SET(GET_SPELL_TYPE(ch, spell), ESpellType::kKnow | ESpellType::kTemp) || MUD::Spell(spell).IsInvalid())
	{
		return {};
	}
	return "колдовать '" + MUD::Spell(spell).GetName() + "' " + target;
}
} // namespace actions

struct ActionState
{
	std::weak_ptr<CharData> owner;
	CharacterViewLimit limit;
	std::map<actions::Id, actions::Action> history;
	actions::Id last_id = 0;
	actions::Id last_offer = 0;
	actions::Id quote_id = 0;
	actions::Action* current = nullptr;
	actions::Action* prepared = nullptr;
};

namespace actions {
ActionState* State(CharData* ch)
{
	auto* state = ch->desc ? ch->desc->msdp_actions.get() : nullptr;
	return state && state->owner.lock().get() == ch ? state : nullptr;
}

void Finish(DescriptorData* d, Action& action)
{
	action.event = ++d->msdp_event_id;
	if (Playing(d) && d->msdp_actions->owner.lock() == d->character)
	{
		if (!action.request.Service() && !action.fight && action.result != "REJECTED" && d->character->GetFightId() != action.generation)
		{
			action.fight = d->character->GetFightId();
		}
		iosystem::PrepareGameEvent(d, "");
		Send(d, action);
	}
}

const char* Check(CharData* ch, const Action& action, bool prepared)
{
	const auto& request = action.request;
	if (ch->desc->writer || ch->desc->showstr_count)
	{
		return "BUSY";
	}
	if (ch->GetPosition() <= EPosition::kSleep)
	{
		return "POSITION";
	}
	const auto* target = Target(ch, request);
	if (!target || (prepared && target != ch->GetCastChar()))
	{
		return "TARGET_GONE";
	}
	if (request.Service())
	{
		if (request.command == "REPAIR")
		{
			const auto& state = *ch->desc->msdp_actions;
			const auto found = state.history.find(request.revision);
			if (state.last_offer != request.offer || found == state.history.end()
				|| found->second.repair.offer != request.offer || found->second.request.command != "REPAIR_QUOTE"
				|| found->second.request.target != request.target || found->second.request.item != request.item)
			{
				return "OFFER_CHANGED";
			}
		}
		for (auto* item = ch->carrying; item; item = item->get_next_content())
		{
			if (MatchesViewTarget(ch, item, "@" + request.item))
			{
				return nullptr;
			}
		}
		return "ITEM_GONE";
	}
	const auto fight = ch->GetEnemy() ? ch->GetFightId() : 0;
	if (request.fight != fight || ch->GetFightId() != action.generation)
	{
		return "FIGHT_CHANGED";
	}
	return nullptr;
}
} // namespace actions

void RequestAction(DescriptorData* d, const Variable& variable, std::chrono::steady_clock::time_point now)
{
	if (!actions::Playing(d))
	{
		return;
	}
	if (!d->msdp_actions)
	{
		d->msdp_actions = std::make_shared<ActionState>();
	}
	auto& state = *d->msdp_actions;
	if (state.owner.lock() != d->character)
	{
		state.history.clear();
		state.last_offer = 0;
		state.current = state.prepared = nullptr;
		state.owner = d->character;
	}
	const auto decision = state.limit.consume(now);
	if (decision == CharacterViewLimit::Decision::kDrop)
	{
		return;
	}
	actions::Request request;
	if (!actions::Parse(variable, request))
	{
		return actions::Status(d, request.id, "INVALID_REQUEST");
	}
	if (decision == CharacterViewLimit::Decision::kNotify)
	{
		return actions::Status(d, request.id, "RATE_LIMITED");
	}
	auto& history = state.history;
	const auto found = history.find(request.id);
	if (found != history.end())
	{
		const auto& prior = found->second;
		if (prior.request != request)
		{
			return actions::Status(d, request.id, "ID_CONFLICT");
		}
		if (!prior.event)
		{
			return actions::Status(d, request.id, "PENDING");
		}
		return actions::Send(d, prior);
	}
	// После вытеснения ответа старый номер всё равно нельзя использовать заново.
	if (request.id <= state.last_id)
	{
		return actions::Status(d, request.id, "STALE_ID");
	}
	const auto pending = std::count_if(history.begin(), history.end(), [](const auto& entry)
	{
		return !entry.second.event;
	});
	if (pending >= 8)
	{
		return actions::Status(d, request.id, "BUSY");
	}
	if (history.size() >= 64)
	{
		const auto oldest = std::find_if(history.begin(), history.end(), [](const auto& entry)
		{
			return entry.second.event != 0;
		});
		history.erase(oldest);
	}
	state.last_id = request.id;
	auto& action = history[request.id];
	action.request = request;
	action.fight = request.fight;
	action.generation = d->character->GetFightId();
	if (const auto* reason = actions::Check(d->character.get(), action, false))
	{
		action.reason = reason;
		return actions::Finish(d, action);
	}
	// Маркер занимает одно место в обычной очереди и ждёт окончания задержки героя.
	iosystem::write_to_q("", &d->input, 0);
	d->input.tail->action_id = request.id;
}

std::uint64_t CurrentActionId(CharData* ch)
{
	const auto* state = actions::State(ch);
	if (!state || !state->current)
	{
		return 0;
	}
	return state->current->request.id;
}

void ExecuteAction(DescriptorData* d, std::uint64_t id)
{
	auto& state = *d->msdp_actions;
	const auto found = state.history.find(id);
	if (found == state.history.end() || found->second.event || &found->second == state.prepared)
	{
		return;
	}
	auto& action = found->second;
	if (!actions::Playing(d) || state.owner.lock() != d->character)
	{
		action.reason = "CANCELLED";
		return actions::Finish(d, action);
	}
	auto* ch = d->character.get();
	if (const auto* reason = actions::Check(ch, action, false))
	{
		action.reason = reason;
		return actions::Finish(d, action);
	}
	auto command = actions::Command(ch, action.request);
	if (command.empty() || command.size() >= kMaxInputLength)
	{
		action.reason = "REQUIREMENTS";
		return actions::Finish(d, action);
	}
	if (d->snoop_by)
	{
		iosystem::write_to_output("<< " + command + "\r\n", d->snoop_by);
	}
	state.current = &action;
	char line[kMaxInputLength]{};
	std::copy(command.begin(), command.end(), line);
	command_interpreter(ch, line);
	state.current = nullptr;
	if (state.prepared != &action && !action.event)
	{
		actions::Finish(d, action);
	}
}

void ClearActions(DescriptorData* d)
{
	if (!d->msdp_actions)
	{
		return;
	}
	auto& state = *d->msdp_actions;
	if (!d->msdp_enabled() && state.prepared && d->character && actions::State(d->character.get()) == &state)
	{
		d->character->SetCast(ESpell::kUndefined, ESpell::kUndefined, nullptr, nullptr, nullptr);
	}
	for (auto& entry : state.history)
	{
		auto& action = entry.second;
		if (!action.event && &action != state.prepared && &action != state.current)
		{
			action.reason = "CANCELLED";
			actions::Finish(d, action);
		}
	}
}

// Вопрос о цене сам по себе не разрешает списание. Подтвердить можно только последний расчёт.
bool ConfirmRepair(CharData* ch, CharData* keeper, ObjData* item, int price, int damage)
{
	auto* state = actions::State(ch);
	if (!state || !state->current || !state->current->request.Service())
	{
		return false;
	}
	auto& action = *state->current;
	const auto& request = action.request;
	if (keeper != actions::Target(ch, request) || !MatchesViewTarget(ch, item, "@" + request.item))
	{
		action.reason = "OFFER_CHANGED";
		return false;
	}
	if (request.command == "REPAIR_QUOTE")
	{
		static actions::Id next = std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::system_clock::now().time_since_epoch()).count();
		state->last_offer = ++next;
		state->quote_id = request.id;
		action.repair = {state->last_offer, request.id, damage, price};
		action.result = "SUCCESS";
		action.reason = "NONE";
		return false;
	}
	const auto& quote = state->history.at(request.revision).repair;
	if (quote.price != price || quote.damage != damage || state->last_offer != request.offer)
	{
		state->last_offer = 0;
		action.reason = "OFFER_CHANGED";
		return false;
	}
	action.repair = quote;
	state->last_offer = 0;
	return true;
}

// Расчёт действует до смены мастера или вещи. Перед оплатой лавка заново проверяет цену.
RepairOffer CurrentRepair(DescriptorData* d)
{
	auto* state = actions::State(d->character.get());
	if (!state || !state->last_offer)
	{
		return {};
	}
	const auto found = state->history.find(state->quote_id);
	const bool expired = found == state->history.end();
	if (!expired)
	{
		const auto& quote = found->second;
		auto* ch = d->character.get();
		auto* keeper = actions::Target(ch, quote.request);
		const bool merchant = keeper && specials::IsShopkeeper(keeper);
		if (merchant)
		{
			for (auto* item = ch->carrying; item; item = item->get_next_content())
			{
				const bool same = MatchesViewTarget(ch, item, "@" + quote.request.item);
				const int damage = item->get_maximum_durability() - item->get_current_durability();
				if (same && damage == quote.repair.damage)
				{
					return {quote.request.target, quote.request.item, std::to_string(quote.repair.offer),
						std::to_string(quote.request.id), quote.repair.price, damage};
				}
			}
		}
	}
	state->last_offer = 0;
	return {};
}

void ForgetRepair(DescriptorData* d, CharData* leaving)
{
	auto* state = d->msdp_actions.get();
	if (!state || !state->last_offer)
	{
		return;
	}
	const auto found = state->history.find(state->quote_id);
	const auto* viewer = d->character.get();
	const auto id = d->msdp_view_ids.current_id(viewer, leaving->in_room, leaving);
	if (viewer == leaving || found == state->history.end() || found->second.request.target == id)
	{
		state->last_offer = 0;
	}
}

void RepairCompleted(CharData* ch)
{
	if (auto* state = actions::State(ch); state && state->current && state->current->request.command == "REPAIR")
	{
		state->current->result = "SUCCESS";
		state->current->reason = "NONE";
	}
}

void ActionRefused(CharData* ch, const char* reason)
{
	if (auto* state = actions::State(ch); state && state->current)
	{
		state->current->reason = reason;
	}
}

void MeleeMiss(CharData* ch)
{
	if (auto* state = actions::State(ch); state && state->current && state->current->request.command == "HIT")
	{
		AttackOutcome(ch, false);
	}
}

bool MatchesActionCast(CharData* ch, CharData* target, int spell)
{
	auto* state = actions::State(ch);
	if (!state || !state->current)
	{
		return true;
	}
	const auto& request = state->current->request;
	return request.spell == static_cast<actions::Id>(spell) && target && target == actions::Target(ch, request);
}

void ActionSpent(CharData* ch)
{
	if (auto* state = actions::State(ch); state && state->current)
	{
		if (state->current->request.command == "CAST")
		{
			state->current->spent = true;
		}
	}
}

static void ActionOutcome(CharData* ch, bool success, bool cast)
{
	if (auto* state = actions::State(ch); state && state->current)
	{
		auto& action = *state->current;
		// Удар может вызвать заклинание предмета. Его результат не относится к запросу игрока.
		if (action.request.Service() || (action.request.command == "CAST") != cast)
		{
			return;
		}
		if (action.result == "REJECTED")
		{
			action.result = success ? "SUCCESS" : "MISS";
		}
		action.reason = "NONE";
	}
}

void AttackOutcome(CharData* ch, bool success)
{
	ActionOutcome(ch, success, false);
}

void CastOutcome(CharData* ch, bool success)
{
	ActionOutcome(ch, success, true);
}

void ActionPrepared(CharData* ch)
{
	if (auto* state = actions::State(ch); state && state->current)
	{
		state->prepared = state->current;
	}
}

// Одно подготовленное заклинание может заменить другое до начала раунда.
void CancelPreparedAction(CharData* ch)
{
	if (auto* state = actions::State(ch); state && state->prepared)
	{
		auto* action = std::exchange(state->prepared, nullptr);
		action->reason = "CANCELLED";
		actions::Finish(ch->desc, *action);
	}
}

bool BeginPreparedAction(CharData* ch)
{
	auto* state = actions::State(ch);
	if (!state || !state->prepared)
	{
		return true;
	}
	auto* action = std::exchange(state->prepared, nullptr);
	if (!actions::Playing(ch->desc))
	{
		action->reason = "CANCELLED";
		actions::Finish(ch->desc, *action);
		return false;
	}
	if (const auto* reason = actions::Check(ch, *action, true))
	{
		action->reason = reason;
		actions::Finish(ch->desc, *action);
		return false;
	}
	state->current = action;
	return true;
}

void EndPreparedAction(CharData* ch)
{
	if (auto* state = actions::State(ch); state && state->current)
	{
		auto* action = std::exchange(state->current, nullptr);
		actions::Finish(ch->desc, *action);
	}
}
} // namespace msdp
