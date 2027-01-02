#include "engine/network/msdp/msdp_services.h"

#include "engine/core/comm.h"
#include "engine/core/target_resolver.h"
#include "engine/db/db.h"
#include "engine/db/world_characters.h"
#include "engine/entities/char_player.h"
#include "engine/entities/room_data.h"
#include "engine/network/msdp/msdp_books.h"
#include "engine/network/msdp/msdp_senders.h"
#include "gameplay/ai/spec_procs.h"
#include "gameplay/economics/currencies.h"
#include "gameplay/economics/currency_storage.h"
#include "utils/utils_string.h"

#include <algorithm>
#include <fmt/format.h>
#include <map>
#include <optional>
#include <sstream>
#include <vector>

namespace msdp {

struct ServiceState
{
	struct Quest
	{
		unsigned slot{};
		std::string label;
	};

	struct Notice
	{
		std::weak_ptr<CharData> provider;
		std::map<int, Quest> quests;
		std::string dialog;
	};

	std::weak_ptr<CharData> owner;
	std::map<CharData*, Notice> notices;
	unsigned next_slot{};
};

namespace services {

using Table = std::shared_ptr<TableValue>;

struct Option
{
	std::string action;
	std::string label;
	unsigned slot{};
};

struct Menu
{
	std::string role;
	std::vector<Option> options;
	std::optional<bool> quest;
};

void Field(const Table& row, const char* name, const std::string& value)
{
	row->add(std::make_shared<Variable>(name, std::make_shared<StringValue>(value)));
}

bool VisibleProvider(CharData* viewer, CharData* npc)
{
	return npc->IsNpc() && CanAddressCharacter(viewer, npc);
}

Menu Describe(CharData* viewer, CharData* npc)
{
	Menu menu;
	if (!npc->IsNpc() || !viewer->desc || viewer->desc->character.get() != viewer)
	{
		return menu;
	}
	const auto index = npc->get_rnum();
	if (mob_index && index >= 0 && index <= top_of_mobt)
	{
		const auto& handlers = specials::MobSpecials(mob_index[index].vnum);
		for (const auto handler : handlers)
		{
			switch (handler)
			{
				case specials::ESpecial::kShop:
					menu.role = "MERCHANT";
					menu.options.push_back({"TRADE", "Торговля"});
					menu.options.push_back({"REPAIR", "Ремонт вещи"});
					break;
				case specials::ESpecial::kGuild:
					menu.role = "TRAINER";
					menu.options.push_back({"TRAIN", "Список обучения"});
					break;
				case specials::ESpecial::kBank:
					menu.role = "BANKER";
					menu.options.push_back({"BANK", "Банковские операции"});
					break;
				case specials::ESpecial::kMail:
					menu.role = "POSTMASTER";
					menu.options.push_back({"MAIL", "Почта"});
					break;
				case specials::ESpecial::kRent:
					menu.role = "INNKEEPER";
					menu.options.push_back({"RENT", "Постой"});
					break;
				default:
					break;
			}
		}
	}

	const auto& state = viewer->desc->msdp_services;
	if (!state || state->owner.lock().get() != viewer)
	{
		return menu;
	}
	const auto found = state->notices.find(npc);
	const bool registered = found != state->notices.end() && !found->second.provider.expired();
	if (!registered)
	{
		return menu;
	}
	const auto& notice = found->second;
	if (!notice.dialog.empty())
	{
		menu.options.push_back({"DIALOG", notice.dialog});
	}
	const auto player = std::dynamic_pointer_cast<Player>(viewer->desc->character);
	for (const auto& [id, quest] : notice.quests)
	{
		// Номер и этап остаются в журнале. Игрок видит только объявленные ему названия.
		const bool known = player && player->quest_journal.contains(id);
		const bool available = id > 0 && player && !known;
		menu.quest = menu.quest.value_or(false) || available;
		if (available)
		{
			menu.options.push_back({"QUEST", quest.label, quest.slot});
		}
	}
	if (menu.role.empty())
	{
		menu.role = menu.quest.has_value() ? "QUEST_GIVER" : "GUIDE";
	}
	return menu;
}

class Offers final : public AbstractReporter
{
public:
	void get(Variable::shared_ptr& response) override
	{
		response = std::make_shared<Variable>(kServices, rows_);
	}

	void Add(DescriptorData* d, CharData* npc, const RepairOffer& repair)
	{
		const auto menu = Describe(d->character.get(), npc);
		if (menu.options.empty())
		{
			return;
		}
		const auto provider = d->msdp_view_ids.character(npc);
		for (const auto& option : menu.options)
		{
			const bool goods = option.action == "TRADE";
			if (goods)
			{
				continue;
			}
			auto row = std::make_shared<TableValue>();
			Field(row, "PROVIDER_ID", provider);
			Field(row, "SERVICE", option.action);
			Field(row, "LABEL", ViewText(d, option.label));
			// Только расчёт из лавки можно подтвердить. Пункты меню не принимаются к оплате.
			const bool priced = option.action == "REPAIR" && repair.provider == provider;
			bool available = d->character->GetPosition() >= EPosition::kStand;
			if (priced)
			{
				Field(row, "OFFER_ID", repair.offer);
				Field(row, "REV", repair.revision);
				Field(row, "ITEM_ID", repair.item);
				Field(row, "AMOUNT", std::to_string(repair.damage));
				Field(row, "TOTAL", std::to_string(repair.total));
				Field(row, "CURRENCY", currencies::kGold);
				const auto funds = currencies::GetHand(*d->character, currencies::kGold);
				if (available && funds < repair.total)
				{
					available = false;
					Field(row, "BLOCK_REASON", "INSUFFICIENT_FUNDS");
				}
			}
			else
			{
				Field(row, "OFFER_ID", fmt::format("{}-{}-{}", provider, option.action, option.slot));
			}
			if (d->character->GetPosition() < EPosition::kStand)
			{
				Field(row, "BLOCK_REASON", "POSITION");
			}
			Field(row, "AVAILABLE", available ? "1" : "0");
			rows_->add(row);
		}
	}

private:
	std::shared_ptr<ArrayValue> rows_ = std::make_shared<ArrayValue>();
};

} // namespace services

bool AnnounceService(CharData* viewer, CharData* npc, const std::string& command)
{
	if (!viewer || !viewer->desc || viewer->desc->character.get() != viewer || viewer->IsNpc()
		|| !npc || !npc->IsNpc() || npc->in_room == kNowhere || viewer->in_room != npc->in_room)
	{
		return false;
	}
	auto& state = viewer->desc->msdp_services;
	const bool withdraw = command == "CLEAR";
	if (withdraw)
	{
		if (state)
		{
			state->notices.erase(npc);
		}
		return true;
	}
	std::istringstream in(command);
	std::string kind;
	in >> kind;
	int id = 0;
	const bool quest = kind == "QUEST";
	if (quest)
	{
		in >> id;
		const bool valid = !in.fail();
		const bool separated = in.peek() == ' ';
		if (!valid || id < 0 || (id > 0 && !separated))
		{
			return false;
		}
	}
	else if (kind != "DIALOG")
	{
		return false;
	}
	std::string label;
	std::getline(in >> std::ws, label);
	const bool empty = label.empty();
	const bool control = std::any_of(command.begin(), command.end(), [](unsigned char c) { return c < 32; });
	if ((quest && id == 0) != empty || label.size() > 240 || control)
	{
		return false;
	}
	if (!state || state->owner.lock().get() != viewer)
	{
		state = std::make_shared<ServiceState>();
		state->owner = viewer->desc->character;
	}
	auto& notice = state->notices[npc];
	notice.provider = character_list.get_character_by_address(npc);
	if (quest)
	{
		if (id == 0)
		{
			notice.quests.clear();
		}
		// Выбор соседнего задания не должен перенумеровать оставшиеся в меню.
		auto& entry = notice.quests[id];
		if (entry.label != label)
		{
			entry.slot = ++state->next_slot;
			entry.label = label;
		}
	}
	else
	{
		notice.dialog = label;
	}
	return true;
}

void ForgetServices(DescriptorData* d, CharData* leaving)
{
	ForgetRepair(d, leaving);
	if (d->character.get() == leaving)
	{
		d->msdp_services.reset();
	}
	else if (d->msdp_services)
	{
		d->msdp_services->notices.erase(leaving);
	}
}

void DescribeServices(CharData* viewer, CharData* npc, const std::shared_ptr<TableValue>& person)
{
	const auto menu = services::Describe(viewer, npc);
	if (menu.role.empty())
	{
		return;
	}
	services::Field(person, "ROLE", menu.role);
	auto actions = std::make_shared<ArrayValue>();
	std::string last;
	for (const auto& option : menu.options)
	{
		if (last != option.action)
		{
			actions->add(std::make_shared<StringValue>(option.action));
			last = option.action;
		}
	}
	person->add(std::make_shared<Variable>("ACTIONS", actions));
	if (menu.quest.has_value())
	{
		services::Field(person, "QUEST_AVAILABLE", *menu.quest ? "1" : "0");
	}
}

void UpdateServices(DescriptorData* d, bool requested)
{
	const bool subscribed = d->msdp_subscribed(kServices);
	if (!requested && !subscribed)
	{
		return;
	}
	auto* viewer = d->character.get();
	if (!viewer || viewer->desc != d || d->state != EConState::kPlaying || viewer->in_room == kNowhere)
	{
		return;
	}
	d->msdp_view_ids.observe(viewer, viewer->in_room);
	auto offers = std::make_shared<services::Offers>();
	const auto repair = CurrentRepair(d);
	for (auto* npc : world[viewer->in_room]->people)
	{
		const bool visible = services::VisibleProvider(viewer, npc);
		if (visible)
		{
			offers->Add(d, npc, repair);
		}
	}
	if (requested)
	{
		d->msdp_last_services.clear();
	}
	ReportSender(d).send_if_changed(offers, d->msdp_last_services);
}

void ShowServices(CharData* viewer, char* argument, int, int)
{
	std::string name(argument);
	utils::Trim(name);
	auto* target = name.empty() ? nullptr : target_resolver::FindCharInRoom(viewer, name);
	std::string text;
	for (auto* npc : world[viewer->in_room]->people)
	{
		const bool selected = name.empty() || target == npc;
		const bool visible = selected && services::VisibleProvider(viewer, npc);
		if (!visible)
		{
			continue;
		}
		const auto menu = services::Describe(viewer, npc);
		for (const auto& option : menu.options)
		{
			text += fmt::format("{} — {}\r\n", npc->get_name(), option.label);
		}
		if (menu.quest == false)
		{
			text += fmt::format("{} — нет новых поручений.\r\n", npc->get_name());
		}
	}
	if (text.empty())
	{
		text = "Вам не предложили услуг.\r\n";
	}
	SendMsgToChar(text, viewer);
}

} // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
