/*
 \authors Created by Sventovit
 \date 26.02.2022.
 \brief Команды "счет"
 \details Команды "счет" - основная статистика персонажа игрока. Включает краткий счет, счет все и вариант для
 слабовидящих.
 */

#include "utils/native_text.h"
#include "engine/ui/color.h"
#include "gameplay/mechanics/antisaving.h"
#include "gameplay/mechanics/saving.h"   // IsItemSavingDiminished: цвет срезанного спаса
#include "gameplay/affects/affect_messages.h"
#include "utils/utils_string.h"
#include "gameplay/core/experience.h"
#include "gameplay/mechanics/condition.h"
#include "administration/privilege.h"
#include "gameplay/economics/currencies.h"
#include "engine/db/global_objects.h"
#include "utils/grammar/declensions.h"
#include "gameplay/mechanics/mount.h"
#include "gameplay/communication/mail.h"
#include "gameplay/communication/parcel.h"
#include "engine/entities/char_data.h"
#include "engine/entities/char_player.h"
#include "gameplay/mechanics/player_races.h"
#include "gameplay/fight/fight_hit.h"
#include "gameplay/mechanics/bonus.h"
#include "gameplay/mechanics/glory.h"
#include "gameplay/mechanics/glory_const.h"
#include "gameplay/mechanics/liquid.h"
#include "engine/db/global_objects.h"
#include "gameplay/magic/magic.h"
#include "gameplay/mechanics/weather.h"
#include "gameplay/classes/pc_classes.h"
#include "gameplay/core/game_limits.h"
#include "gameplay/core/base_stats.h"
#include "gameplay/mechanics/groups.h"
#include "gameplay/core/remort.h"

#include <cmath>
#include <fmt/format.h>

void PrintScoreBase(CharData *ch);
void PrintScoreList(CharData *ch);
void PrintScoreAll(CharData *ch);
void PrintRentableInfo(CharData *ch, std::ostringstream &out);
std::string GetPositionStr(CharData *ch);
std::string_view GetShortPositionStr(CharData *ch);
int CalcHitroll(CharData *ch);

#include "gameplay/mechanics/initiative.h"
#include "gameplay/mechanics/resist.h"
#include "gameplay/mechanics/luck.h"

void GetClassWeaponMod(ECharClass class_id, ESkill skill, int *damroll, int *hitroll);

const char *ac_text[] =
	{
		"&WВы защищены как БОГ",    //  -30
		"&WВы защищены как БОГ",    //  -29
		"&WВы защищены как БОГ",    //  -28
		"&gВы защищены почти как БОГ",    //  -27
		"&gВы защищены почти как БОГ",    //  -26
		"&gВы защищены почти как БОГ",    //  -25
		"&gНаилучшая защита",    //  -24
		"&gНаилучшая защита",    //  -23
		"&gНаилучшая защита",    //  -22
		"&gВеликолепная защита",    //  -21
		"&gВеликолепная защита",    //  -20
		"&gВеликолепная защита",    //  -19
		"&gОтличная защита",    //  -18
		"&gОтличная защита",    //  -17
		"&gОтличная защита",    //  -16
		"&GОчень хорошая защита",    //  -15
		"&GОчень хорошая защита",    //  -14
		"&GОчень хорошая защита",    //  -13
		"&GВесьма хорошая защита",    //  -12
		"&GВесьма хорошая защита",    //  -11
		"&GВесьма хорошая защита",    //  -10
		"&GХорошая защита",    //   -9
		"&GХорошая защита",    //   -8
		"&GХорошая защита",    //   -7
		"&GНеплохая защита",    //   -6
		"&GНеплохая защита",    //   -5
		"&GНеплохая защита",    //   -4
		"&YЗащита чуть выше среднего",    //   -3
		"&YЗащита чуть выше среднего",    //   -2
		"&YЗащита чуть выше среднего",    //   -1
		"&YСредняя защита",    //    0
		"&YЗащита чуть ниже среднего",
		"&YСлабая защита",
		"&RСлабая защита",
		"&RОчень слабая защита",
		"&RВы немного защищены",    // 5
		"&RВы совсем немного защищены",
		"&rВы чуть-чуть защищены",
		"&rВы легко уязвимы",
		"&rВы почти полностью уязвимы",
		"&rВы полностью уязвимы",    // 10
	};

void DoScore(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/) {
	skip_spaces(&argument);

	if (ch->IsNpc())
		return;

	if (utils::IsAbbr(argument, "все") || utils::IsAbbr(argument, "all")) {
		PrintScoreAll(ch);
		return;
	} else if (utils::IsAbbr(argument, "список") || utils::IsAbbr(argument, "list")) {
		PrintScoreList(ch);
		return;
	} else {
		PrintScoreBase(ch);
	}
}

void PrintBonusStateInfo(CharData *ch, std::ostringstream &out);

// \todo Переписать на вывод в поток с использованием общих со "счет все" функций
void PrintScoreList(CharData *ch) {
	// Раса и религия стоят в середине фразы, поэтому первая буква строчная -- как и раньше,
	// понижается ровно она одна (copy_lower_char работает с одним символом).
	auto lower_first = [](std::string word) {
		if (!word.empty()) {
			char lowered[8] = {};
			const std::size_t bytes = native_text::copy_lower_char(word.c_str(), lowered);
			word.replace(0, native_text::char_bytes(word.c_str()), lowered, bytes);
		}
		return word;
	};
	const std::string race = lower_first(MUD::RaceMessages().GetMessage(GET_RACE(ch), ch->get_sex()));
	const std::string religion = lower_first(religion_name[GET_RELIGION(ch)][static_cast<int>(ch->get_sex())]);
	SendMsgToChar(fmt::format("Вы {}, {}, {}, {}, уровень {}, перевоплощений {}.\r\n",
							  ch->get_name(), race, MUD::Class(ch->GetClass()).GetCName(), religion,
							  GetRealLevel(ch), remort::GetRealRemort(ch)), ch);
	SendMsgToChar(ch, "Ваш возраст: %d, размер: %d(%d), рост: %d(%d), вес %d(%d).\r\n",
				  CalcCharAge(ch)->year,
				  GET_SIZE(ch), GET_REAL_SIZE(ch),
				  GET_HEIGHT(ch), GET_REAL_HEIGHT(ch),
				  GET_WEIGHT(ch), GET_REAL_WEIGHT(ch));
	SendMsgToChar(ch, "Вы можете выдержать %d(%d) %s повреждений, и пройти %d(%d) %s по ровной местности.\r\n",
				  ch->get_hit(), ch->get_real_max_hit(), grammar::GetDeclensionInNumber(ch->get_hit(), grammar::EWhat::kOneU),
				  ch->get_move(), ch->get_real_max_move(), grammar::GetDeclensionInNumber(ch->get_move(), grammar::EWhat::kMoveU));
	if (IS_MANA_CASTER(ch)) {
		SendMsgToChar(ch, "Ваша магическая энергия %d(%d) и вы восстанавливаете %d в сек.\r\n",
					  ch->mem_queue.stored, Mana(GetRealWis(ch)), CalcManaGain(ch));
	}
	SendMsgToChar(ch, "Ваша сила: %d(%d), ловкость: %d(%d), телосложение: %d(%d), ум: %d(%d), мудрость: %d(%d), обаяние: %d(%d).\r\n",
				  ch->get_str(), GetRealStr(ch),
				  ch->get_dex(), GetRealDex(ch),
				  ch->get_con(), GetRealCon(ch),
				  ch->get_int(), GetRealInt(ch),
				  ch->get_wis(), GetRealWis(ch),
				  ch->get_cha(), GetRealCha(ch));

	HitData hit_params;
	hit_params.weapon = fight::kMainHand;
	hit_params.skill_num = ESkill::kAny; 
	hit_params.Init(ch, ch);
	bool need_dice = false;
	int max_dam = hit_params.CalcDmg(ch, need_dice); // без кубиков

	SendMsgToChar(ch, "Попадание: %d, повреждение: %d, запоминание: %d, успех колдовства: %d, удача: %d, инициатива: %d.\r\n",
				  CalcHitroll(ch),
				  max_dam,
				  int(GET_MANAREG(ch) * condition::GetCondPenalty(ch, condition::kCast)),
				  antisaving::CalcAntiSavings(ch),
				  luck::Value(ch),
				  calc_initiative(ch, false));
	SendMsgToChar(ch, "Бонусы в процентах: магический урон: %d, физический урон: %d, опыт: %d\r\n",
				  ch->add_abils.percent_spellpower_add,
				  ch->add_abils.percent_physdam_add,
				  ch->add_abils.percent_exp_add);
	SendMsgToChar(ch, "Сопротивление: огню: %d, воздуху: %d, воде: %d, земле: %d, тьме: %d, живучесть: %d, разум: %d, иммунитет: %d.\r\n",
				  CapResist(ch, GET_RESIST(ch, EResist::kFire)),
				  CapResist(ch, GET_RESIST(ch, EResist::kAir)),
				  CapResist(ch, GET_RESIST(ch, EResist::kWater)),
				  CapResist(ch, GET_RESIST(ch, EResist::kEarth)),
				  CapResist(ch, GET_RESIST(ch, EResist::kDark)),
				  CapResist(ch, GET_RESIST(ch, EResist::kVitality)),
				  CapResist(ch, GET_RESIST(ch, EResist::kMind)),
				  CapResist(ch, GET_RESIST(ch, EResist::kImmunity)));
	SendMsgToChar(ch, "Спас броски: воля: %d, здоровье: %d, стойкость: %d, реакция: %d, маг.резист: %d, физ.резист %d, отчар.резист: %d.\r\n",
			-CalcSaving(ch, ch, ESaving::kWill, false),
			-CalcSaving(ch, ch, ESaving::kCritical, false),
			-CalcSaving(ch, ch, ESaving::kStability, false),
			-CalcSaving(ch, ch, ESaving::kReflex, false),
			GET_MR(ch),
			GET_PR(ch),
			GET_AR(ch));
	SendMsgToChar(ch, "Восстановление: жизни: +%d%% (+%d), сил: +%d%% (+%d).\r\n",
				  ch->get_hitreg(),
				  hit_gain(ch),
				  ch->get_movereg(),
				  move_gain(ch));
	int ac = CalcBaseAc(ch) / 10;
	if (ac < 5) {
		const int mod = (1 - condition::GetCondPenalty(ch, condition::kAc)) * 40;
		ac = ac + mod > 5 ? 5 : ac + mod;
	}
	SendMsgToChar(ch, "Броня: %d, защита: %d, поглощение %d.\r\n",
				  GET_ARMOUR(ch),
				  ac,
				  GET_ABSORBE(ch));
	SendMsgToChar(ch, "Вы имеете на руках: %ld %s, на счету %ld %s, опыт: %ld, ДСУ: %ld.\r\n",
				  currencies::GetHand(*ch, currencies::kGold),
				  MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(currencies::GetHand(*ch, currencies::kGold)).c_str(),
				  currencies::GetBank(*ch, currencies::kGold),
				  MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(currencies::GetBank(*ch, currencies::kGold)).c_str(),
				  ch->get_exp(),
				  privilege::IsImmortal(ch) ? 1 : experience::GetExpUntilNextLvl(ch, GetRealLevel(ch) + 1) - ch->get_exp());
	if (!mount::IsOnHorse(ch))
		SendMsgToChar("Ваша позиция: " + GetPositionStr(ch), ch);
	else
		SendMsgToChar(ch, "Ваша позиция: Вы верхом на %s.\r\n", GET_PAD(mount::GetHorse(ch), 5));
	if (ch->IsFlagged(EPrf::KSummonable))
		SendMsgToChar(ch, "Вы можете быть призваны.\r\n");
	else
		SendMsgToChar(ch, "Вы защищены от призыва.\r\n");
	SendMsgToChar(ch, "Голоден: %s, жажда: %s.\r\n", (GET_COND(ch, condition::kFull) > kNormCondition)? "да" : "нет", condition::GetCondAboveNorm(ch, condition::kThirst)? "да" : "нет");
	//Напоминаем о метке, если она есть.
	RoomData *label_room = room_affects::FindAffectedRoomByCasterID(ch->get_uid(), room_affects::ERoomAffect::kRuneLabel);
	if (label_room) {
		const int timer_room_label = room_affects::GetUniqueAffectDuration(ch->get_uid(), room_affects::ERoomAffect::kRuneLabel);
		if (timer_room_label > 0) {
			const int hours = (timer_room_label + 1) / kSecsPerMudHour;
			const std::string left = hours
				? fmt::format("{} {}.", hours + 1,
							  grammar::GetDeclensionInNumber(hours + 1, grammar::EWhat::kHour))
				: std::string("менее часа.");
			SendMsgToChar(fmt::format("Вы поставили рунную метку в комнате: '{}', она продержится еще {}\r\n",
									  label_room->name, left), ch);
		}
	}
	if (!(ch)->player_specials->saved.NameGod && GetRealLevel(ch) <= kNameLevel) {
		SendMsgToChar(ch, "ВНИМАНИЕ! ваше имя не одобрил никто из богов!\r\n");
		SendMsgToChar(ch, "Cкоро вы прекратите получать опыт, обратитесь к богам для одобрения имени.\r\n");
	} else if (NAME_BAD(ch)) {
		SendMsgToChar(ch, "ВНИМАНИЕ! ваше имя запрещено богами. Очень скоро вы прекратите получать опыт.\r\n");
	}
	SendMsgToChar(fmt::format("Вы можете вступить в группу с максимальной разницей в {:2} {:<75.76}\r\n",
				  grouping[ch->GetClass()][static_cast<int>(remort::GetRealRemort(ch))],
				  
					  grammar::GetDeclensionInNumber(grouping[ch->GetClass()][static_cast<int>(remort::GetRealRemort(
						  ch))], grammar::EWhat::kLvl)
						  + std::string(" без потерь для опыта.")), ch);

	SendMsgToChar(ch, "Вы можете принять в группу максимум %d соратников.\r\n", group::max_group_size(ch));
	std::ostringstream out;
	out.str("");
	PrintRentableInfo(ch, out);
	PrintBonusStateInfo(ch, out);
	SendMsgToChar(out.str(), ch);
}

/*
 *  Функции для "счет все".
 */

const std::string &InfoStrPrefix(CharData *ch) {
	static const std::string cyan_star = fmt::format("{}*{}", kColorBoldCyn, kColorNrm);
	static const std::string space_str;
	if (ch->IsFlagged(EPrf::kBlindMode)) {
		return space_str;
	} else {
		return cyan_star;
	}
}

void PrintHorseInfo(CharData *ch, std::ostringstream &out) {
	if (mount::HasHorse(ch, false)) {
		if (mount::IsOnHorse(ch)) {
			out << InfoStrPrefix(ch) << "Вы верхом на " << GET_PAD(mount::GetHorse(ch), 5) << "." << "\r\n";
		} else {
			out << InfoStrPrefix(ch) << "У вас есть " << mount::GetHorse(ch)->get_name() << "." << "\r\n";
		}
	}
}

void PrintRuneLabelInfo(CharData *ch, std::ostringstream &out) {
	RoomData *label_room = room_affects::FindAffectedRoomByCasterID(ch->get_uid(), room_affects::ERoomAffect::kRuneLabel);
	if (label_room) {
		int timer_room_label = room_affects::GetUniqueAffectDuration(ch->get_uid(), room_affects::ERoomAffect::kRuneLabel);
		out << InfoStrPrefix(ch) << kColorBoldGrn << "Вы поставили рунную метку в комнате \'"
			<< label_room->name << "\' ";
		if (timer_room_label > 0) {
			out << "[продержится еще ";
			timer_room_label = (timer_room_label + 1) / kSecsPerMudHour + 1;
			if (timer_room_label > 0) {
				out << timer_room_label << " " << grammar::GetDeclensionInNumber(timer_room_label, grammar::EWhat::kHour) << "]." << "\r\n";
			} else {
				out << "менее часа]." << "\r\n";
			}
		}
		out << "\r\n";
	}
}

void PrintGloryInfo(CharData *ch, std::ostringstream &out) {
	auto glory = currencies::GetHand(*ch, currencies::kGlory);
	if (glory > 0) {
		out << InfoStrPrefix(ch) << "Вы заслужили "
			<< glory << " " << MUD::Currency(currencies::kGloryVnum).GetNameWithAmount(glory, grammar::ECase::kGen) << "." << "\r\n";
	}
}

void PrintNameStatusInfo(CharData *ch, std::ostringstream &out) {
	if (!(ch)->player_specials->saved.NameGod && GetRealLevel(ch) <= kNameLevel) {
		out << InfoStrPrefix(ch) << kColorBoldRed << "ВНИМАНИЕ! " << kColorNrm
			<< "ваше имя не одобрил никто из богов!" << "\r\n";
		out << InfoStrPrefix(ch) << kColorBoldRed << "ВНИМАНИЕ! " << kColorNrm
			<< "Cкоро вы прекратите получать опыт, обратитесь к богам для одобрения имени." << "\r\n";
	} else if (NAME_BAD(ch)) {
		out << InfoStrPrefix(ch) << kColorBoldRed << "ВНИМАНИЕ! " << kColorNrm
			<< "Ваше имя запрещено богами. Вы не можете получать опыт." << "\r\n";
	}
}

void PrintSummonableInfo(CharData *ch, std::ostringstream &out) {
	if (ch->IsFlagged(EPrf::KSummonable)) {
		out << InfoStrPrefix(ch) << kColorBoldYel << "Вы можете быть призваны." << kColorNrm << "\r\n";
	} else {
		out << InfoStrPrefix(ch) << "Вы защищены от призыва." << "\r\n";
	}
}

void PrintBonusStateInfo(CharData *ch, std::ostringstream &out) {
	if (Bonus::is_bonus_active()) {
		out << InfoStrPrefix(ch) << Bonus::active_bonus_as_string() << " "
			<< Bonus::time_to_bonus_end_as_string() << "\r\n";
	}
}

void PrintExpTaxInfo(CharData *ch, std::ostringstream &out) {
	if (GET_GOD_FLAG(ch, EGf::kRemort) && CLAN(ch)) {
		out << InfoStrPrefix(ch) << "Вы самоотверженно отдаете весь получаемый опыт своей дружине." << "\r\n";
	}
}

void PrintBlindModeInfo(CharData *ch, std::ostringstream &out) {
	if (ch->IsFlagged(EPrf::kBlindMode)) {
		out << InfoStrPrefix(ch) << "Режим слепого игрока включен." << "\r\n";
	}
}

void PrintGroupMembershipInfo(CharData *ch, std::ostringstream &out) {
	if (GetRealLevel(ch) < kLvlImmortal) {
		out << InfoStrPrefix(ch) << "Вы можете вступить в группу с максимальной разницей "
			<< grouping[ch->GetClass()][static_cast<int>(remort::GetRealRemort(ch))] << " "
			<< grammar::GetDeclensionInNumber(grouping[ch->GetClass()][static_cast<int>(remort::GetRealRemort(ch))],
									 grammar::EWhat::kLvl)
			<< " без потерь для опыта." << "\r\n";

		out << InfoStrPrefix(ch) << "Вы можете принять в группу максимум "
			<< group::max_group_size(ch) << " соратников." << "\r\n";
	}
}

void PrintRentableInfo(CharData *ch, std::ostringstream &out) {
	if (NORENTABLE(ch)) {
		const time_t rent_time = NORENTABLE(ch) - time(nullptr);
		const auto minutes = rent_time > 60 ? rent_time / 60 : 0;
		out << InfoStrPrefix(ch) << kColorBoldRed << "В связи с боевыми действиями вы не можете уйти на постой еще ";
		if (minutes) {
			out << minutes << " " << grammar::GetDeclensionInNumber(minutes, grammar::EWhat::kMinU) << "." << kColorNrm << "\r\n";
		} else {
			out << rent_time << " " << grammar::GetDeclensionInNumber(rent_time, grammar::EWhat::kSec) << "." << kColorNrm << "\r\n";
		}
	} else if ((ch->in_room != kNowhere) && ROOM_FLAGGED(ch->in_room, ERoomFlag::kPeaceful) && !ch->IsFlagged(EPlrFlag::kKiller)) {
		out << InfoStrPrefix(ch) << kColorBoldGrn << "Тут вы чувствуете себя в безопасности." << kColorNrm << "\r\n";
	}
}
// \todo Сделать авторазмещение в комнате-кузнице горна и убрать эту функцию.
void PrinForgeInfo(CharData *ch, std::ostringstream &out) {
	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kForge)
		&& (GetSkill(ch, ESkill::kJewelry)
		|| GetSkill(ch, ESkill::kRepair)
		|| GetSkill(ch, ESkill::kReforging))) {
		out << InfoStrPrefix(ch) << kColorBoldYel << "Это место отлично подходит для занятий кузнечным делом."
			<< kColorNrm << "\r\n";
	}
}

void PrintPostInfo(CharData *ch, std::ostringstream &out) {
	if (mail::has_mail(ch->get_uid())) {
		out << InfoStrPrefix(ch) << kColorBoldGrn << "Вас ожидает новое письмо, зайдите на почту." << kColorNrm << "\r\n";
	}
	if (Parcel::has_parcel(ch)) {
		out << InfoStrPrefix(ch) << kColorBoldGrn << "Вас ожидает посылка, зайдите на почту." << kColorNrm << "\r\n";
	}
}

void PrintProtectInfo(CharData *ch, std::ostringstream &out) {
	if (ch->get_protecting() && !ch->get_protecting()->purged()) {
		out << InfoStrPrefix(ch) << "Вы прикрываете " << GET_PAD(ch->get_protecting(), 3)
			<< " от нападения.\r\n";
	}
	if (!ch->who_protecting.empty()) {
		out << InfoStrPrefix(ch) << "Вас прикрывает: ";
		for (auto it : ch->who_protecting) {
			out << it->get_name() << " ";
		}
		out << "от нападения.\r\n";
	}
}

//	*** Функции для распечатки информации о наказаниях ***

struct ScorePunishmentInfo {
	ScorePunishmentInfo() = delete;
	explicit ScorePunishmentInfo(CharData *ch)
		: ch{ch} {};

	void SetFInfo(EPlrFlag punish_flag, const punishments::Punish *punish_info) {
		flag = punish_flag;
		punish = punish_info;
	};

	CharData *ch{};
	const punishments::Punish *punish{};
	std::string msg;
  	EPlrFlag flag{};
};

void PrintSinglePunishmentInfo(const ScorePunishmentInfo &info, std::ostringstream &out) {
	const auto current_time = time(nullptr);
	const auto hrs = (info.punish->duration - current_time)/3600;
	const auto mins = ((info.punish->duration - current_time)%3600 + 59)/60;

	out << InfoStrPrefix(info.ch) << kColorBoldRed << info.msg
		<< hrs << " " << grammar::GetDeclensionInNumber(hrs, grammar::EWhat::kHour) << " "
		<< mins << " " << grammar::GetDeclensionInNumber(mins, grammar::EWhat::kMinU);

	if (!info.punish->reason.empty()) {
		if (info.punish->reason[0] != '\0' && str_cmp(info.punish->reason.c_str(), "(null)") != 0) {
			out << " [" << info.punish->reason << "]";
		}
	}
	out << "." << kColorNrm << "\r\n";
}

// \todo Место этого - в структурах, которые работают с наказаниями персонажа. Куда их и следует перенести.
bool IsPunished(const ScorePunishmentInfo &info) {
	return (info.ch->IsFlagged(info.flag)
		&& info.punish->duration != 0
		&& info.punish->duration > time(nullptr));
}

/*
 *  Аналогично, большая часть некрасивого кода этой функции написана потому, что нет внятного интерфейса для
 *  единообразной работы с системой наказаний персонажа. Городить тут ее эрзац, копируя куда-то все по третьему
 *  разу не вижу смысла.
 */
void PrintPunishmentsInfo(CharData *ch, std::ostringstream &out) {

	ScorePunishmentInfo punish_info{ch};

	punish_info.SetFInfo(EPlrFlag::kHelled, &punishments::Get(ch, punishments::EType::kHell));
	if (IsPunished(punish_info)) {
		punish_info.msg = "Вам предстоит провести в темнице еще ";
		PrintSinglePunishmentInfo(punish_info, out);
	}

	punish_info.SetFInfo(EPlrFlag::kFrozen, &punishments::Get(ch, punishments::EType::kFreeze));
	if (IsPunished(punish_info)) {
		punish_info.msg = "Вы будете заморожены еще ";
		PrintSinglePunishmentInfo(punish_info, out);
	}

	punish_info.SetFInfo(EPlrFlag::kMuted, &punishments::Get(ch, punishments::EType::kMute));
	if (IsPunished(punish_info)) {
		punish_info.msg = "Вы не сможете кричать еще ";
		PrintSinglePunishmentInfo(punish_info, out);
	}

	punish_info.SetFInfo(EPlrFlag::kDumbed, &punishments::Get(ch, punishments::EType::kDumb));
	if (IsPunished(punish_info)) {
		punish_info.msg = "Вы будете молчать еще ";
		PrintSinglePunishmentInfo(punish_info, out);
	}

	/*
 	* Это приходится делать вручную, потому что флаги проклятия/любимца богов реализованы не через систему
 	* наказаний, а отдельными флагами. По-хорошему, надо их привести к общему знаменателю (тем более, что счесть
 	* избранность богами наказанием - в некотором смысле символично).
 	*/
	if (GET_GOD_FLAG(ch, EGf::kGodscurse) && punishments::Get(ch, punishments::EType::kGcurse).duration) {
		punish_info.punish = &punishments::Get(ch, punishments::EType::kGcurse);
		punish_info.msg = "Вы прокляты Богами на ";
		PrintSinglePunishmentInfo(punish_info, out);
	}

	/*
	 * Схоже с предыдущим пунктом: флаг "зарегистрирован" имеет противоположный остальным флагам наказаний смысл:
	 * персонаж НЕ наказан. Было бы разумнее ставить новым персонажам по умолчанию флаг unreg и снимать его при
	 * регистрации, но увы.
	 */
	if (!ch->IsFlagged(EPlrFlag::kRegistred) && punishments::Get(ch, punishments::EType::kUnreg).duration != 0 && punishments::Get(ch, punishments::EType::kUnreg).duration > time(nullptr)) {
		punish_info.punish = &punishments::Get(ch, punishments::EType::kUnreg);
		punish_info.msg = "Вы не сможете входить с одного IP еще ";
		PrintSinglePunishmentInfo(punish_info, out);
	}
}

/**
 * Вывести в таблицу основную информацию персонажа, начиная с указанного столбца.
 * @param ch  - персонаж, для которого выводится статистика.
 * @param table - таблица, в которую поступают сведения.
 * @param col - номер столбца.
 * @return - количество заполненных функцией столбцов.
 */
int PrintBaseInfoToTable(CharData *ch, table_wrapper::Table &table, std::size_t col) {
	std::size_t row{0};
	table[row][col] = std::string("Племя: ") + MUD::RaceMessages().GetMessage(GET_RACE(ch), ch->get_sex());
	table[++row][col] = std::string("Вера: ") + religion_name[GET_RELIGION(ch)][static_cast<int>(ch->get_sex())];
	table[++row][col] = std::string("Уровень: ") + std::to_string(GetRealLevel(ch));
	table[++row][col] = std::string("Перевоплощений: ") + std::to_string(remort::GetRealRemort(ch));
	table[++row][col] = std::string("Возраст: ") + std::to_string(CalcCharAge(ch)->year);
	if (ch->GetLevel() < kLvlImmortal) {
		table[++row][col] = std::string("Опыт: ") + PrintNumberByDigits(ch->get_exp());
		table[++row][col] = std::string("ДСУ: ") + PrintNumberByDigits(
			experience::GetExpUntilNextLvl(ch, GetRealLevel(ch) + 1) - ch->get_exp());
	}
	table[++row][col] = MUD::Currency(currencies::kGoldVnum).GetPluralName(grammar::ECase::kGen) + ": " + PrintNumberByDigits(currencies::GetHand(*ch, currencies::kGold));
	table[++row][col] = std::string("На счету: ") + PrintNumberByDigits(currencies::GetBank(*ch, currencies::kGold));
	table[++row][col] = std::string(GetShortPositionStr(ch));
	table[++row][col] = std::string("Голоден: ") + (GET_COND(ch, condition::kFull) > kNormCondition ? "Угу :(" : "Нет");
	table[++row][col] = std::string("Жажда: ") + (condition::GetCondAboveNorm(ch, condition::kThirst) ? "Наливай!" : "Нет");
	if (GET_COND(ch, condition::kDrunk) >= kDrunked) {
		table[++row][col] = (IsAffected(ch, EAffect::kAbstinent) ? "Похмелье." : "Вы пьяны.");
	}
	if (PlayerSystem::weight_dex_penalty(ch)) {
		table[++row][col] = "Вы перегружены!";
	}

	return 1; // заполнено столбцов
}

/**
 * Вывести в таблицу базовые параметры персонажа, начиная с указанного столбца.
 * @param ch  - персонаж, для которого выводится статистика.
 * @param table - таблица, в которую поступают сведения.
 * @param col - номер столбца.
 * @return - количество заполненных функцией столбцов.
 */
int PrintBaseStatsToTable(CharData *ch, table_wrapper::Table &table, std::size_t col) {
	std::size_t row{0};
	table[row][col] = "Сила";			table[row][col + 1] = std::to_string(ch->get_str()) + " (" + std::to_string(GetRealStr(ch)) + ")";
	table[++row][col] = "Ловкость";		table[row][col + 1] = std::to_string(ch->get_dex()) + " (" + std::to_string(GetRealDex(ch)) + ")";
	table[++row][col] = "Телосложение";	table[row][col + 1] = std::to_string(ch->get_con()) + " (" + std::to_string(GetRealCon(ch)) + ")";
	table[++row][col] = "Мудрость";		table[row][col + 1] = std::to_string(ch->get_wis()) + " (" + std::to_string(GetRealWis(ch)) + ")";
	table[++row][col] = "Интеллект";	table[row][col + 1] = std::to_string(ch->get_int()) + " (" + std::to_string(GetRealInt(ch)) + ")";
	table[++row][col] = "Обаяние";		table[row][col + 1] = std::to_string(ch->get_cha()) + " (" + std::to_string(GetRealCha(ch)) + ")";
	table[++row][col] = "Рост";			table[row][col + 1] = std::to_string(GET_HEIGHT(ch)) + " (" + std::to_string(GET_REAL_HEIGHT(ch)) + ")";
	table[++row][col] = "Вес";			table[row][col + 1] = std::to_string(GET_WEIGHT(ch)) + " (" + std::to_string(GET_REAL_WEIGHT(ch)) + ")";
	table[++row][col] = "Размер";		table[row][col + 1] = std::to_string(GET_SIZE(ch)) + " (" + std::to_string(GET_REAL_SIZE(ch)) + ")";
	table[++row][col] = "Жизнь";		table[row][col + 1] = std::to_string(ch->get_hit()) + "(" + std::to_string(ch->get_real_max_hit()) + ")";
	table[++row][col] = "Восст. жизни";	table[row][col + 1] = "+" + std::to_string(ch->get_hitreg()) + "% (" + std::to_string(hit_gain(ch)) + ")";
	table[++row][col] = "Выносливость";	table[row][col + 1] = std::to_string(ch->get_move()) + "(" + std::to_string(ch->get_real_max_move()) + ")";
	table[++row][col] = "Восст. сил";	table[row][col + 1] = "+" + std::to_string(ch->get_movereg()) + "% (" + std::to_string(move_gain(ch)) + ")";
	if (IS_MANA_CASTER(ch)) {
		table[++row][col] = "Мана"; 		table[row][col + 1] = std::to_string(ch->mem_queue.stored) + "(" + std::to_string(Mana(GetRealWis(ch))) + ")";
		table[++row][col] = "Восст. маны";	table[row][col + 1] = "+" + std::to_string(CalcManaGain(ch)) + " сек.";
	}

	return 2; // заполнено столбцов
}

/**
 * Вывести в таблицу вторичные параметры персонажа, начиная с указанного столбца.
 * @param ch  - персонаж, для которого выводится статистика.
 * @param table - таблица, в которую поступают сведения.
 * @param col - номер столбца.
 * @return - количество заполненных функцией столбцов.
 */
int PrintSecondaryStatsToTable(CharData *ch, table_wrapper::Table &table, std::size_t col) {
	HitData hit_params;
	hit_params.weapon = fight::kMainHand;
	hit_params.skill_num = ESkill::kAny; 
	hit_params.Init(ch, ch);
	auto max_dam = hit_params.CalcDmg(ch, false);

	std::size_t row{0};
	table[row][col] = "Попадание";		table[row][col + 1] = std::to_string(CalcHitroll(ch));
	table[++row][col] = "Повреждение";	table[row][col + 1] = std::to_string(max_dam);
	table[++row][col] = "Колдовство";	table[row][col + 1] = std::to_string(antisaving::CalcAntiSavings(ch));
	table[++row][col] = "Запоминание";	table[row][col + 1] = std::to_string(std::lround(GET_MANAREG(ch)*condition::GetCondPenalty(ch, condition::kCast)));
	table[++row][col] = "Удача";		table[row][col + 1] = std::to_string(luck::Value(ch));
	table[++row][col] = "Сила заклинаний %";	table[row][col + 1] = std::to_string(ch->add_abils.percent_spellpower_add);
	table[++row][col] = "Физический урон %";	table[row][col + 1] = std::to_string(ch->add_abils.percent_physdam_add);
	table[++row][col] = "Инициатива";	table[row][col + 1] = std::to_string(calc_initiative(ch, false));
	table[++row][col] = "Спас-броски:";	table[row][col + 1] = " ";
	// Спас, который срезала убывающая отдача вещей (saving.h, ItemSavings), -- другим цветом:
	// с одежды набрано больше, чем доходит до спаса. Цвет ячейки перекрывает цвет столбца.
	const auto saving_cell = [ch, &table, &row, col](const char *name, ESaving saving) {
		table[++row][col] = name;
		table[row][col + 1] = std::to_string(-CalcSaving(ch, ch, saving, false));
		if (IsItemSavingDiminished(ch, saving) && !ch->IsFlagged(EPrf::kBlindMode)) {
			table[row][col + 1].set_cell_content_fg_color(table_wrapper::color::kLightMagenta);
		}
	};
	saving_cell("Воля", ESaving::kWill);
	saving_cell("Здоровье", ESaving::kCritical);
	saving_cell("Стойкость", ESaving::kStability);
	saving_cell("Реакция", ESaving::kReflex);

	return 2; // заполнено столбцов
}

/**
 * Вывести в таблицу защитные параметры персонажа, начиная с указанного столбца таблицы.
 * @param ch  - персонаж, для которого выводится статистика.
 * @param table - таблица, в которую поступают сведения.
 * @param col - номер столбца.
 * @return - количество заполненных функцией столбцов.
 */
int PrintProtectiveStatsToTable(CharData *ch, table_wrapper::Table &table, std::size_t col) {
	std::size_t row{0};
	int ac = CalcBaseAc(ch) / 10;
	if (ac < 5) {
		const int mod = (1 - condition::GetCondPenalty(ch, condition::kAc)) * 40;
		ac = ac + mod > 5 ? 5 : ac + mod;
	}

	table[row][col] = "Броня";				table[row][col + 1] = std::to_string(GET_ARMOUR(ch));
	table[++row][col] = "Защита";			table[row][col + 1] = std::to_string(ac);
	table[++row][col] = "Поглощение";		table[row][col + 1] = std::to_string(GET_ABSORBE(ch));
	table[++row][col] = "Сопротивления: ";	table[row][col + 1] = " ";
	table[++row][col] = "Урону";			table[row][col + 1] = std::to_string(GET_PR(ch));
	table[++row][col] = "Заклинаниям";		table[row][col + 1] = std::to_string(GET_MR(ch));
	table[++row][col] = "Магии огня";		table[row][col + 1] = std::to_string(CapResist(ch, GET_RESIST(ch, EResist::kFire)));
	table[++row][col] = "Магии воды";		table[row][col + 1] = std::to_string(CapResist(ch, GET_RESIST(ch, EResist::kWater)));
	table[++row][col] = "Магии земли";		table[row][col + 1] = std::to_string(CapResist(ch, GET_RESIST(ch, EResist::kEarth)));
	table[++row][col] = "Магии воздуха";	table[row][col + 1] = std::to_string(CapResist(ch, GET_RESIST(ch, EResist::kAir)));
	table[++row][col] = "Магии тьмы";		table[row][col + 1] = std::to_string(CapResist(ch, GET_RESIST(ch, EResist::kDark)));
	table[++row][col] = "Магии разума";		table[row][col + 1] = std::to_string(CapResist(ch, GET_RESIST(ch, EResist::kMind)));
	table[++row][col] = "Тяжелым ранам";	table[row][col + 1] = std::to_string(CapResist(ch, GET_RESIST(ch, EResist::kVitality)));
	table[++row][col] = "Ядам и болезням";	table[row][col + 1] = std::to_string(CapResist(ch, GET_RESIST(ch, EResist::kImmunity)));

	return 2; // заполнено столбцов
}

void PrintSelfHitrollInfo(CharData *ch, std::ostringstream &out) {
	HitData hit;
	hit.weapon = fight::AttackType::kMainHand;
	hit.skill_num = ESkill::kAny; 
	hit.Init(ch, ch);
	hit.CalcBaseHitroll(ch);
	hit.CalcStaticHitroll(ch);
	hit.CalcCircumstantialAc(ch);

	HitData hit2;
	hit2.weapon = fight::AttackType::kOffHand;
	hit2.skill_num = ESkill::kAny; 
	hit2.Init(ch, ch);
	hit2.CalcBaseHitroll(ch);
	hit2.CalcStaticHitroll(ch);

	out << InfoStrPrefix(ch) << kColorBoldCyn
		<< "RIGHT_WEAPON: hitroll=" << -hit.calc_thaco
		<< ", LEFT_WEAPON: hitroll=" << hit2.calc_thaco
		<< ", AC=" << hit.victim_ac << "." << kColorNrm << "\r\n";
}

void PrintTesterModeInfo(CharData *ch, std::ostringstream &out) {
	if (ch->IsFlagged(EPrf::kTester)) {
		out << InfoStrPrefix(ch) << kColorBoldCyn << "Включен режим тестирования." << kColorNrm << "\r\n";
		PrintSelfHitrollInfo(ch, out);
	}
}
/**
 * Вывести в поток дополнительные строки о состоянии персонажа игрока.
 * Каждая строка начинается с префикса (в режиме незрячего игрока - с пробела).
 * @param ch - Персонаж, для которого выводится информация.
 * @param out - Поток для вывода.
 */
void PrintAdditionalInfo(CharData *ch, std::ostringstream &out) {
	/* Плюс-минус игровая информация */
	PrintHorseInfo(ch, out);
	PrintRuneLabelInfo(ch, out);
	PrintProtectInfo(ch, out);
	PrintBonusStateInfo(ch, out);
	PrinForgeInfo(ch, out);
	/* Игромеханическая информация */
	PrintGroupMembershipInfo(ch, out);
	PrintGloryInfo(ch, out);
	PrintExpTaxInfo(ch, out);
	PrintPostInfo(ch, out);
	/* Всякого рода наказания и гандикапы */
	PrintRentableInfo(ch, out);
	PrintNameStatusInfo(ch, out);
	PrintPunishmentsInfo(ch, out);
	PrintSummonableInfo(ch, out);
	PrintBlindModeInfo(ch, out);
	/* Добавочная информация для тестеров */
	PrintTesterModeInfo(ch, out);
}

void PrintScoreAll(CharData *ch) {
	// Пишем заголовок таблицы (увы, библиоетка таблиц их не поддерживает)
	std::ostringstream out;
	out << "  Вы " << ch->get_name() << ", " << MUD::Class(ch->GetClass()).GetName() << ". Ваши показатели:" << "\r\n";

	// Заполняем основную таблицу и выводим в поток
	table_wrapper::Table table;
	std::size_t current_column{0};
	current_column += PrintBaseInfoToTable(ch, table, current_column);
	current_column += PrintBaseStatsToTable(ch, table, current_column);
	current_column += PrintSecondaryStatsToTable(ch, table, current_column);
	PrintProtectiveStatsToTable(ch, table, current_column);
	table_wrapper::DecorateCuteTable(ch, table);
	table_wrapper::PrintTableToStream(out, table);

	PrintAdditionalInfo(ch, out);

	SendMsgToChar(out.str(), ch);
}

// \todo Переписать на вывод в поток с использованием общих со "счет все" функций
void PrintScoreBase(CharData *ch) {
	std::ostringstream out;

	out << "Вы " << ch->GetTitleAndName() << " ("
		<< MUD::RaceMessages().GetMessage(GET_RACE(ch), ch->get_sex()) << ", "
		<< religion_name[GET_RELIGION(ch)][static_cast<int>(ch->get_sex())] << ", "
		<< MUD::Class(ch->GetClass()).GetCName() << " "
		<< GetRealLevel(ch) << " уровня)." << "\r\n";

	PrintNameStatusInfo(ch, out);
	const auto &age = CalcCharAge(ch);
	out << "Сейчас вам " << age->year << " " << grammar::GetDeclensionInNumber(age->year, grammar::EWhat::kYear) << ".";
	if (CalcCharAge(ch)->month == 0 && CalcCharAge(ch)->day == 0) {
		out << kColorBoldRed << " У вас сегодня День Варенья!" << kColorNrm;
	}
	out << "\r\n";

	SendMsgToChar(out.str(), ch);
	// Продолжить с этого места

	std::string body = fmt::format(
		"Вы можете выдержать {}({}) {} повреждения, и пройти {}({}) {} по ровной местности.\r\n",
		ch->get_hit(), ch->get_real_max_hit(),
		grammar::GetDeclensionInNumber(ch->get_hit(), grammar::EWhat::kOneU),
		ch->get_move(), ch->get_real_max_move(),
		grammar::GetDeclensionInNumber(ch->get_move(), grammar::EWhat::kMoveU));

	if (IS_MANA_CASTER(ch)) {
		body += fmt::format("Ваша магическая энергия {}({}) и вы восстанавливаете {} в сек.\r\n",
							ch->mem_queue.stored, Mana(GetRealWis(ch)), CalcManaGain(ch));
	}

	body += fmt::format(
		"&CВаши характеристики :\r\n"
		"  Сила : {:2}({:2})"
		"  Подв : {:2}({:2})"
		"  Тело : {:2}({:2})"
		"  Мудр : {:2}({:2})"
		"  Ум   : {:2}({:2})"
		"  Обаян: {:2}({:2})\r\n"
		"  Размер {:3}({:3})"
		"  Рост   {:3}({:3})"
		"  Вес    {:3}({:3})&n\r\n",
		ch->get_str(), GetRealStr(ch),
		ch->get_dex(), GetRealDex(ch),
		ch->get_con(), GetRealCon(ch),
		ch->get_wis(), GetRealWis(ch),
		ch->get_int(), GetRealInt(ch),
		ch->get_cha(), GetRealCha(ch),
		GET_SIZE(ch), GET_REAL_SIZE(ch),
		GET_HEIGHT(ch), GET_REAL_HEIGHT(ch), GET_WEIGHT(ch), GET_REAL_WEIGHT(ch));

	if (privilege::IsImmortal(ch)) {
		body += fmt::format("&GВаши боевые качества :\r\n"
							"  AC   : {:4}({:4})"
							"  DR   : {:4}({:4})&n\r\n",
							GET_AC(ch), CalcBaseAc(ch), GET_DR(ch), GetRealDamroll(ch));
	} else {
		int ac = CalcBaseAc(ch) / 10;

		if (ac < 5) {
			const int mod = (1 - condition::GetCondPenalty(ch, condition::kAc)) * 40;
			ac = ac + mod > 5 ? 5 : ac + mod;
		}

		int ac_t = std::clamp(ac + 30, 0, 40);
		body += fmt::format("&GВаши боевые качества :\r\n"
							"  Защита  (AC)     : {:4} - {}&G\r\n"
							"  Броня/Поглощение : {:4}/{}&n\r\n",
							ac, ac_text[ac_t], GET_ARMOUR(ch), GET_ABSORBE(ch));
	}
	body += fmt::format("Ваш опыт - {} {}, бонус {} %. ", ch->get_exp(),
						grammar::GetDeclensionInNumber(ch->get_exp(), grammar::EWhat::kPoint),
						ch->add_abils.percent_exp_add);
	if (GetRealLevel(ch) < kLvlImmortal) {
		if (ch->IsFlagged(EPrf::kBlindMode)) {
			body += "\r\n";
		}
		const long left = experience::GetExpUntilNextLvl(ch, GetRealLevel(ch) + 1) - ch->get_exp();
		body += fmt::format("Вам осталось набрать {} {} до следующего уровня.\r\n",
							left, grammar::GetDeclensionInNumber(left, grammar::EWhat::kPoint));
	} else {
		body += "\r\n";
	}

	const long hand_gold = currencies::GetHand(*ch, currencies::kGold);
	body += fmt::format("У вас на руках {} {}", hand_gold,
						MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(hand_gold));
	const long bank_gold = currencies::GetBank(*ch, currencies::kGold);
	if (bank_gold > 0) {
		body += fmt::format(" (и еще {} {} припрятано в лежне).\r\n", bank_gold,
							MUD::Currency(currencies::kGoldVnum).GetNameWithAmount(bank_gold));
	} else {
		body += ".\r\n";
	}

	// Прочие валюты (гривны, ногаты и т.п.), кроме кун и славы (они выводятся отдельно):
	// одной строкой с переносом по ширине, запятые ставит разделитель OutWordsList.
	std::vector<std::string> money_parts;
	for (const auto &cur : MUD::Currencies()) {
		if (cur.GetId() < 0
			|| cur.GetTextId() == currencies::kGold
			|| cur.GetTextId() == currencies::kGlory) {
			continue;
		}
		const long cur_total = currencies::GetTotal(*ch, cur.GetTextId());
		if (cur_total > 0) {
			money_parts.push_back(std::to_string(cur_total) + " " + cur.GetNameWithAmount(cur_total));
		}
	}
	if (!money_parts.empty()) {
		const size_t width = ch->player_specials->saved.stringLength > 0
				? ch->player_specials->saved.stringLength : 80;
		body += "Также у вас: " + utils::OutWordsList(money_parts, width, ", ") + ".\r\n";
	}

	if (GetRealLevel(ch) < kLvlImmortal) {
		const int diff = grouping[ch->GetClass()][static_cast<int>(remort::GetRealRemort(ch))];
		body += fmt::format("Вы можете вступить в группу с максимальной разницей в {} {} "
							"без потерь для опыта.\r\n",
							diff, grammar::GetDeclensionInNumber(diff, grammar::EWhat::kLvl));
	}

	//Напоминаем о метке, если она есть.
	RoomData *label_room = room_affects::FindAffectedRoomByCasterID(ch->get_uid(), room_affects::ERoomAffect::kRuneLabel);
	if (label_room) {
		body += fmt::format("&G&qВы поставили рунную метку в комнате '{}'.&Q&n\r\n", label_room->name);
	}

	int glory = currencies::GetHand(*ch, currencies::kGlory);
	if (glory) {
		body += fmt::format("Вы заслужили {} {}.\r\n", glory,
							MUD::Currency(currencies::kGloryVnum).GetNameWithAmount(glory, grammar::ECase::kGen));
	}

	TimeInfoData playing_time = *CalcRealTimePassed((time(nullptr) - ch->player_data.time.logon) + ch->player_data.time.played, 0);
	body += fmt::format("Вы играете {} {} {} {} реального времени.\r\n",
						playing_time.day, grammar::GetDeclensionInNumber(playing_time.day, grammar::EWhat::kDay),
						playing_time.hours, grammar::GetDeclensionInNumber(playing_time.hours, grammar::EWhat::kHour));
	SendMsgToChar(body, ch);

	if (!mount::IsOnHorse(ch))
		SendMsgToChar(GetPositionStr(ch), ch);

	std::string state("&G");
	const auto value_drunked = GET_COND(ch, condition::kDrunk);
	if (value_drunked >= kDrunked) {
		if (IsAffected(ch, EAffect::kAbstinent)) {
			state += "Привет с большого бодуна!\r\n";
		} else if (value_drunked >= kMortallyDrunked) {
			state += "Вы так пьяны, что ваши ноги не хотят слушаться вас...\r\n";
		} else if (value_drunked >= 10) {
			state += "Вы так пьяны, что вам хочется петь песни.\r\n";
		} else if (value_drunked >= 5) {
			state += "Вы пьяны.\r\n";
		} else {
			state += "Вы немного пьяны.\r\n";
		}
	}
	if (condition::GetCondAboveNorm(ch, condition::kFull)) {
		state += "Вы голодны.\r\n";
	}
	if (condition::GetCondAboveNorm(ch, condition::kThirst)) {
		state += "Вас мучает жажда.\r\n";
	}
	if (ch->IsFlagged(EPrf::KSummonable)) {
		state += "Вы можете быть призваны.\r\n";
	}

	if (mount::HasHorse(ch, false)) {
		state += mount::IsOnHorse(ch)
			? fmt::format("Вы верхом на {}.\r\n", GET_PAD(mount::GetHorse(ch), 5))
			: fmt::format("У вас есть {}.\r\n", GET_NAME(mount::GetHorse(ch)));
	}
	state += "&n";
	SendMsgToChar(state, ch);
	if (NORENTABLE(ch)) {
		SendMsgToChar("&RВ связи с боевыми действиями вы не можете уйти на постой.&n\r\n", ch);
	} else if ((ch->in_room != kNowhere) && ROOM_FLAGGED(ch->in_room, ERoomFlag::kPeaceful) && !ch->IsFlagged(EPlrFlag::kKiller)) {
		SendMsgToChar("&GТут вы чувствуете себя в безопасности.&n\r\n", ch);
	}

	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kForge)
		&& (GetSkill(ch, ESkill::kJewelry) || GetSkill(ch, ESkill::kRepair) || GetSkill(ch, ESkill::kReforging))) {
		SendMsgToChar("&GЭто место отлично подходит для занятий кузнечным делом.&n\r\n", ch);
	}

	if (mail::has_mail(ch->get_uid())) {
		SendMsgToChar("&GВас ожидает новое письмо, зайдите на почту!&n\r\n", ch);
	}

	if (Parcel::has_parcel(ch)) {
		SendMsgToChar("&GВас ожидает посылка, зайдите на почту!&n\r\n", ch);
	}

	// Пять наказаний печатались пятью одинаковыми блоками, отличалась только фраза.
	auto print_punishment = [ch](punishments::EType type, const char *phrase) {
		const auto &punishment = punishments::Get(ch, type);
		if (punishment.duration == 0 || punishment.duration <= time(nullptr)) {
			return;
		}
		const int hrs = (punishment.duration - time(nullptr)) / 3600;
		const int mins = ((punishment.duration - time(nullptr)) % 3600 + 59) / 60;
		SendMsgToChar(fmt::format("{} {} {} {} {} [{}].\r\n", phrase,
								  hrs, grammar::GetDeclensionInNumber(hrs, grammar::EWhat::kHour),
								  mins, grammar::GetDeclensionInNumber(mins, grammar::EWhat::kMinU),
								  punishment.reason.empty() ? "-" : punishment.reason.c_str()), ch);
	};

	if (ch->IsFlagged(EPlrFlag::kHelled)) {
		print_punishment(punishments::EType::kHell, "Вам предстоит провести в темнице еще");
	}
	if (ch->IsFlagged(EPlrFlag::kMuted)) {
		print_punishment(punishments::EType::kMute, "Вы не сможете кричать еще");
	}
	if (ch->IsFlagged(EPlrFlag::kDumbed)) {
		print_punishment(punishments::EType::kDumb, "Вы будете молчать еще");
	}
	if (ch->IsFlagged(EPlrFlag::kFrozen)) {
		print_punishment(punishments::EType::kFreeze, "Вы будете заморожены еще");
	}
	if (!ch->IsFlagged(EPlrFlag::kRegistred)) {
		print_punishment(punishments::EType::kUnreg, "Вы не сможете заходить с одного IP еще");
	}

	if (GET_GOD_FLAG(ch, EGf::kGodscurse) && punishments::Get(ch, punishments::EType::kGcurse).duration) {
		const auto &curse = punishments::Get(ch, punishments::EType::kGcurse);
		const int hrs = (curse.duration - time(nullptr)) / 3600;
		const int mins = ((curse.duration - time(nullptr)) % 3600 + 59) / 60;
		SendMsgToChar(fmt::format("Вы прокляты Богами на {} {} {} {}.\r\n",
								  hrs, grammar::GetDeclensionInNumber(hrs, grammar::EWhat::kHour),
								  mins, grammar::GetDeclensionInNumber(mins, grammar::EWhat::kMinU)), ch);
	}

	if (CanUseFeat(ch, EFeat::kSoulsCollector)) {
		const int souls = ch->get_souls();
		if (souls == 0) {
			SendMsgToChar("Вы не имеете чужих душ.\r\n", ch);
		} else if (souls == 1) {
			SendMsgToChar("Вы имеете всего одну душу в запасе.\r\n", ch);
		} else if (souls < 5) {
			SendMsgToChar(fmt::format("Вы имеете {} души в запасе.\r\n", souls), ch);
		} else {
			SendMsgToChar(fmt::format("Вы имеете {} чужих душ в запасе.\r\n", souls), ch);
		}
	}
}

int CalcHitroll(CharData *ch) {
	ESkill skill = ESkill::kTwohands;
	int hr = 0;
	int max_dam = 0;
	ObjData *weapon = GET_EQ(ch, kBoths);
	if (weapon) {
		if (weapon->get_type() == EObjType::kWeapon) {
			skill = static_cast<ESkill>(weapon->get_spec_param());
			if (GetSkill(ch, skill) == 0) {
				hr -= (50 - std::min(50, GetRealInt(ch))) / 3;
			} else {
				GetClassWeaponMod(ch->GetClass(), skill, &max_dam, &hr);
			}
		}
	} else {
		weapon = GET_EQ(ch, kHold);
		if (weapon) {
			if (weapon->get_type() == EObjType::kWeapon) {
				skill = static_cast<ESkill>(weapon->get_spec_param());
				if (GetSkill(ch, skill) == 0) {
					hr -= (50 - std::min(50, GetRealInt(ch))) / 3;
				} else {
					GetClassWeaponMod(ch->GetClass(), skill, &max_dam, &hr);
				}
			}
		}
		weapon = GET_EQ(ch, kWield);
		if (weapon) {
			if (weapon->get_type() == EObjType::kWeapon) {
				skill = static_cast<ESkill>(weapon->get_spec_param());
				if (GetSkill(ch, skill) == 0) {
					hr -= (50 - std::min(50, GetRealInt(ch))) / 3;
				} else {
					GetClassWeaponMod(ch->GetClass(), skill, &max_dam, &hr);
				}
			}
		}
	}
	if (weapon) {
		int tmphr = 0;
		HitData::CheckWeapFeats(ch, static_cast<ESkill>(weapon->get_spec_param()), tmphr, max_dam);
		hr -= tmphr;
	} else {
		HitData::CheckWeapFeats(ch, ESkill::kPunch, hr, max_dam);
	}
	if (CanUseFeat(ch, EFeat::kWeaponFinesse)) {
		hr += str_bonus(GetRealDex(ch), STR_TO_HIT);
	} else {
		hr += str_bonus(GetRealStr(ch), STR_TO_HIT);
	}
	hr += GET_REAL_HR(ch) - GetThac0(ch->GetClass(), GetRealLevel(ch));
	if (ch->IsFlagged(EPrf::kPerformPowerAttack)) {
		hr -= 2;
	}
	if (ch->IsFlagged(EPrf::kPerformGreatPowerAttack)) {
		hr -= 4;
	}
	if (ch->IsFlagged(EPrf::kPerformAimingAttack)) {
		hr += 2;
	}
	if (ch->IsFlagged(EPrf::kPerformGreatAimingAttack)) {
		hr += 4;
	}
	hr -= (mount::IsOnHorse(ch) ? (10 - GetSkill(ch, ESkill::kRiding) / 20) : 0);
	hr *= condition::GetCondPenalty(ch, condition::kHitroll);
	return hr;
}

// Возвращает строку, а не указатель на общий буфер: в бою фраза собирается на месте (#3807).
std::string GetPositionStr(CharData *ch) {
	switch (ch->GetPosition()) {
		case EPosition::kDead:
			return "Вы МЕРТВЫ!\r\n";
		case EPosition::kPerish:
			return "Вы смертельно ранены и нуждаетесь в помощи!\r\n";
		case EPosition::kIncap:
			return "Вы без сознания и медленно умираете...\r\n";
		case EPosition::kStun:
			return "Вы в обмороке!\r\n";
		case EPosition::kSleep:
			return "Вы спите.\r\n";
		case EPosition::kRest:
			return "Вы отдыхаете.\r\n";
		case EPosition::kSit:
			return "Вы сидите.\r\n";
		case EPosition::kFight:
			if (ch->GetEnemy()) {
				return fmt::format("Вы сражаетесь с {}.\r\n", GET_PAD(ch->GetEnemy(), 4));
			} else {
				return "Вы машете кулаками по воздуху.\r\n";
			}
		case EPosition::kStand:
			return "Вы стоите.\r\n";
		default:
			break;
	}
	return "Вы незнамо что делаете!!!\r\n";
}

// Только литералы, поэтому string_view: копий не делаем, но тип строковый -- как у
// соседней GetPositionStr, которой пришлось стать std::string (там собиралась фраза).
std::string_view GetShortPositionStr(CharData *ch) {
	if (!mount::IsOnHorse(ch)) {
		switch (ch->GetPosition()) {
			case EPosition::kDead: return "Вы МЕРТВЫ!";
			case EPosition::kPerish: return "Вы умираете!";
			case EPosition::kIncap: return "Вы без сознания.";
			case EPosition::kStun: return "Вы в обмороке!";
			case EPosition::kSleep: return "Вы спите.";
			case EPosition::kRest: return "Вы отдыхаете.";
			case EPosition::kSit: return "Вы сидите.";
			case EPosition::kFight:
				if (ch->GetEnemy()) {
					return "Вы сражаетесь!";
				} else {
					return "Вы машете кулаками.";
				}
			case EPosition::kStand: return "Вы стоите.";
			default: return "You are void...";
		}
	} else {
		return "Вы сидите верхом.";
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
