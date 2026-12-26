/* ************************************************************************
*  File: dg_db_scripts.cpp                                 Part of Bylins *
*                                                                         *
*  Usage: Contains routines to handle db functions for scripts and trigs  *
*                                                                         *
*  All rights reserved.  See license.doc for complete information.        *
*                                                                         *
*  Death's Gate MUD is based on CircleMUD, Copyright (C) 1993, 94.        *
*  CircleMUD is based on DikuMUD, Copyright (C) 1990, 1991.               *
*                                                                         *
*  $Author$                                                         *
*  $Date$                                           *
*  $Revision$                                                   *
************************************************************************ */
#include <fmt/format.h>

#include "dg_db_scripts.h"
#include "gameplay/mechanics/magic_item.h"

#include "engine/db/obj_prototypes.h"
#include "dg_scripts.h"
#include "engine/entities/char_data.h"
#include "dg_event.h"
#include "gameplay/magic/magic.h"
#include "gameplay/magic/magic_temp_spells.h"
#include "engine/db/global_objects.h"
#include "trigger_indenter.h"

#include <algorithm>
#include <charconv>
#include <stack>
#include <string_view>

//External functions
extern void ExtractTrigger(Trigger *trig);

//внум_триггера : [внум_триггера_который_прикрепил_данный тригер : [перечисление к чему прикрепленно (внумы объектов/мобов/комнат)]]
trigger_to_owners_map_t owner_trig;

extern int top_of_trigt;

extern IndexData *mob_index;

namespace {

constexpr std::string_view kSpaces = " \t";
constexpr std::string_view kLoadCommands[] = {"%load%", "oload", "mload", "wload", "load"};
constexpr std::string_view kObjArgument = "obj";

std::string_view SkipSpaces(std::string_view text) {
	const auto pos = text.find_first_not_of(kSpaces);
	return pos == std::string_view::npos ? std::string_view{} : text.substr(pos);
}

std::string_view FirstWord(std::string_view text) {
	return text.substr(0, text.find_first_of(kSpaces));
}

// utils::IsAbbr() для string_view: непустое сокращение слова без учета регистра.
bool IsAbbrOf(std::string_view abbr, std::string_view word) {
	if (abbr.empty() || abbr.size() > word.size()) {
		return false;
	}

	for (std::size_t i = 0; i < abbr.size(); ++i) {
		if (LOWER(abbr[i]) != LOWER(word[i])) {
			return false;
		}
	}

	return true;
}

bool IsSameWord(std::string_view lhs, std::string_view rhs) {
	return lhs.size() == rhs.size() && IsAbbrOf(lhs, rhs);
}

// Разбирает строку скрипта вида "<load|oload|mload|wload|%load%> obj <внум>".
bool ParseObjLoadCommand(std::string_view line, ObjVnum &obj_vnum) {
	line = SkipSpaces(line);
	const auto command = FirstWord(line);
	if (std::none_of(std::begin(kLoadCommands), std::end(kLoadCommands),
					 [command](const auto load_command) { return IsSameWord(command, load_command); })) {
		return false;
	}

	// Аргументы сверяем так же, как рантайм в do_dgoload()/do_mload():
	// IsAbbr(arg, "obj") -- без учета регистра и с сокращениями ("o", "ob", "obj"),
	// внум -- строго число (иначе рантайм ругнется на синтаксис и ничего не загрузит).
	line = SkipSpaces(line.substr(command.size()));
	const auto argument = FirstWord(line);
	if (!IsAbbrOf(argument, kObjArgument)) {
		return false;
	}

	const auto number = FirstWord(SkipSpaces(line.substr(argument.size())));
	if (number.empty() || number.front() == '-') {
		return false;
	}

	const auto number_end = number.data() + number.size();
	const auto parsed = std::from_chars(number.data(), number_end, obj_vnum);

	return parsed.ec == std::errc() && parsed.ptr == number_end;
}

} // namespace

// Индекс "внум предмета -> триггеры, грузящие этот предмет" для команды 'vnum trig'.
// Строится при загрузке мира -- одинаково для всех форматов (YAML/SQLite/Legacy).
void IndexTriggerObjLoads(TrgVnum trig_vnum, const Trigger *trig) {
	if (!trig->cmdlist) {
		return;
	}

	for (auto cmd = *trig->cmdlist; cmd; cmd = cmd->next) {
		ObjVnum obj_vnum = 0;
		if (!ParseObjLoadCommand(cmd->cmd, obj_vnum)) {
			continue;
		}

		auto &triggers = obj2triggers[obj_vnum];
		if (std::find(triggers.begin(), triggers.end(), trig_vnum) == triggers.end()) {
			triggers.push_back(trig_vnum);
		}
	}
}

// То же, но с предварительной чисткой старых записей триггера: скрипт мог
// перестать грузить предмет, который грузил до правки в trigedit.
void ReindexTriggerObjLoads(TrgVnum trig_vnum, const Trigger *trig) {
	for (auto it = obj2triggers.begin(); it != obj2triggers.end();) {
		it->second.remove(trig_vnum);
		if (it->second.empty()) {
			it = obj2triggers.erase(it);
		} else {
			++it;
		}
	}

	IndexTriggerObjLoads(trig_vnum, trig);
}

// TODO: Get rid of me
char *dirty_indent_trigger(char *cmd, int *level) {
	thread_local std::stack<std::string> indent_stack;

	*level = std::max(0, *level);
	if (*level == 0) {
		std::stack<std::string> empty_stack;
		indent_stack.swap(empty_stack);
	}

	// уровни вложения
	int currlev, nextlev;
	currlev = nextlev = *level;

	if (!cmd) {
		return cmd;
	}

	// Удаляем впереди идущие пробелы.
	char *ptr = cmd;
	skip_spaces(&ptr);

	// ptr содержит строку без первых пробелов.
	if (utils::IsAbbr("case ", ptr) || utils::IsAbbr("default", ptr)) {
		// последовательные case (или default после case) без break
		if (!indent_stack.empty()
			&& utils::IsAbbr("case ", indent_stack.top().c_str())) {
			--currlev;
		} else {
			indent_stack.push(ptr);
		}
		nextlev = currlev + 1;
	} else if (utils::IsAbbr("if ", ptr) || utils::IsAbbr("while ", ptr)
		|| utils::IsAbbr("foreach ", ptr) || utils::IsAbbr("switch ", ptr)) {
		++nextlev;
		indent_stack.push(ptr);
	} else if (utils::IsAbbr("elseif ", ptr) || utils::IsAbbr("else", ptr)) {
		--currlev;
	} else if (utils::IsAbbr("break", ptr) || utils::IsAbbr("end", ptr)
		|| utils::IsAbbr("done", ptr)) {
		// в switch завершающий break можно опускать и сразу писать done|end
		if ((utils::IsAbbr("done", ptr) || utils::IsAbbr("end", ptr))
			&& !indent_stack.empty()
			&& (utils::IsAbbr("case ", indent_stack.top().c_str())
				|| utils::IsAbbr("default", indent_stack.top().c_str()))) {
			--currlev;
			--nextlev;
			indent_stack.pop();
		}
		if (!indent_stack.empty()) {
			indent_stack.pop();
		}
		--nextlev;
		--currlev;
	}

	if (nextlev < 0) nextlev = 0;
	if (currlev < 0) currlev = 0;

	// Вставляем дополнительные пробелы

	char *tmp = (char *) malloc(currlev * 2 + 1);
	memset(tmp, 0x20, currlev * 2);
	tmp[currlev * 2] = '\0';

	tmp = str_add(tmp, ptr);

	cmd = (char *) realloc(cmd, strlen(tmp) + 1);
	cmd = strcpy(cmd, tmp);

	free(tmp);

	*level = nextlev;
	return cmd;
}

void indent_trigger(std::string &cmd, int *level) {
	thread_local TriggerIndenter indenter;
	char *cmd_copy = str_dup(cmd.c_str());;
	cmd_copy = indenter.indent(cmd_copy, level);
	cmd = cmd_copy;
	free(cmd_copy);
}

/*
 * create a new trigger from a prototype.
 * nr is the real number of the trigger.
 */
Trigger *read_trigger(int nr) {
	IndexData *index;
	if (nr >= top_of_trigt || nr == -1) {
		return nullptr;
	}

	if ((index = trig_index[nr]) == nullptr) {
		return nullptr;
	}

	Trigger *trig = new Trigger(*index->proto);
	index->total_online++;

	return trig;
}

// vnum_owner - триг, который приаттачил данный триг
// vnum_trig - внум приатаченного трига
// vnum - к кому приатачился триг
void add_trig_to_owner(int vnum_owner, int vnum_trig, int vnum) {
		const auto &vnum_list = owner_trig[vnum_trig][vnum_owner];

		if (vnum_list.find(vnum) == vnum_list.end()) {
			owner_trig[vnum_trig][vnum_owner].insert(vnum);
		}
}

void dg_obj_trigger(char *line, size_t line_size, ObjData *obj) {
	char junk[8];
	int vnum, rnum, count;

	count = sscanf(line, "%s %d", junk, &vnum);

	if (count != 2)    // should do a better job of making this message
	{
		log("SYSERR: Error assigning trigger!");
		return;
	}

	rnum = GetTriggerRnum(vnum);
	if (rnum < 0) {
		snprintf(line, line_size, "SYSERR: Trigger vnum #%d asked for but non-existant for obj vnum %d!", vnum, GET_OBJ_VNUM(obj));
		log("%s", line);
		return;
	}
	add_trig_to_owner(-1, vnum, GET_OBJ_VNUM(obj));

	obj->add_proto_script(vnum);
}

extern CharData *mob_proto;

void AttachProtoTriggerToObj(ObjData *obj, int trigger_vnum) {
	char buf[256];
	const int rnum = GetTriggerRnum(trigger_vnum);
	if (rnum == -1) {
		snprintf(buf, sizeof(buf), "SYSERR: trigger #%d non-existent, for obj #%d", trigger_vnum, obj->get_vnum());
		log("%s", buf);
		return;
	}
	if (trig_index[rnum]->proto->get_attach_type() != OBJ_TRIGGER) {
		snprintf(buf, sizeof(buf), "SYSERR: trigger #%d has wrong attach_type: %d, for obj #%d",
				trigger_vnum,
				static_cast<int>(trig_index[rnum]->proto->get_attach_type()),
				obj->get_vnum());
		mudlog(buf, BRF, kLvlBuilder, ERRLOG, true);
		return;
	}
	auto trig = read_trigger(rnum);
	if (add_trigger(obj->get_script().get(), trig, -1)) {
		if (owner_trig.find(trigger_vnum) == owner_trig.end()) {
			owner_to_triggers_map_t tmp_map;
			owner_trig.emplace(trigger_vnum, tmp_map);
		}
		add_trig_to_owner(-1, trigger_vnum, GET_OBJ_VNUM(obj));
		if (IS_SET(GET_TRIG_TYPE(trig), OTRIG_TIMECHANGE)) {
			timechange_register_obj(obj);
		}
	} else {
		ExtractTrigger(trig);
	}
}

void assign_triggers(void *i, int type) {
	CharData *mob;
	ObjData *obj;
	RoomData *room;
	int rnum;
	char buf[256];

	switch (type) {
		case MOB_TRIGGER: mob = (CharData *) i;
			for (const auto trigger_vnum : *mob_proto[mob->get_rnum()].proto_script) {
				rnum = GetTriggerRnum(trigger_vnum);
				if (rnum == -1) {
					const auto rnum = mob->get_rnum();
					snprintf(buf, sizeof(buf), "SYSERR: trigger #%d non-existent, for mob #%d", trigger_vnum, mob_index[rnum].vnum);
					log("%s", buf);
				} else {
					if (trig_index[rnum]->proto->get_attach_type() != MOB_TRIGGER) {
						snprintf(buf, sizeof(buf), "SYSERR: trigger #%d has wrong attach_type: %d, for mob #%d",
								trigger_vnum,
								trig_index[rnum]->proto->get_attach_type(),
								mob_index[mob->get_rnum()].vnum);
						mudlog(buf, BRF, kLvlBuilder, SYSLOG, true);
					} else {
						auto trig = read_trigger(rnum);
						if (add_trigger(SCRIPT(mob).get(), trig, -1)) {
							if (owner_trig.find(trigger_vnum) == owner_trig.end()) {
								owner_to_triggers_map_t tmp_map;
								owner_trig.emplace(trigger_vnum, tmp_map);
							}
							add_trig_to_owner(-1, trigger_vnum, GET_MOB_VNUM(mob));
							if (IS_SET(GET_TRIG_TYPE(trig), MTRIG_TIMECHANGE)) {
								timechange_register_mob(mob);
							}
							character_list.update_random_trigger_mob(mob);
						} else {
							ExtractTrigger(trig);
						}
					}
				}
			}
			break;

		case OBJ_TRIGGER: obj = (ObjData *) i;
			for (const auto trigger_vnum : obj_proto.proto_script(obj->get_rnum())) {
				AttachProtoTriggerToObj(obj, trigger_vnum);
			}
			break;

		case WLD_TRIGGER: room = (RoomData *) i;
			for (const auto trigger_vnum : *room->proto_script) {
				rnum = GetTriggerRnum(trigger_vnum);
				if (rnum == -1) {
					snprintf(buf, sizeof(buf), "SYSERR: trigger #%d non-existant, for room #%d",
							trigger_vnum, room->vnum);
					log("%s", buf);
				} else {
					if (trig_index[rnum]->proto->get_attach_type() != WLD_TRIGGER) {
						snprintf(buf, sizeof(buf), "SYSERR: trigger #%d has wrong attach_type: %d, for room #%d",
								trigger_vnum, static_cast<int>(trig_index[rnum]->proto->get_attach_type()),
								room->vnum);
						mudlog(buf, BRF, kLvlBuilder, ERRLOG, true);
					} else {
						auto trig = read_trigger(rnum);
						if (add_trigger(SCRIPT(room).get(), trig, -1)) {
							if (owner_trig.find(trigger_vnum) == owner_trig.end()) {
								owner_to_triggers_map_t tmp_map;
								owner_trig.emplace(trigger_vnum, tmp_map);
							}
							add_trig_to_owner(-1, trigger_vnum, room->vnum);
							if (IS_SET(GET_TRIG_TYPE(trig), WTRIG_TIMECHANGE)) {
								timechange_register_room(room);
							}
						} else {
							ExtractTrigger(trig);
						}
					}
				}
			}
			break;

		default: log("SYSERR: unknown type for assign_triggers()");
			break;
	}
}

void trg_featturn(CharData *ch, EFeat feat_id, int featdiff, int vnum) {
	const char *feat_name = MUD::Feat(feat_id).GetCName();
	if (ch->HaveFeat(feat_id)) {
		if (featdiff) {
			// Раньше выходили молча: ни игроку, ни в лог. Со стороны это выглядело как
			// неработающая команда, и разбираться приходилось чтением кода.
			SendMsgToChar(fmt::format("Вы уже владеете способностью '{}'.\r\n", feat_name), ch);
			log("featturn: %s уже владеет способностью '%s', триггер #%d",
				GET_NAME(ch), feat_name, vnum);
			return;
		} else {
			SendMsgToChar(fmt::format("Вы утратили способность '{}'.\r\n", feat_name), ch);
			log("Remove %s to %s (trigfeatturn) trigvnum %d", feat_name, GET_NAME(ch), vnum);
			ch->UnsetFeat(feat_id);
		}
	} else {
		if (featdiff) {
			if (MUD::Class(ch->GetClass()).feats.IsAvailable(feat_id)) {
				SendMsgToChar(fmt::format("Вы обрели способность '{}'.\r\n", feat_name), ch);
				log("Add %s to %s (trigfeatturn) trigvnum %d", feat_name, GET_NAME(ch), vnum);
				ch->SetFeat(feat_id);
			} else {
				// Второй тихий случай: способность не положена классу. Для билдера он
				// выглядел точно так же -- команда есть, эффекта нет.
				SendMsgToChar(fmt::format("Способность '{}' недоступна вашему классу.\r\n", feat_name), ch);
				log("featturn: способность '%s' недоступна классу %s (%s), триггер #%d",
					feat_name, MUD::Class(ch->GetClass()).GetCName(), GET_NAME(ch), vnum);
			}
		};
	}
}

void trg_skillturn(CharData *ch, const ESkill skill_id, int skilldiff, int vnum) {
	const char *skill_name = MUD::Skill(skill_id).GetName();
	if (GetSkillBonus(ch, skill_id)) {
		if (skilldiff) {
			// Те же тихие выходы, что и у способностей, -- с тем же итогом для билдера.
			SendMsgToChar(ch, "Вы уже владеете умением '%s'.\r\n", skill_name);
			log("skillturn: %s уже владеет умением '%s', триггер #%d", GET_NAME(ch), skill_name, vnum);
			return;
		}
		SetSkill(ch, skill_id, 0);
		SendMsgToChar(ch, "Вас лишили умения '%s'.\r\n", skill_name);
		log("Remove %s from %s (trigskillturn)", skill_name, GET_NAME(ch));
	} else if (skilldiff) {
		if (MUD::Class(ch->GetClass()).skills[skill_id].IsAvailable()) {
			SetSkill(ch, skill_id, 5);
			SendMsgToChar(ch, "Вы изучили умение '%s'.\r\n", skill_name);
			log("Add %s to %s (trigskillturn) trigvnum %d", skill_name, GET_NAME(ch), vnum);
		} else {
			SendMsgToChar(ch, "Умение '%s' недоступно вашему классу.\r\n", skill_name);
			log("skillturn: умение '%s' недоступно классу %s (%s), триггер #%d",
				skill_name, MUD::Class(ch->GetClass()).GetCName(), GET_NAME(ch), vnum);
		}
	}
}

void AddSkill(CharData *ch, const ESkill skillnum, int skilldiff, int vnum) {
	int skill = GetSkillBonus(ch, skillnum);

	SetSkill(ch, skillnum, std::clamp(skill + skilldiff, 1, MUD::Skill(skillnum).cap));
	log("Add skill %s for char %s, skilldif %d, room %d, trigger %d, line %d", 
			MUD::Skill(skillnum).GetName(), GET_NAME(ch), skilldiff, GET_ROOM_VNUM(ch->in_room), vnum, last_trig_line_num);
	if (skill > GetSkillBonus(ch, skillnum)) {
		SendMsgToChar(ch, "Ваше умение '%s' понизилось.\r\n", MUD::Skill(skillnum).GetName());
		log("Decrease %s to %s from %d to %d (diff %d)(trigskilladd) trigvnum %d",
			MUD::Skill(skillnum).GetName(), GET_NAME(ch), skill,
			GetSkillBonus(ch, skillnum), skilldiff, vnum);
	} else if (skill < GetSkillBonus(ch, skillnum)) {
		SendMsgToChar(ch, "Вы повысили свое умение '%s'.\r\n", MUD::Skill(skillnum).GetName());
		log("Raise %s to %s from %d to %d (diff %d)(trigskilladd) trigvnum %d",
			MUD::Skill(skillnum).GetName(), GET_NAME(ch), skill,
			GetSkillBonus(ch, skillnum), skilldiff, vnum);
	} else {
		SendMsgToChar(ch, "Ваше умение '%s' не изменилось.\r\n", MUD::Skill(skillnum).GetName());
		log("Unchanged %s to %s from %d to %d (diff %d)(trigskilladd) trigvnum %d",
			MUD::Skill(skillnum).GetName(), GET_NAME(ch), skill,
			GetSkillBonus(ch, skillnum), skilldiff, vnum);
	}
}

void trg_spellturn(CharData *ch, ESpell spell_id, int spelldiff, int vnum) {
	int spell = GET_SPELL_TYPE(ch, spell_id);

	if (!CanGetSpell(ch, spell_id)) {
		// Молчало для игрока, а в логе стояло невнятное "Error trying to add".
		SendMsgToChar(ch, "Заклинание '%s' вам сейчас недоступно.\r\n", MUD::Spell(spell_id).GetCName());
		log("spellturn: заклинание '%s' недоступно %s (класс, уровень или реморт), триггер #%d",
			MUD::Spell(spell_id).GetCName(), GET_NAME(ch), vnum);
		return;
	}

	if (spell & ESpellType::kKnow) {
		if (spelldiff) {
			SendMsgToChar(ch, "Вы уже знаете заклинание '%s'.\r\n", MUD::Spell(spell_id).GetCName());
			log("spellturn: %s уже знает заклинание '%s', триггер #%d",
				GET_NAME(ch), MUD::Spell(spell_id).GetCName(), vnum);
			return;
		}

		REMOVE_BIT(GET_SPELL_TYPE(ch, spell_id), ESpellType::kKnow);
		if (!IS_SET(GET_SPELL_TYPE(ch, spell_id), ESpellType::kTemp))
			GET_SPELL_MEM(ch, spell_id) = 0;
		SendMsgToChar(ch, "Вы начисто забыли заклинание '%s'.\r\n", MUD::Spell(spell_id).GetCName());
		log("Remove %s from %s (trigspell) trigvnum %d", MUD::Spell(spell_id).GetCName(), GET_NAME(ch), vnum);
	} else if (spelldiff) {
		SET_BIT(GET_SPELL_TYPE(ch, spell_id), ESpellType::kKnow);
		SendMsgToChar(ch, "Вы постигли заклинание '%s'.\r\n", MUD::Spell(spell_id).GetCName());
		log("Add %s to %s (trigspell) trigvnum %d", MUD::Spell(spell_id).GetCName(), GET_NAME(ch), vnum);
	}
}

void trg_spellturntemp(CharData *ch, ESpell spell_id, int spelldiff, int vnum) {
	if (!CanGetSpell(ch, spell_id)) {
		SendMsgToChar(ch, "Заклинание '%s' вам сейчас недоступно.\r\n", MUD::Spell(spell_id).GetCName());
		log("spellturntemp: заклинание '%s' недоступно %s (класс, уровень или реморт), триггер #%d",
			MUD::Spell(spell_id).GetCName(), GET_NAME(ch), vnum);
		return;
	}

	temporary_spells::AddSpell(ch, spell_id, time(nullptr), spelldiff);
	SendMsgToChar(ch, "Вы дополнительно можете использовать заклинание '%s' некоторое время.\r\n",
				  MUD::Spell(spell_id).GetCName());
	log("Add %s for %d seconds to %s (trigspelltemp) trigvnum %d",
		MUD::Spell(spell_id).GetCName(), spelldiff, GET_NAME(ch), vnum);
}

void trg_spelladd(CharData *ch, ESpell spell_id, int spelldiff, int vnum) {
	int spell = GET_SPELL_MEM(ch, spell_id);
	GET_SPELL_MEM(ch, spell_id) = std::max(0, MIN(spell + spelldiff, 50));

	if (spell > GET_SPELL_MEM(ch, spell_id)) {
		std::string msg;
		if (GET_SPELL_MEM(ch, spell_id)) {
			log("Remove custom spell %s to %s (trigspell) trigvnum %d",
				MUD::Spell(spell_id).GetCName(), GET_NAME(ch), vnum);
			msg = fmt::format("Вы забыли часть заклинаний '{}'.\r\n", MUD::Spell(spell_id).GetCName());
		} else {
			msg = fmt::format("Вы забыли все заклинания '{}'.\r\n", MUD::Spell(spell_id).GetCName());
			log("Remove all spells %s to %s (trigspell) trigvnum %d",
				MUD::Spell(spell_id).GetCName(), GET_NAME(ch), vnum);
		}
		SendMsgToChar(msg, ch);
	} else if (spell < GET_SPELL_MEM(ch, spell_id)) {
		SendMsgToChar(ch, "Вы выучили несколько заклинаний '%s'.\r\n", MUD::Spell(spell_id).GetCName());
		log("Add %s to %s (trigspell) trigvnum %d", MUD::Spell(spell_id).GetCName(), GET_NAME(ch), vnum);
	} else {
		// Ноль в аргументе или упёрлись в предел (0 снизу, 50 сверху). У умений про это
		// говорят ("не изменилось"), у заклинаний молчали.
		SendMsgToChar(ch, "Число заученных заклинаний '%s' не изменилось.\r\n",
					  MUD::Spell(spell_id).GetCName());
		log("spelladd: число заклинаний '%s' у %s не изменилось (осталось %d), триггер #%d",
			MUD::Spell(spell_id).GetCName(), GET_NAME(ch), GET_SPELL_MEM(ch, spell_id), vnum);
	}
}

void trg_spellitem(CharData *ch, ESpell spell_id, int spelldiff, ESpellType spell_type) {
	char type[kMaxStringLength];

	if ((spelldiff && IS_SET(GET_SPELL_TYPE(ch, spell_id), spell_type)) ||
		(!spelldiff && !IS_SET(GET_SPELL_TYPE(ch, spell_id), spell_type))) {
		// Состояние уже такое, какое просят. Раньше выходили молча -- со стороны это
		// неотличимо от неработающей команды.
		log("spellitem: умение с заклинанием '%s' у %s уже %s",
			MUD::Spell(spell_id).GetCName(), GET_NAME(ch), spelldiff ? "есть" : "снято");
		return;
	}
	if (!spelldiff) {
		REMOVE_BIT(GET_SPELL_TYPE(ch, spell_id), spell_type);
		switch (spell_type) {
			case ESpellType::kScrollCast: strcpy(type, "создания свитка");
				break;
			case ESpellType::kPotionCast: strcpy(type, "приготовления напитка");
				break;
			case ESpellType::kWandCast: strcpy(type, "изготовления посоха");
				break;
			case ESpellType::kItemCast: strcpy(type, "предметной магии");
				break;
			case ESpellType::kRunes: strcpy(type, "использования рун");
				break;
			default: break;
		};
		std::stringstream buffer;
		buffer << "Вы утратили умение " << type << " '" << MUD::Spell(spell_id).GetName() << "'";
		SendMsgToChar(buffer.str(), ch);

	} else {
		SET_BIT(GET_SPELL_TYPE(ch, spell_id), spell_type);
		switch (spell_type) {
			case ESpellType::kScrollCast:
				if (!GetSkill(ch, ESkill::kCreateScroll))
					SetSkill(ch, ESkill::kCreateScroll, 5);
				strcpy(type, "создания свитка");
				break;
			case ESpellType::kPotionCast:
				if (!GetSkill(ch, ESkill::kCreatePotion))
					SetSkill(ch, ESkill::kCreatePotion, 5);
				strcpy(type, "приготовления напитка");
				break;
			case ESpellType::kWandCast:
				if (!GetSkill(ch, ESkill::kCreateWand))
					SetSkill(ch, ESkill::kCreateWand, 5);
				strcpy(type, "изготовления посоха");
				break;
			case ESpellType::kItemCast: strcpy(type, "предметной магии");
				break;
			case ESpellType::kRunes: strcpy(type, "использования рун");
				break;
			default: break;
		}
		std::stringstream buffer;
		buffer << "Вы приобрели умение " << type << " '" << MUD::Spell(spell_id).GetName() << "'";
		SendMsgToChar(buffer.str(), ch);
		CheckRecipeItems(ch, spell_id, spell_type, true);
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
