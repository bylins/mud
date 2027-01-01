#include "do_skills.h"
#include <algorithm>
#include <fmt/format.h>

#include "administration/privilege.h"
#include "engine/ui/color.h"
#include "engine/entities/char_data.h"
#include "gameplay/abilities/timed_abilities.h"
#include "engine/db/global_objects.h"

void DoSkills(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	if (ch->IsNpc()) {
		return;
	}

	if (argument) {
		// trim argument left
		while ('\0' != *argument && a_isspace(*argument)) {
			++argument;
		}

		if (*argument) {
			// trim argument right
			size_t length = strlen(argument);
			while (0 < length && a_isspace(argument[length - 1])) {
				argument[--length] = '\0';
			}

			if (0 == length) {
				argument = nullptr;
			}
		}
	}

	DisplaySkills(ch, ch, argument);
}

// После штрафов уровень может стать отрицательным. Такое умение в списке не показываем.
int VisibleSkillRank(const CharData* ch, const SkillInfo& skill, bool show_hidden)
{
	if (skill.IsInvalid() || (!show_hidden && skill.IsFlagged(ESkillFlag::kHidden)))
	{
		return 0;
	}
	return std::max(0, GetSkill(ch, skill.GetId()));
}

void DisplaySkills(CharData *ch, CharData *vict, const char *filter/* = nullptr*/) {
	int i = 0;
	std::string line;

	std::string out = "Вы владеете следующими умениями:\r\n";
	std::list<std::string> skills_names;

	const bool show_hidden = privilege::IsImmortal(vict);
	for (const auto &skill : MUD::Skills()) {
		const int rank = VisibleSkillRank(ch, skill, show_hidden);
		if (rank > 0)
		{
			// filter out skill that does not correspond to filter condition
			if (filter && nullptr == strstr(skill.GetName(), filter)) {
				continue;
			}
			auto skill_id = skill.GetId();
			switch (skill_id) {
				case ESkill::kWarcry:
				case ESkill::kTurnUndead:
					line = fmt::format("[-{}-] ", SkillChargesLeft(ch, skill_id));
					break;
				case ESkill::kFirstAid:
				case ESkill::kHangovering:
				case ESkill::kIdentify:
				case ESkill::kDisguise:
				case ESkill::kCourage:
				case ESkill::kJinx:
				case ESkill::kTownportal:
				case ESkill::kStun:
				case ESkill::kRepair:
					if (IsTimedBySkill(ch, skill_id) > 0)
						line = fmt::format("[{:3}] ", IsTimedBySkill(ch, skill_id));
					else
						line = "[-!-] ";
					break;
				default: line = "      ";
			}

			// Ширина колонки - в символах, а не в байтах (issue #3681).
			line += fmt::format("{:<23} {} ({}){} \r\n",
					skill.GetName(),
					how_good(rank, CalcSkillHardCap(ch, skill_id)),
					CalcSkillDisplayLimit(ch, skill_id),
					kColorNrm);
			skills_names.emplace_back(line);
			i++;
		}
	}

	if (!i) {
		out += (nullptr == filter) ? "Нет умений.\r\n" : "Нет умений, удовлетворяющих фильтру.\r\n";
	} else {
		// Сторож переполнения снят вместе с буфером: список умений растёт сам.
		for (const auto &skill_name : skills_names) {
			out += skill_name;
		}
	}
	SendMsgToChar(out, vict);

}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
