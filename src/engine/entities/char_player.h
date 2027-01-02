// $RCSfile$     $Date$     $Revision$
// Copyright (c) 2008 Krodo
// Part of Bylins http://www.mud.ru

#ifndef CHAR_PLAYER_HPP_INCLUDED
#define CHAR_PLAYER_HPP_INCLUDED

#include <set>
#include <string>
#include <array>
#include <vector>
#include <bitset>

#include "engine/core/conf.h"
#include "engine/core/sysdep.h"
#include "engine/structs/structs.h"
#include "gameplay/quests/journal.h"
#include "gameplay/quests/quest.h"
#include "gameplay/quests/quested.h"
#include "gameplay/mechanics/mobmax.h"
#include "gameplay/communication/remember.h"
#include "char_data.h"
#include "gameplay/statistics/dps.h"
#include "engine/ui/map_options.h"
#include "gameplay/core/reset_stats.h"
#include "gameplay/communication/boards/boards_types.h"
#include "engine/ui/cmd/do_mercenary.h"

// кол-во сохраняемых стартовых статов в файле
const int START_STATS_TOTAL = 6;

// для одноразовых флагов
enum {
	DIS_OFFTOP_MESSAGE,
	DIS_EXCHANGE_MESSAGE,
	DIS_REMORT_CONVERSION, // перевоплощения уже пересчитаны по новой цене (experience_table.xml)
	DIS_TOTAL_NUM
};

class BufferedFileWriter;

class Player : public CharData {
 public:
	Player();

	int get_pfilepos() const override;
	void set_pfilepos(int pfilepos) override;

	RoomRnum get_was_in_room() const override;
	void set_was_in_room(RoomRnum was_in_room) override;

	std::string const &get_passwd() const override;
	void set_passwd(std::string const &passwd) override;

	RoomRnum get_from_room() const override;
	void set_from_room(RoomRnum was_in_room) override;

	void remort() override;
	void reset() override;

	int get_start_stat(int num) const override;
	void set_start_stat(int stat_num, int number) override;

	void set_last_tell(const char *text) override;
	std::string const &get_last_tell() override;

	void set_answer_id(int id) override;
	int get_answer_id() const override;

	// обертка на CharRemember
	virtual void remember_add(const std::string &text, int flag) override;
	std::string remember_get(int flag) const override;
	bool remember_set_num(unsigned int num) override;
	unsigned int remember_get_num() const override;

	journal::Journal quest_journal;

	// обертка на Quested
	void quested_add(CharData *ch, int vnum, char *text) override;
	bool quested_remove(int vnum) override;
	bool quested_get(int vnum) const override;
	std::string quested_get_text(int vnum) const override;
	std::string quested_print() const override;
	void quested_save(BufferedFileWriter &saved) const override;

	// обертка на MobMax
	int mobmax_get(int vnum) const override;
	bool mobmax_add(CharData* ch, int vnum, int count, int level) override;
	const MobMax& KillHistory() const
	{
		return mobmax_;
	}
	void mobmax_load(CharData *ch, int vnum, int count, int level) override;
	void mobmax_remove(int vnum) override;
	void mobmax_save(BufferedFileWriter &saved) const override;
	void show_mobmax();

	// обертка на Dps
	void dps_add_dmg(int type, int dmg, int over_dmg, CharData *ch = nullptr) override;
	void dps_clear(int type) override;
	void dps_print_stats(CharData *coder = nullptr, bool hide_over_dmg = false) override;
	void dps_print_group_stats(CharData *ch, CharData *coder = nullptr, bool hide_over_dmg = false) override;
	void dps_set(DpsSystem::Dps *dps) override;
	void dps_copy(CharData *ch) override;
	void dps_end_round(int type, CharData *ch = nullptr) override;
	void dps_add_exp(int exp, bool battle = false) override;

	void save_char(bool update_save_time = true) override;
	int load_char_ascii(const char *name, int load_flags) override;

	bool get_disposable_flag(int num) override;
	void set_disposable_flag(int num) override;

	// пока только как обертка на motion_, но может быть допилено
	bool is_active() const override;
	void set_motion(bool flag) override;

	void map_olc() override;
	void map_olc_save() override;
	bool map_check_option(int num) const override;
	void map_set_option(unsigned num) override;
	void map_print_to_snooper(CharData *imm) override;
	void map_text_olc(const char *arg) override;
	const MapSystem::Options *get_map_options() const override;

	int get_reset_stats_cnt(stats_reset::Type type) const override;
	void inc_reset_stats_cnt(stats_reset::Type type) override;

	time_t get_board_date(Boards::BoardTypes type) const override;
	void set_board_date(Boards::BoardTypes type, time_t date) override;


	int death_player_count() override;

	bool is_arena_player();

	int get_count_daily_quest(int id);
	void add_daily_quest(int id, int count);
	void set_time_daily_quest(int id, time_t time);
	time_t get_time_daily_quest(int id);
	void spent_hryvn_sub(int value);
	int get_spent_hryvn();
	void reset_daily_quest();

	void str_to_cities(std::string str) override;
	std::string cities_to_str();
	bool check_city(const std::string &id) override;
	void mark_city(const std::string &id) override;
	/*void touch_stigma(char *arg);
	void add_stigma(int wear, int id_stigma);
	int get_stigma(int wear);*/
	void dquest(int id) override;
	void complete_quest(int id) override;

	std::shared_ptr<Account> get_account() override;
	// добавить/обновить чармиса в историю игрока
	void updateCharmee(int vnum, int gold) override;
	// получить список чармисов игрока
	std::map<int, MERCDATA> *getMercList() override;
	// метод выставления chat_id
	void setTelegramId(unsigned long chat_id) override;
	unsigned long int getTelegramId() override;
	// методы работы с последним временем респека славой
	void setGloryRespecTime(time_t param) override;
	time_t getGloryRespecTime() override;

 private:
	// показывает, является ли чар турнирным или нет
	bool arena_player = false;
	// порядковый номер в файле плеер-листа (не особо нужен, но бывает удобно видеть по кто)
	// TODO: вообще его можно пользовать вместо постоянного поиска по имени при сейвах чара и т.п. вещах, пользующих
	// GetPlayerTablePosByName или find_name (дублирование кода кстати) и всякие поиски по ид/уид, если уже имеем чар-дату
	int pfilepos_;
	// комната, в которой был чар до того, как его поместили в странную (linkdrop)
	RoomRnum was_in_room_;
	// хэш пароля
	std::string passwd_;
	// комната, где был чар до вызова char_from_room (was_in_room_ под это использовать не оч хорошо)
	// в данный момент поле нужно для проверки чара на бд при входе на арену любым способом, но может и еще потом пригодиться
	RoomRnum from_room_;
	// стартовые статы
	std::array<int, START_STATS_TOTAL> start_stats_;
	// вспомнить
	CharRemember remember_;
	// внумы выполненных квестов с сохраненными данными
	Quested quested_;
	// замаксы по отдельным мобам
	MobMax mobmax_;
	// Квесты
	std::vector<Quest> quests;
	// последняя введенная строка (от спама)
	std::string last_tell_;
	// id последнего телявшего (для ответа)
	long answer_id_;
	// 'дметр' персональный и группы, если чар лидер
	DpsSystem::Dps dps_;
	// одноразовые флаги
	std::bitset<DIS_TOTAL_NUM> disposable_flags_;
	// false, если чар помечен как неактивный через check_idling и пока не двинется с места
	bool motion_;
	// опции отрисовки режима карты
	MapSystem::Options map_options_;
	// кол-во сбросов характеристик через меню
	std::array<int, stats_reset::Type::TOTAL_NUM> reset_stats_cnt_;
	// временнЫе отметки о прочитанных сообщениях на досках
	std::array<time_t, Boards::TYPES_NUM> board_date_;
	// лед (доп. валюта)
	// список зон, где чар умер и в каком количестве
	std::map<int, int> count_death_zone;
	// время, когда были выполнены все дейлики
  [[maybe_unused]] time_t time_daily;
	// сколько дней подряд выполнялись дейлики
  [[maybe_unused]] int count_daily_quest;
	// Отметка о том, в каких городах был наш чар
	std::set<std::string> cities_visited_;
	// здесь храним инфу о татуировках
	//std::map<unsigned int, StigmaWear> stigmas;
	// режим !бот
  [[maybe_unused]] bool setmode_dontbot;
	// гривны
	// ногаты
	// id задания и сколько раз было выполненно задание
	std::map<int, int> daily_quest;
	// сколько гривен было потрачено в магазине
	int spent_hryvn;
	// айдишник + когда последний раз выполняли данный квест
	std::map<int, time_t> daily_quest_timed;
	// Аккаунт
	std::shared_ptr<Account> account;
	//перечень чармисов, доступных с команды наемник
	std::map<int, MERCDATA> charmeeHistory;
};

namespace PlayerSystem {

int con_natural_hp(CharData *ch);
int con_add_hp(CharData *ch);
int con_total_hp(CharData *ch);
unsigned weight_dex_penalty(CharData *ch);

} // namespace PlayerSystem

#endif // CHAR_PLAYER_HPP_INCLUDED

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
