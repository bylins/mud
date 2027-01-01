#include "do_memorize.h"
#include "utils/native_text.h"
#include "administration/privilege.h"

#include <string>
#include <string_view>

#include "gameplay/magic/spells_info.h"
#include "engine/entities/char_data.h"
#include "engine/ui/color.h"
#include "gameplay/classes/classes_spell_slots.h"
#include "gameplay/magic/magic_utils.h"
#include "engine/db/global_objects.h"
#include "gameplay/core/game_limits.h"
#include "gameplay/core/remort.h"

#include <fmt/format.h>

using classes::CalcCircleSlotsAmount;

static void show_wizdom(CharData* ch, int bitset, bool immortal);

// Склеиваем только соседние повторы, иначе потеряется порядок заучивания.
std::vector<std::pair<ESpell, int>> MemorizationOrder(const CharData* ch)
{
	std::vector<std::pair<ESpell, int>> order;
	for (auto* item = ch->mem_queue.queue; item; item = item->next)
	{
		if (order.empty() || order.back().first != item->spell_id)
		{
			order.emplace_back(item->spell_id, 0);
		}
		++order.back().second;
	}
	return order;
}

int NextMemorizationSeconds(CharData* ch, int gain)
{
	const auto cost = PreviewSpellManacost(ch, ch->mem_queue.queue->spell_id);
	return std::max(0, 1 + cost - ch->mem_queue.stored) * 60 / gain;
}

static void ShowMemorizationQueue(CharData* ch)
{
	const auto order = MemorizationOrder(ch);
	std::string out = order.empty() ? "Вы ничего не запоминаете.\r\n" : "Порядок заучивания:\r\n";
	for (const auto& [id, count] : order)
	{
		out += fmt::format("[{:>2}] {}\r\n", count, MUD::Spell(id).GetCName());
	}
	SendMsgToChar(out, ch);
}

static void MemorizeSpell(CharData* ch, std::string_view input)
{
	constexpr std::string_view quotes = "'*!";
	const auto quote = input.find_first_of(quotes);
	if (quote == std::string_view::npos)
	{
		SendMsgToChar("Название заклинания должно быть заключено в символы : * или !\r\n", ch);
		return;
	}
	input.remove_prefix(quote + 1);
	const auto name = input.substr(0, input.find_first_of(quotes));
	// При поиске точки и подчёркивания заменяются пробелами.
	if (name.find_first_not_of(" \t\r\n\f\v._") == std::string_view::npos)
	{
		SendMsgToChar("Укажите название заклинания.\r\n", ch);
		return;
	}
	std::string spell_name_str(name);
	auto spell_id = FixNameAndFindSpellId(spell_name_str);
	if (spell_id == ESpell::kUndefined) {
		SendMsgToChar("И откуда вы набрались таких выражений?\r\n", ch);
		return;
	}
	const auto spell = MUD::Class(ch->GetClass()).spells[spell_id];
	if (GetRealLevel(ch) < CalcMinSpellLvl(ch, spell_id)
		|| remort::GetRealRemort(ch) < spell.GetMinRemort()
		|| CalcCircleSlotsAmount(ch, spell.GetCircle()) <= 0) {
		SendMsgToChar("Рано еще вам бросаться такими словами!\r\n", ch);
		return;
	};
	if (!IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kKnow | ESpellType::kTemp)) {
		SendMsgToChar("Было бы неплохо изучить, для начала, это заклинание...\r\n", ch);
		return;
	}
	MemQ_remember(ch, spell_id);
}

void do_memorize(CharData* ch, char* argument, int /* cmd */, int /* subcmd */)
{
	const bool immortal = privilege::IsImmortal(ch);
	constexpr std::string_view spaces = " \t\r\n\f\v";
	std::string_view input(argument ? argument : "");
	const auto start = input.find_first_not_of(spaces);
	if (start == std::string_view::npos)
	{
		show_wizdom(ch, 0x07, immortal);
		return;
	}
	input = input.substr(start, input.find_last_not_of(spaces) - start + 1);
	// Кавычка тоже отделяет имя от команды, даже если перед ней нет пробела.
	const auto command = input.substr(0, input.find_first_of(" \t\r\n\f\v'*!"));
	if (!command.empty()
		&& (native_text::compare_ci(command, "очередь") == 0 || native_text::compare_ci(command, "queue") == 0))
	{
		if (command.size() != input.size())
		{
			SendMsgToChar("Для просмотра очереди введите «запомнить очередь».\r\n", ch);
			return;
		}
		ShowMemorizationQueue(ch);
		return;
	}
	if (immortal)
	{
		SendMsgToChar("Господи, хоть ты не подкалывай!\r\n", ch);
		return;
	}
	MemorizeSpell(ch, input);
}

static void show_wizdom(CharData* ch, int bitset, bool immortal)
{
	int slot_num;
	std::map<int, std::list<ESpell>> list_spell;
	std::stringstream ss;

	if (bitset & 0x01) {
		for (auto spell_id = ESpell::kFirst; spell_id <= ESpell::kLast; ++spell_id) {
			if (!GET_SPELL_TYPE(ch, spell_id)) {
				continue;
			}
			if (MUD::Spell(spell_id).IsInvalid()) {
				continue;
			}
			// Бессмертным показываем и заклинания с нулевым запасом.
			const int count = GET_SPELL_MEM(ch, spell_id);
			if (!immortal && !count)
			{
				continue;
			}
			slot_num = MUD::Class(ch->GetClass()).spells[spell_id].GetCircle() - 1;
			list_spell[slot_num].push_back(spell_id);
		}
		if (!list_spell.empty()) {
			ss << "  &CВы знаете следующие заклинания :&n";
			for (auto i : list_spell) {
				int columns = 0;
				ss << "\r\nКруг: " << i.first + 1;
				for (auto it : list_spell[i.first]) {
					ss << fmt::format("{}|[{:>2}] {:<35}|", ((++columns % 2) ? "\r\n" : " "), GET_SPELL_MEM(ch, it), MUD::Spell(it).GetCName());
				}
				if (ss.str().back() == '\n')
					ss.seekp(-2, std::ios_base::end);
			}
		} else {
			ss << "Сейчас у вас нет заученных заклинаний.";
		}
		ss << "\r\n";
	}
	if (bitset & 0x02) {
		struct SpellMemQueueItem *q;
		char timestr[16];

		list_spell.clear();
		if (!ch->mem_queue.Empty()) {
			ESpell cnt [to_underlying(ESpell::kLast) + 1];
			for (int i = 0; i < to_underlying(ESpell::kLast) + 1; i++)
				cnt[i] = ESpell::kUndefined;
			timestr[0] = 0;
			if (!IS_MANA_CASTER(ch)) {
				int div, min, sec;
				div = CalcManaGain(ch);
				if (div > 0) {
					sec = NextMemorizationSeconds(ch, div);
					min = sec / 60;
					sec %= 60;
					if (min > 99)
						snprintf(timestr, sizeof(timestr), "&g%5d&n", min);
					else
						snprintf(timestr, sizeof(timestr), "&g%2d:%02d&n", min, sec);
				} else {
					snprintf(timestr, sizeof(timestr), "&r    -&n");
				}
			}

			for (q = ch->mem_queue.queue; q; q = q->next) {
				++cnt[to_underlying(q->spell_id)];
			}

			for (q = ch->mem_queue.queue; q; q = q->next) {
				auto spell_id = q->spell_id;

				slot_num = MUD::Class(ch->GetClass()).spells[spell_id].GetCircle() - 1;
				list_spell[slot_num].push_back(spell_id);
			}
			if (!list_spell.empty()) {	
				ss << "  &cВы запоминаете следующие заклинания :&n";
				for (auto i : list_spell) {
					int columns = 0;
					std::map<ESpell, int> spell_count;
				
					for (auto it : list_spell[i.first]) {
						spell_count[it]++;
					}
					
					ss << "\r\nКруг: " << i.first + 1;
					for (auto it : spell_count) {
						ss << fmt::format("{}|[{:>2}] {:<35} {:<5}|", ((++columns % 2) ? "\r\n" : " "), 
								it.second, MUD::Spell(it.first).GetCName(), (ch->mem_queue.queue->spell_id == it.first ? timestr : ""));
					}
					if (ss.str().back() == '\n')
						ss.seekp(-2, std::ios_base::end);
				}
			}
		} else {
			ss << "\r\nВы ничего не запоминаете.";
		}
		ss << "\r\n";
	}

	int imax_slot = 0;

	for (int i = 1; i <= kMaxMemoryCircle; i++) {
		if (CalcCircleSlotsAmount(ch, i))
			imax_slot = i;
	}
	if ((bitset & 0x04) && imax_slot) {
		int *s = MemQ_slots(ch);
		ss << "  &CСвободно :&n\r\n";
		for (int i = 0; i < imax_slot; i++) {
			slot_num = std::max(0, CalcCircleSlotsAmount(ch, i + 1) - s[i]);
			ss << fmt::format("{}{:>2}-{:>2}{}  ",
					(slot_num ? kColorBoldCyn : ""), i + 1, slot_num, (slot_num ? kColorNrm : ""));
		}
		ss << "\r\n";
	}
	SendMsgToChar(ss.str(), ch);
}
