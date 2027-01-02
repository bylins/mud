/**
 \author Created by Sventovit
 \date 26.05.2021.
 \brief Реализация DescriptorData
 \details Реализация класса, описывающего состояние соединения клиента с сервером.
*/

#include "engine/network/msdp/msdp_actions.h"
#include "descriptor_data.h"
#include "engine/network/msdp/msdp_services.h"
#include "gameplay/quests/journal.h"
#include "engine/network/msdp/msdp_books.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string_view>
#include "utils/logger.h"
#include "utils/utf8.h"
#include <string>
#include <cstring>
#include "utils/native_text.h"
#include "utils/utils_encoding.h"

#include "engine/entities/char_player.h"
#include "engine/network/msdp/msdp.h"
#include "engine/network/msdp/msdp_constants.h"
#include "engine/network/msdp/msdp_senders.h"

#include <vector>

static const std::vector<const char*> connection_descriptions = 	{
	// 0-9
	"В игре",
	"Disconnecting",
	"Get name",
	"Confirm name",
	"Get password",
	"Get new PW",
	"Confirm new PW",
	"Select sex",
	"Select class",
	"Reading MOTD",
	// 10-19
	"Main Menu",
	"Get descript.",
	"Changing PW 1",
	"Changing PW 2",
	"Changing PW 3",
	"Self-Delete 1",
	"Self-Delete 2",
	"Disconnecting",
	"Object edit",
	"Room edit",
	// 20-29
	"Zone edit",
	"Mobile edit",
	"Trigger edit",
	"Get name2",
	"Get name3",
	"Get name4",
	"Get name5",
	"Get name6",
	"Select religion",
	"Select race",
	// 30-39
	"ERROR",		// удалено, не используется
	"Select keytable",
	"Get email",
	"Roll stats",
	"Recept edit",
	"Select kin",
	"Write note",		// удалено, можно использовать
	"ERROR",		// удалено, можно использовать
	"map olc",
	"ERROR",		// удалено, можно использовать
	// 40-49
	"Board message edit",
	"House edit",
	"Generate new name",
	"Glory OLC",
	"Base stats reroll",
	"Select place of birth",
	"Clan MoD edit",
	"GloryConst OLC",
	"NamedStuff OLC",
	"Select new kin",
	// 50-57
	"Select new race",
	"Interactive console",
	"обмен гривен",
	"меню сброса параметров",
	"sedit",
	"select new religion",
	"Verification",
	"Just connected",
	"Admin API",
	"Vedun",
	// 60
	"Agreement"
};

const char *GetConDescription(EConState state) {
	auto index = static_cast<size_t>(state);
	if (index < connection_descriptions.size()) {
		return connection_descriptions[index];
	}
	return "Unknown state";
}

DescriptorData::DescriptorData() : bad_pws(0),
								   idle_tics(0),
								   state(EConState::kPlaying),
								   desc_num(0),
								   input_time(0),
								   login_time(0),
								   showstr_head(nullptr),
								   showstr_vector(nullptr),
								   showstr_count(0),
								   showstr_page(0),
								   max_str(0),
								   backstr(nullptr),
								   mail_to(0),
								   has_prompt(0),
								   output(nullptr),
								   history(nullptr),
								   history_pos(0),
								   bufptr(0),
								   bufspace(0),
								   large_outbuf(nullptr),
								   character(nullptr),
								   original(nullptr),
								   snooping(nullptr),
								   snoop_by(nullptr),
								   next(),
								   olc(nullptr),
								   keytable(0),
								   options(0),
								   deflate(nullptr),
								   mccp_version(0),
								   ip(0),
								   registered_email(false),
								   pers_log(nullptr),
								   cur_vnum(0),
								   old_vnum(0),
								   snoop_with_map(false),
								   m_msdp_support(false),
								   m_msdp_last_max_hit(0),
								   m_msdp_last_max_move(0) {
	host[0] = 0;
	inbuf[0] = 0;
	last_input[0] = 0;
	small_outbuf[0] = 0;
}

void DescriptorData::msdp_support(bool on) {
	log("INFO: MSDP support enabled for client %s.\n", host);
	m_msdp_support = on;
	msdp::ResetBooks(this);
	msdp_last_quests.clear();
	msdp_last_services.clear();
	kills.progress.clear();
	kills.revision = 0;
	msdp_last_combat.clear();
	msdp_last_group.clear();
	msdp_affects.reset();
	msdp_trade = {};
	msdp::ClearActions(this);
	msdp_view_ids.reset();
	msdp_room.delivered = 0;
}

void DescriptorData::msdp_add_report_variable(const std::string &name) {
	const bool first = m_msdp_requested_report.insert(name).second;
	if (name == journal::kState)
	{
		journal::Update(this, first);
		return;
	}
	if (name == msdp::kServices)
	{
		msdp::UpdateServices(this, first);
		return;
	}
	if (first && msdp::IsBook(name))
	{
		msdp::SendBook(this, name);
		return;
	}
	if (name == msdp::constants::ROOM_VIEW) {
		if (first) {
			msdp_room.delivered = 0;
		}
		msdp_update_room_view();
	} else if (name == msdp::constants::INVENTORY_VIEW || name == msdp::constants::CONTAINER_VIEW) {
		msdp_update_items();
	}
	else if (name == msdp::constants::KILL_PROGRESS)
	{
		msdp::UpdateKillProgress(this, first);
	}
	else if (name == msdp::constants::AFFECTS)
	{
		msdp_update_affects(first);
	}
	else if (name == msdp::constants::COMBAT_STATE || name == msdp::constants::GROUP)
	{
		msdp_update_combat();
	}
	else if (first && msdp_subscribed(name))
	{
		// Обычным переменным при первой подписке нужен текущий снимок.
		msdp::report(this, name);
	}
}

void DescriptorData::msdp_remove_report_variable(const std::string &name) {
	m_msdp_requested_report.erase(name);
	if (name == msdp::kServices)
	{
		msdp_last_services.clear();
	}
	if (name == journal::kState)
	{
		msdp_last_quests.clear();
	}
	if (msdp::IsBook(name))
	{
		msdp::ForgetBook(this, name);
		return;
	}
	if (name == msdp::constants::COMBAT_STATE)
	{
		msdp_last_combat.clear();
	}
	if (name == msdp::constants::GROUP)
	{
		msdp_last_group.clear();
	}
	if (name == msdp::constants::AFFECTS)
	{
		msdp_affects.reset();
	}
	if (name == msdp::constants::INVENTORY_VIEW) {
		msdp_view_ids.inventory.clear();
	}
	if (name == msdp::constants::INVENTORY_VIEW || name == msdp::constants::CONTAINER_VIEW) {
		msdp_view_ids.forget_bags();
	}
	if (name == msdp::constants::TRADE_VIEW) {
		msdp_trade = {};
	}
	if (!msdp_need_report(msdp::constants::COMBAT_STATE) && !msdp_need_report(msdp::constants::GROUP)
		&& !msdp_need_report(msdp::kServices)
		&& !msdp_need_report(msdp::constants::ROOM_VIEW) && !msdp_need_report(msdp::constants::ROOM_EVENT)
		&& !msdp_need_report(msdp::constants::CONTAINER_VIEW) && !msdp_need_report(msdp::constants::INVENTORY_VIEW)) {
		msdp_view_ids.reset();
	}
	if (name == msdp::constants::ROOM_VIEW) {
		msdp_room.delivered = 0;
	}
}

void DescriptorData::msdp_update_affects(bool requested)
{
	if (requested || msdp_subscribed(msdp::constants::AFFECTS))
	{
		msdp::SendAffects(this, requested);
	}
}

void DescriptorData::msdp_update_combat()
{
	if (msdp_subscribed(msdp::constants::COMBAT_STATE))
	{
		msdp::ReportSender(this).send_if_changed(msdp::CombatStateReporter::create(this), msdp_last_combat);
	}
	if (msdp_subscribed(msdp::constants::GROUP))
	{
		msdp::ReportSender(this).send_if_changed(msdp::GroupReporter::create(this), msdp_last_group);
	}
}

void DescriptorData::msdp_update_items() {
	journal::Update(this, false);
	msdp::UpdateServices(this, false);
	if (!m_msdp_support || !msdp_need_report(msdp::constants::INVENTORY_VIEW)) {
		return;
	}
	if (state != EConState::kPlaying || !character || character->desc != this || character->in_room == kNowhere) {
		msdp_view_ids.reset();
		return;
	}
	msdp_view_ids.observe(character.get(), character->in_room);
	msdp::UpdateItems(this);
}

void DescriptorData::msdp_update_room_view() {
	msdp_view_ids.prune_mobs();
	if (!m_msdp_support || !msdp_need_report(msdp::constants::ROOM_VIEW)) {
		return;
	}
	if (state != EConState::kPlaying || !character) {
		msdp_view_ids.reset();
		msdp_room.delivered = 0;
		return;
	}
	msdp::ReportSender(this).send(std::make_shared<msdp::RoomViewReporter>(this, true));
}

void DescriptorData::msdp_report(const std::string &name) {
	if (m_msdp_support && msdp_need_report(name)) {
		msdp::report(this, name);
	}
}

// Should be called periodically to update changing msdp variables.
// this is mostly to overcome complication of hunting every possible place affect are added/removed to/from char.
void DescriptorData::msdp_report_changed_vars() {
	if (!m_msdp_support || !character) {
		return;
	}

	if (msdp_subscribed(msdp::constants::KILL_PROGRESS))
	{
		msdp::UpdateKillProgress(this, false);
	}
	if (m_msdp_last_max_hit != character->get_real_max_hit()) {
		msdp_report(msdp::constants::MAX_HIT);
		m_msdp_last_max_hit = character->get_real_max_hit();
	}

	if (m_msdp_last_max_move != character->get_real_max_move()) {
		msdp_report(msdp::constants::MAX_MOVE);
		m_msdp_last_max_move = character->get_real_max_move();
	}
}

// Буква "ё" на раскладке ЙЦУКЕН сидит на месте апострофа, набрать ее игроку неудобно, и в игре ее
// не показывают: на границе вывода она превращается в "е". Замена живет здесь, внутри проходов
// перекодировки, которые тут и так делаются, поэтому отдельного прохода по тексту не появляется.
// KOI8-R: ё = 0xA3, Ё = 0xB3, е = 0xC5, Е = 0xE5.
namespace {
inline char NoYoKoi8(char c) {
	switch (static_cast<unsigned char>(c)) {
		case 0xA3: return static_cast<char>(0xC5);
		case 0xB3: return static_cast<char>(0xE5);
		default: return c;
	}
}
}   // namespace

void DescriptorData::string_to_client_encoding(const char *in_str, char *out_str) const {
	// В меню выбора кодировки образцы ENC_HINT_* уже закодированы каждый по-своему,
	// включая экранирование байта IAC для Telnet. Передаём их без изменений.
	if (state == EConState::kGetKeytable) {
		std::memmove(out_str, in_str, std::strlen(in_str) + 1);
		return;
	}

	// Легаси-кодировки клиентов заданы таблицами "байт KOI8-R -> байт целевой кодировки",
	// поэтому перед ними текст надо привести к KOI8-R. Под KOI8-R-рантаймом это тождество,
	// под UTF-8 - настоящая перекодировка (issue #3681). Для UTF-8-клиента ничего приводить
	// не нужно: см. case kCodePageUTF8 ниже.
	// Предохранитель. Всё нативное -- валидный UTF-8; если сюда пришло иное, значит текст
	// прочитан с диска мимо границы и игрок увидит кашу. Так уже уезжали экран справки
	// и список синонимов (issue #3681).
	//
	// Проверка -- полный разбор строки, быстрого выхода на латинице в is_valid нет. Замерено:
	// 436 нс на строку в 208 байт, около 477 МБ/с. Для легаси-клиентов это заметно дешевле
	// того, что тут и так делается (to_koi8 разбирает ту же строку, дальше побайтная таблица),
	// а объёмы вывода мада от такой скорости далеки.
	// Первая редакция этой строки печатала шестнадцать байт от начала буфера, и за неделю на
	// боевом не дала ни одного пригодного следа: начало у битой строки целое, а испорченный
	// байт лежит дальше -- в выводе было видно только "Online: NN" и приглашение выбрать
	// кодировку. Поэтому теперь дамп берется ВОКРУГ испорченного байта, со смещением и длиной
	// буфера, и к нему добавлено, в каком состоянии дескриптор и какая у него кодировка: без
	// этого нельзя отличить вывод до входа в игру от вывода играющему.
	const std::size_t bad = utf8::find_invalid(in_str);
	if (bad != std::string_view::npos) {
		static std::atomic<unsigned long> seen{0};
		const unsigned long n = seen.fetch_add(1);
		if (n < 10 || n % 10000 == 0) {
			const std::size_t len = std::strlen(in_str);
			const std::size_t from = bad > 12 ? bad - 12 : 0;
			const std::size_t to = std::min(len, bad + 13);
			std::string dump;
			char byte[8];
			for (std::size_t i = from; i < to; ++i) {
				// Испорченный байт помечен звездочкой, чтобы его не искать глазами по смещению.
				std::snprintf(byte, sizeof(byte), "%s%02x ",
							  i == bad ? "*" : "", static_cast<unsigned char>(in_str[i]));
				dump += byte;
			}
			log("SYSERR: клиенту уходит не-UTF-8 (#%lu) -- где-то пропущена граница чтения. "
				"Байт %zu из %zu, состояние '%s', кодировка %d, байты вокруг: %s",
				n + 1, bad, len, GetConDescription(state), static_cast<int>(keytable), dump.c_str());
		}
	}

	std::string koi8_text;
	if (keytable != kCodePageUTF8) {
		koi8_text = native_text::to_koi8(in_str);
		in_str = koi8_text.c_str();
	}

	switch (keytable) {
		case kCodePageAlt:
			for (; *in_str; *out_str = codepages::KtoA(NoYoKoi8(*in_str)), in_str++, out_str++);
			break;
		case kCodePageWin:
			for (; *in_str; in_str++, out_str++) {
				*out_str = codepages::KtoW(NoYoKoi8(*in_str));

				// 0xFF is cp1251 'я' and Telnet IAC, so escape it with another IAC
				if (*out_str == '\xFF') {
					*++out_str = '\xFF';
				}
			}
			break;

		case kCodePageWinzOld:
		case kCodePageWinzZ:
			// zMUD before 6.39 or after for backward compatibility  - replace я with z
			for (; *in_str; *out_str = codepages::KtoW2(NoYoKoi8(*in_str)), in_str++, out_str++);
			break;

		case kCodePageWinz:
			// zMUD after 6.39 and CMUD support 'я' but with some issues
			for (; *in_str; in_str++, out_str++) {
				*out_str = codepages::KtoW(NoYoKoi8(*in_str));

				// 0xFF is cp1251 'я' and Telnet IAC, so escape it with antother IAC
				// also there is a bug in zMUD, meaning we need to add an extra byte
				if (*out_str == '\xFF') {
					*++out_str = '\xFF';
					// make it obvious to other clients something is wrong
					*++out_str = '?';
				}
			}
			break;

		case kCodePageUTF8:
			// Anton Gorev (2016-04-25): we have to be careful. String in UTF-8 encoding may
			// contain character with code 0xff which telnet interprets as IAC.
			// II:  FE and FF were never defined for any purpose in UTF-8, we are safe
			// Рантайм в UTF-8 - отдаём как есть. Перекодировка тут испортила бы текст
			// (именно так и выглядела первая флип-сборка). Копируем сами, а не strcpy, чтобы по
			// дороге сменить "ё" на "е" (D1 91 -> D0 B5, D0 81 -> D0 95): длины совпадают, буфер
			// вызывающего не растет, лишнего прохода по строке нет -- копирование тут и так было.
			for (; *in_str; ++in_str, ++out_str) {
				const auto first = static_cast<unsigned char>(in_str[0]);
				const auto second = static_cast<unsigned char>(in_str[1]);
				if ((first == 0xD1 && second == 0x91) || (first == 0xD0 && second == 0x81)) {
					*out_str++ = static_cast<char>(0xD0);
					*out_str = static_cast<char>(second == 0x91 ? 0xB5 : 0x95);
					++in_str;
					continue;
				}
				*out_str = *in_str;
			}
			*out_str = '\0';
			break;

		default:
			for (; *in_str; *out_str = NoYoKoi8(*in_str), in_str++, out_str++);
			break;
	}

	if (keytable != kCodePageUTF8) {
		*out_str = '\0';
	}
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :