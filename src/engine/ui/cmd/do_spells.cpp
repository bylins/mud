#include "do_spells.h"
#include "do_cast.h"
#include <fmt/format.h>
#include "administration/privilege.h"
#include "gameplay/mechanics/magic_item.h"

#include "engine/ui/color.h"
#include "engine/entities/char_data.h"
#include "gameplay/classes/classes_spell_slots.h"
#include "gameplay/magic/magic_temp_spells.h"
#include "gameplay/magic/spells_info.h"
#include "engine/db/global_objects.h"
#include "gameplay/mechanics/weather.h"
#include "gameplay/core/remort.h"
#include "utils/native_text.h"

#include <cmath>

// Здесь нет выбора цели, броска на успех или проверки скрытых задержек.
SpellBlock VisibleSpellBlock(CharData* ch, ESpell id)
{
	if (ch->GetPosition() < EPosition::kSit || ch->GetPosition() < MUD::Spell(id).GetMinPos())
	{
		return SpellBlock::kPosition;
	}
	if (AFF_FLAGGED(ch, EAffect::kSilence) && MUD::Spell(id).IsVerbal())
	{
		return SpellBlock::kSilence;
	}
	if (!GET_SPELL_MEM(ch, id) && !privilege::IsImmortal(ch)
		&& FindSubstituteSpellId(ch, id) == ESpell::kUndefined)
	{
		return SpellBlock::kNoCasts;
	}
	return SpellBlock::kNone;
}

static void ShowSpellBlocks(CharData* ch)
{
	std::string out = "Видимые ограничения на колдовство:\r\n";
	const auto& known = ch->real_abils.SplKnw;
	for (std::size_t index = to_underlying(ESpell::kFirst); index < known.size(); ++index)
	{
		const auto id = static_cast<ESpell>(index);
		if (!IS_SET(known[index], ESpellType::kKnow | ESpellType::kTemp)
			|| GetSpellListing(ch, id, false) == SpellListing::kHidden)
		{
			continue;
		}
		out += MUD::Spell(id).GetCName();
		switch (VisibleSpellBlock(ch, id))
		{
			case SpellBlock::kPosition: out += " — неподходящее положение"; break;
			case SpellBlock::kSilence: out += " — молчание"; break;
			case SpellBlock::kNoCasts: out += " — нет запаса"; break;
			case SpellBlock::kNone: out += " — видимых ограничений нет"; break;
		}
		out += "\r\n";
	}
	SendMsgToChar(out, ch);
}

void DoSpells(CharData* ch, char* argument, int /* cmd */, int /* subcmd */)
{
	if (ch->IsNpc())
	{
		return;
	}
	std::string option(argument);
	utils::Trim(option);
	const bool availability = native_text::compare_ci(option, "доступность") == 0
		|| native_text::compare_ci(option, "availability") == 0;
	if (availability
		&& !IS_MANA_CASTER(ch) && ch->GetPosition() >= EPosition::kRest)
	{
		ShowSpellBlocks(ch);
		return;
	}
	DisplaySpells(ch, ch, utils::IsAbbr(option.c_str(), "все") || utils::IsAbbr(option.c_str(), "all"));
}

const char *GetSpellColor(ESpell spell_id) {
	switch (MUD::Spell(spell_id).GetElement()) {
		case EElement::kAir: return "&W";
		case EElement::kFire: return "&R";
		case EElement::kWater: return "&C";
		case EElement::kEarth: return "&y";
		case EElement::kLight: return "&Y";
		case EElement::kDark: return "&K";
		case EElement::kMind: return "&M";
		case EElement::kLife: return "&G";
		default: return "&n";
	}
}

// Без рун заклинание видно только в «заклинания все».
SpellListing GetSpellListing(CharData* ch, ESpell id, bool all)
{
	if (!all && !GET_SPELL_TYPE(ch, id))
	{
		return SpellListing::kHidden;
	}
	const auto& spell = MUD::Spell(id);
	if (spell.IsInvalid() || spell.IsFlagged(kMagWarcry))
	{
		return SpellListing::kHidden;
	}
	if (IS_MANA_CASTER(ch))
	{
		if (!spell_create.contains(id) || PreviewSpellManacost(ch, id) > Mana(GetRealWis(ch)))
		{
			return SpellListing::kHidden;
		}
		if (!HasRunesForSpell(ch, id))
		{
			return all ? SpellListing::kMissingRunes : SpellListing::kHidden;
		}
	}
	else if (!all && !privilege::IsGod(ch) && ROOM_FLAGGED(ch->in_room, ERoomFlag::kDominationArena)
		&& !IS_SET(GET_SPELL_TYPE(ch, id), ESpellType::kTemp))
	{
		return SpellListing::kHidden;
	}
	return SpellListing::kVisible;
}

void DisplaySpells(CharData *ch, CharData *vict, bool all) {
	using classes::CalcCircleSlotsAmount;

	char names[kMaxMemoryCircle][kMaxStringLength];
	std::string time_str;
	int slots[kMaxMemoryCircle], i, max_slot = 0, slot_num;
	// Разбивка на колонки считается в символах, а не в байтах: под UTF-8 байт на символ уже не
	// один, и прежняя арифметика по длине строки разносила колонки (issue #3681). slots[]
	// остаётся смещением в буфере -- оно по природе байтовое, -- а chars[] хранит, сколько
	// символов в этот круг уже набрано.
	int chars[kMaxMemoryCircle];
	auto have_spells{false};
	max_slot = 0;
	for (i = 0; i < kMaxMemoryCircle; i++) {
		*names[i] = '\0';
		slots[i] = 0;
		chars[i] = 0;
	}

	const auto& class_spells = MUD::Class(ch->GetClass()).spells;
	const bool mana_caster = IS_MANA_CASTER(ch);
	const auto& known = ch->real_abils.SplKnw;
	for (std::size_t index = to_underlying(ESpell::kFirst); index < known.size(); ++index)
	{
		const auto spell_id = static_cast<ESpell>(index);
		const auto listing = GetSpellListing(ch, spell_id, all);
		if (listing == SpellListing::kHidden)
		{
			continue;
		}
		const auto& class_spell = class_spells[spell_id];
		if (all && !known[index]
			&& (CalcMinSpellLvl(ch, spell_id) > GetRealLevel(ch)
				|| class_spell.GetMinRemort() > remort::GetRealRemort(ch)
				|| CalcCircleSlotsAmount(ch, class_spell.GetCircle()) <= 0))
		{
			continue;
		}
		if (class_spell.GetMinRemort() > remort::GetRealRemort(ch)) {
			slot_num = kMaxMemoryCircle - 1;
		} else {
			slot_num = class_spell.GetCircle() - 1;
		}
		max_slot = std::max(slot_num + 1, max_slot);
		if (mana_caster)
		{
			const auto cost = listing == SpellListing::kMissingRunes
				? "+--------+" : fmt::format("<...{:4}.>", CalcSpellManacost(ch, spell_id));
			const auto line = fmt::format("{}|{} {}{:<38}&n|", chars[slot_num] % 114 < 10 ? "\r\n" : "  ",
				cost, GetSpellColor(spell_id), MUD::Spell(spell_id).GetCName());
			strcpy(names[slot_num] + slots[slot_num], line.c_str());
			slots[slot_num] += static_cast<int>(line.size());
			chars[slot_num] += static_cast<int>(native_text::char_count(line));
		}
		else
		{
			time_str.clear();
			if (IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kTemp)) {
				time_str.append("[");
				time_str.append(std::to_string(MAX(1,
						static_cast<int>(std::ceil(static_cast<double>(temporary_spells::GetSpellLeftTime(ch, spell_id))
						/ kSecsPerMudHour)))));
				time_str.append("]");
			}
			std::string threshold;
			if (CalcMinSpellLvl(ch, spell_id) > GetRealLevel(ch) && IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kKnow)) {
				threshold = std::to_string(CalcMinSpellLvl(ch, spell_id) - GetRealLevel(ch));
			}
			else {
				threshold = "K";
			}
			// fmt, а не sprintf: ширину поля с названием заклинания надо мерить в символах.
			// printf считает %-30s в байтах, и под UTF-8 колонка разъезжалась (issue #3681).
			const auto line = fmt::format("{}|<{}{}{}{}{}{}{}{}>{}{}{:<30} {:<7}&n|",
					chars[slot_num] % 116 < 10 ? "\r\n" : "  ",
					IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kKnow) ? threshold.c_str() : ".",
					IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kTemp) ? 'T' : '.',
					IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kPotionCast) ? 'P' : '.',
					IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kWandCast) ? 'W' : '.',
					IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kScrollCast) ? 'S' : '.',
					IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kItemCast) ? 'I' : '.',
					IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kRunes) ? 'R' : '.',
					'.',
					(CalcMinSpellLvl(ch, spell_id) - GetRealLevel(ch) < 10) ? "  " : " ",
					GetSpellColor(spell_id),
					MUD::Spell(spell_id).GetCName(),
					time_str);
			strcpy(names[slot_num] + slots[slot_num], line.c_str());
			slots[slot_num] += static_cast<int>(line.size());
			chars[slot_num] += static_cast<int>(native_text::char_count(line));
		}
		have_spells = true;
	};
	std::string out = fmt::format("  {}Вам доступна следующая магия :{}", kColorCyn, kColorNrm);
	if (have_spells) {
		for (i = 0; i < max_slot; i++) {
			if (slots[i] != 0) {
				if (!mana_caster)
				{
					out += fmt::format("\r\nКруг {}", i + 1);
				}
			}
			if (slots[i])
				out += names[i];
		}
	} else {
		out += "\r\nВ настоящее время магия вам недоступна!";
	}
	out += "\r\n";
	SendMsgToChar(out, vict);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
