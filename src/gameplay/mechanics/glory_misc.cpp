// $RCSfile$     $Date$     $Revision$
// Copyright (c) 2010 Krodo
// Part of Bylins http://www.mud.ru

#include <fmt/format.h>

#include "glory_misc.h"
#include "administration/privilege.h"
#include "glory.h"
#include "glory_const.h"
#include "gameplay/core/genchar.h"
#include "engine/entities/char_data.h"
#include "engine/ui/color.h"
#include "engine/entities/char_player.h"
#include "engine/ui/modify.h"
#include "engine/db/global_objects.h"
#include "utils/native_text.h"
#include "gameplay/core/remort.h"
#include "gameplay/core/experience.h"

namespace GloryMisc {

class GloryLog {
 public:
	GloryLog() : type(0), num(0) {};
	// тип записи (1 - плюс слава, 2 - минус слава, 3 - убирание стата, 4 - трансфер, 5 - hide)
	int type;
	// кол-во славы при +- славы
	int num;
	// что было записано в карму
	std::string karma;
};

typedef std::shared_ptr<GloryLog> GloryLogPtr;
typedef std::multimap<time_t /* время */, GloryLogPtr> GloryLogType;
// лог манипуляций со славой
GloryLogType glory_log;

// * Загрузка лога славы.
void load_log() {
	const auto glory_file = runtime_config.log_dir() + "/glory.log";
	std::ifstream file(glory_file);
	if (!file.is_open()) {
		log("GloryLog: не удалось открыть файл на чтение: %s", glory_file.c_str());
		return;
	}

	std::string buffer;
	while (std::getline(file, buffer)) {
		std::string buffer2;
		GetOneParam(buffer, buffer2);
		time_t time = 0;
		try {
			time = std::stoi(buffer2, nullptr, 10);
		}
		catch (const std::invalid_argument &) {
			log("GloryLog: ошибка чтения time, buffer2: %s", buffer2.c_str());
			return;
		}
		GetOneParam(buffer, buffer2);
		int type = 0;
		try {
			type = std::stoi(buffer2, nullptr, 10);
		}
		catch (const std::invalid_argument &) {
			log("GloryLog: ошибка чтения type, buffer2: %s", buffer2.c_str());
			return;
		}
		GetOneParam(buffer, buffer2);
		int num = 0;
		try {
			num = std::stoi(buffer2, nullptr, 10);
		}
		catch (const std::invalid_argument &) {
			log("GloryLog: ошибка чтения num, buffer2: %s", buffer2.c_str());
			return;
		}

		utils::Trim(buffer);
		GloryLogPtr temp_node(new GloryLog);
		temp_node->type = type;
		temp_node->num = num;
		// Границы чтения тут не было вовсе, хотя в karma лежит русский текст наказания:
		// он уходил в память дисковыми байтами и показывался богам мусором. Запись при этом
		// всегда шла нативной, так что файл ещё и расходился сам с собой (issue #3787).
		temp_node->karma = native_text::from_disk_line(buffer.c_str());
		glory_log.insert(std::make_pair(time, temp_node));
	}
}

// * Сохранение лога славы.
void save_log() {
	std::stringstream out;

	for (GloryLogType::const_iterator it = glory_log.begin(); it != glory_log.end(); ++it)
		out << it->first << " " << it->second->type << " " << it->second->num << " " << it->second->karma << "\n";

	const auto glory_file = runtime_config.log_dir() + "/glory.log";
	std::ofstream file(glory_file);
	if (!file.is_open()) {
		log("GloryLog: не удалось открыть файл на запись: %s", glory_file.c_str());
		return;
	}
	// Зеркало к чтению: лог лежит в нативной кодировке, пишем как есть.
	file << out.rdbuf();
	file.close();
}

// * Добавление записи в лог славы (время, тип, кол-во, строка из кармы).
void add_log(int type, int num, std::string punish, std::string reason, CharData *vict) {
	if (!vict || vict->get_name().empty()) {
		return;
	}

	GloryLogPtr temp_node(new GloryLog);
	temp_node->type = type;
	temp_node->num = num;
	std::stringstream out;
	out << GET_NAME(vict) << " : " << punish << " [" << reason << "]";
	temp_node->karma = out.str();
	glory_log.insert(std::make_pair(time(nullptr), temp_node));
	save_log();
}

/**
* Показ лога славы (show glory), отсортированного по убыванию даты, с возможностью фильтрациии.
* Фильтры: show glory число|transfer|remove|hide
*/
void show_log(CharData *ch, char const *const value) {
	if (glory_log.empty()) {
		SendMsgToChar("Пусто, слава те господи!\r\n", ch);
		return;
	}

	int type = 0;
	int num = 0;
	std::string buffer;
	if (value && *value)
		buffer = value;
	if (CompareParam(buffer, "transfer"))
		type = TRANSFER_GLORY;
	else if (CompareParam(buffer, "remove"))
		type = REMOVE_GLORY;
	else if (CompareParam(buffer, "hide"))
		type = HIDE_GLORY;
	else {
		try {
			num = std::stoi(buffer, nullptr, 10);
		}
		catch (const std::invalid_argument &) {
			type = 0;
			num = 0;
		}
	}
	std::stringstream out;
	for (GloryLogType::reverse_iterator it = glory_log.rbegin(); it != glory_log.rend(); ++it) {
		if (type == it->second->type || (type == 0 && num == 0) || (type == 0 && num <= it->second->num)) {
			char time_buf[17];
			strftime(time_buf, sizeof(time_buf), "%H:%M %d-%m-%Y", localtime(&it->first));
			out << time_buf << " " << it->second->karma << "\r\n";
		}
	}
	page_string(ch->desc, out.str());
}

// * Суммарное кол-во стартовых статов у чара (должно совпадать с SUM_ALL_STATS)
int start_stats_count(CharData *ch) {
	int count = 0;
	for (int i = 0; i < START_STATS_TOTAL; ++i) {
		count += ch->get_start_stat(i);
	}
	return count;
}

/**
* Стартовые статы при любых условиях должны соответствовать границам ролла.
* В случае старого ролла тут это всплывет из-за нулевых статов.
*/
bool bad_start_stats(CharData *ch) {
	const auto &ch_class = MUD::Class(ch->GetClass());
	if (ch->get_start_stat(G_STR) > ch_class.GetBaseStatGenMax(EBaseStat::kStr) ||
		ch->get_start_stat(G_STR) < ch_class.GetBaseStatGenMin(EBaseStat::kStr) ||
		ch->get_start_stat(G_DEX) > ch_class.GetBaseStatGenMax(EBaseStat::kDex) ||
		ch->get_start_stat(G_DEX) < ch_class.GetBaseStatGenMin(EBaseStat::kDex) ||
		ch->get_start_stat(G_INT) > ch_class.GetBaseStatGenMax(EBaseStat::kInt) ||
		ch->get_start_stat(G_INT) < ch_class.GetBaseStatGenMin(EBaseStat::kInt) ||
		ch->get_start_stat(G_WIS) > ch_class.GetBaseStatGenMax(EBaseStat::kWis) ||
		ch->get_start_stat(G_WIS) < ch_class.GetBaseStatGenMin(EBaseStat::kWis) ||
		ch->get_start_stat(G_CON) > ch_class.GetBaseStatGenMax(EBaseStat::kCon) ||
		ch->get_start_stat(G_CON) < ch_class.GetBaseStatGenMin(EBaseStat::kCon) ||
		ch->get_start_stat(G_CHA) > ch_class.GetBaseStatGenMax(EBaseStat::kCha) ||
		ch->get_start_stat(G_CHA) < ch_class.GetBaseStatGenMin(EBaseStat::kCha) ||
		start_stats_count(ch) != kBaseStatsSum) {
		return true;
	}
	return false;
}

/**
* Проверка стартовых и итоговых статов.
* Невалидные стартовые статы (вне границ ролла) - чар отправляется на реролл.
* issue.remort-system: иначе пересчитываем итоговые статы по ТЕКУЩЕЙ системе перевоплощения
* (recalculate_stats) и, если они изменились (сменились правила перевоплощения или истекла слава),
* сообщаем игроку и сохраняем чара, чтобы сообщение показалось один раз. Реролл стартовых статов в
* этом случае НЕ требуется.
*/
bool check_stats(CharData *ch) {
	// иммов травмировать не стоит
	if (privilege::IsImmortal(ch)) {
		return 1;
	}

	// чар со старым роллом статов или после попыток поправить статы в файле
	if (bad_start_stats(ch)) {
		iosystem::write_to_output(fmt::format("\r\n{}Ваши стартовые параметры:\r\n"
											 "Сила: {}, Ловкость: {}, Ум: {}, Мудрость: {}, Телосложение: {}, Обаяние: {}\r\n"
											 "Просим вас заново распределить основные параметры персонажа.{}\r\n",
				 kColorBoldGrn,
				 ch->get_start_stat(G_STR),
				 ch->get_start_stat(G_DEX),
				 ch->get_start_stat(G_INT),
				 ch->get_start_stat(G_WIS),
				 ch->get_start_stat(G_CON),
				 ch->get_start_stat(G_CHA),
				 kColorNrm), ch->desc);

		// данную фигню мы делаем для того, чтобы из ролла нельзя было случайно так просто выйти
		// сразу, не раскидав статы, а то много любителей тригов и просто нажатий не глядя
		const auto &ch_class = MUD::Class(ch->GetClass());
		ch->set_str(ch_class.GetBaseStatGenMin(EBaseStat::kStr));
		ch->set_dex(ch_class.GetBaseStatGenMin(EBaseStat::kDex));
		ch->set_int(ch_class.GetBaseStatGenMin(EBaseStat::kInt));
		ch->set_wis(ch_class.GetBaseStatGenMin(EBaseStat::kWis));
		ch->set_con(ch_class.GetBaseStatGenMin(EBaseStat::kCon));
		ch->set_cha(ch_class.GetBaseStatGenMin(EBaseStat::kCha));

		genchar_disp_menu(ch);
		ch->desc->state = EConState::kResetStats;
		return false;
	}

	// Однократный пересчет перевоплощений по новой цене (experience_table.xml, remort_conversion).
	// Статы и предел умений ниже пересчитываются уже от нового числа перевоплощений.
	const bool remort_converted = experience::ApplyRemortConversion(ch);

	// issue.remort-system: стартовые статы валидны -- пересчитываем итоговые по текущей системе
	// перевоплощения + текущей славе. Если что-то поменялось -- уведомляем и сохраняем (один раз).
	const int before_str = ch->GetInbornStr();
	const int before_dex = ch->GetInbornDex();
	const int before_int = ch->GetInbornInt();
	const int before_wis = ch->GetInbornWis();
	const int before_con = ch->GetInbornCon();
	const int before_cha = ch->GetInbornCha();
	recalculate_stats(ch);
	if (before_str != ch->GetInbornStr() || before_dex != ch->GetInbornDex()
		|| before_int != ch->GetInbornInt() || before_wis != ch->GetInbornWis()
		|| before_con != ch->GetInbornCon() || before_cha != ch->GetInbornCha()) {
		SendMsgToChar(ch,
			"%sПараметры персонажа были изменены в связи с изменением правил перевоплощения.%s\r\n",
			kColorBoldGrn, kColorNrm);
		ch->save_char();
	} else if (remort_converted) {
		ch->save_char();
	}
	return true;
}

// * Пересчет статов чара на основании стартовых статов, ремортов и славы.
void recalculate_stats(CharData *ch) {
	// issue.remort-system: стартовые статы + реморты по текущей системе перевоплощения
	// (старая: +1 ко всем; points_buy: пропорционально -- см. remort::ApplyRemortStatGains).
	int start[START_STATS_TOTAL];
	int base[START_STATS_TOTAL];
	for (int i = 0; i < START_STATS_TOTAL; ++i) {
		start[i] = ch->get_start_stat(i);
	}
	remort::ApplyRemortStatGains(start, base, remort::GetRealRemort(ch));
	ch->set_str(base[G_STR]);
	ch->set_dex(base[G_DEX]);
	ch->set_int(base[G_INT]);
	ch->set_wis(base[G_WIS]);
	ch->set_con(base[G_CON]);
	ch->set_cha(base[G_CHA]);
	// влитая слава
	Glory::set_stats(ch);
	GloryConst::set_stats(ch);
}

} // namespace GloryMisc

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
