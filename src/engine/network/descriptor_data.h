/**
 \authors Created by Sventovit
 \date 26.05.2021.
 \brief Интерфейс DescriptorData
 \details Заголовок/интерфейс класса, описывающего состояние соединения клиента с севером.
*/
#ifndef BYLINS_SRC_STRUCTS_DESCRIPTOR_DATA_H_
#define BYLINS_SRC_STRUCTS_DESCRIPTOR_DATA_H_

#include "gameplay/communication/boards/boards_types.h"
#include "engine/structs/structs.h"
#include "engine/core/sysdep.h"
#include "engine/core/iosystem.h"
#include "engine/core/conf.h"
#include "utils/utils_string.h"

#include "gameplay/statistics/combat_log.h"
#include "engine/network/msdp/msdp_view_ids.h"
#include "engine/network/msdp/msdp_kills.h"
#include "engine/network/msdp/msdp_trade.h"

#include <string>

namespace msdp {
struct BookState;
}

namespace Glory {
	class spend_glory;
}
namespace GloryConst {
	struct glory_olc;
}
namespace NamedStuff {
	struct stuff_node;
}
namespace vedun {
	struct Session;
}
namespace msdp
{
	struct AffectSnapshot;
}
namespace MapSystem {
	struct Options;
}
namespace  obj_sets_olc {
	class sedit;
}

namespace msdp {
struct ActionState;
struct ServiceState;
}

enum class EConState : uint8_t {
  kPlaying = 0,        // Playing - Nominal state //
  kClose = 1,            // Disconnecting     //
  kGetName = 2,        // By what name ..?     //
  kNameConfirm = 3,    // Did I get that right, x?   //
  kPassword = 4,        // Password:         //
  kNewpasswd = 5,        // Give me a password for x   //
  kCnfpasswd = 6,        // Please retype password: //
  kQsex = 7,            // Sex?           //
  kQclass = 8,        // Class?         //
  kRmotd = 9,            // PRESS RETURN after MOTD //
  kMenu = 10,            // Your choice: (main menu)   //
  kExdesc = 11,        // Enter a new description:   //
  kChpwdGetOld = 12, // Changing passwd: get old   //
  kChpwdGetNew = 13, // Changing passwd: get new   //
  kChpwdVrfy = 14,    // Verify new password     //
  kDelcnf1 = 15,        // Delete confirmation 1   //
  kDelcnf2 = 16,        // Delete confirmation 2   //
  kDisconnect = 17,    // In-game disconnection   //
  kOedit = 18,        //. OLC mode - object edit     . //
  kRedit = 19,        //. OLC mode - room edit       . //
  kZedit = 20,        //. OLC mode - zone info edit  . //
  kMedit = 21,        //. OLC mode - mobile edit     . //
  kTrigedit = 22,        //. OLC mode - trigger edit    . //
  kName2 = 23,
  kName3 = 24,
  kName4 = 25,
  kName5 = 26,
  kName6 = 27,
  kQreligion = 28,
  kRace = 29,
//	kLows = 30,	// не используется
  kGetKeytable = 31,
  kGetEmail = 32,
  kRollStats = 33,
  kMredit = 34,        // OLC mode - make recept edit //
  kQkin = 35,
  kWriteNote = 36,		// пишет записку
//	kQclass = 37,		// Удалено, номер можно использовать
  kMapMenu = 38,
//	kColor = 39,	// не используется
  kWriteboard = 40,        // написание на доску
  kClanedit = 41,            // команда house
  kNewChar = 42,
  kSpendGlory = 43,        // вливание славы через команду у чара
  kResetStats = 44,        // реролл статов при входе в игру
  kBirthplace = 45,        // выбираем где начать игру
  kWriteMod = 46,        // пишет клановое сообщение дня
  kGloryConst = 47,        // вливает славу2
  kNamedStuff = 48,        // редактирует именной стаф
  kResetKin = 49,        // выбор расы после смены/удаления оной (или иного испоганивания значения)
  kResetRace = 50,        // выбор РОДА посла смены/сброса оного
  kConsole = 51,            // Интерактивная скриптовая консоль
  kGetScreenWidth = 52,     // Ширина экрана при создании персонажа
  kMenuStats = 53,        // оплата сброса стартовых статов из главного меню
  kSedit = 54,            // sedit - редактирование сетов
  kResetReligion = 55,    // сброс религии из меню сброса статов
  kRandomNumber = 56,    // Verification code entry: where player enter the game from new location
  kInit = 57,               // just connected
  kAdminAPI = 58,           // Admin API connection
  kVedun = 59,              // Vedun data editor (issue.vedun-editor)
  kAgreement = 60           // согласие с пользовательским соглашением при создании персонажа
};
// Номера оставлены, чтобы было удобней ориентироваться в списке описаний -- Svent
// не забываем отражать новые состояния в connection_descriptions -- Krodo

const char *GetConDescription(EConState state);

struct DescriptorData {
	DescriptorData();

	void msdp_support(bool on);
	void msdp_add_report_variable(const std::string &name);
	void msdp_remove_report_variable(const std::string &name);
	bool msdp_need_report(const std::string &name) {
		return m_msdp_requested_report.find(name) != m_msdp_requested_report.end();
	}
	bool msdp_subscribed(const std::string &name) {
		return m_msdp_support && state == EConState::kPlaying && character && msdp_need_report(name);
	}
	void msdp_report(const std::string &name);
	void msdp_report_changed_vars();
	void msdp_update_room_view();
	void msdp_update_combat();
	std::shared_ptr<msdp::ActionState> msdp_actions;
	std::string msdp_last_combat;
	std::string msdp_last_group;
	std::string msdp_last_quests;
	std::shared_ptr<msdp::ServiceState> msdp_services;
	std::string msdp_last_services;
	msdp::KillState kills;
	void msdp_update_items();
	bool msdp_enabled() const { return m_msdp_support; }
	msdp::CharacterViewLimit msdp_character_view_limit;
	mutable msdp::ViewIds msdp_view_ids;
	struct RoomSnapshot {
		std::string payload;
		std::uint64_t revision{};
		std::uint64_t delivered{};
	};
	mutable RoomSnapshot msdp_room;
	std::shared_ptr<msdp::AffectSnapshot> msdp_affects;
	void msdp_update_affects(bool requested = false);
	combat_log::Journal combat_journal;
	std::uint64_t msdp_event_id{};
	std::uint64_t msdp_event_seq{};
	msdp::TradeViews msdp_trade;
	std::shared_ptr<msdp::BookState> msdp_books;

	void string_to_client_encoding(const char *in_str, char *out_str) const;
	auto get_character() const { return original ? original : character; }

	socket_t descriptor{};    // file descriptor for socket    //
	char host[kHostLength + 1]{};    // hostname          //
	int bad_pws;        // number of bad pw attemps this login //
	int idle_tics;        // tics idle at password prompt     //
	EConState state;        // state of 'connectedness'    //
	int desc_num;        // unique num assigned to desc      //
	time_t input_time;
	time_t login_time;    // when the person connected     //
	char *showstr_head;    // for keeping track of an internal str   //
	char **showstr_vector;    // for paging through texts      //
	int showstr_count;        // number of pages to page through  //
	int showstr_page;        // which page are we currently showing?   //
	utils::AbstractStringWriter::shared_ptr writer;        // for the modify-str system     //
	size_t max_str;        //      -        //
	char *backstr;        // added for handling abort buffers //
	int mail_to;        // uid for mail system
	int has_prompt;        // is the user at a prompt?             //
	char inbuf[kMaxRawInputLength]{};    // buffer for raw input    //
	char last_input[kMaxInputLength]{};    // the last input       //
	char small_outbuf[kSmallBufsize]{};    // standard output buffer      //
	char *output;        // ptr to the current output buffer //
	char **history;        // History of commands, for ! mostly.  //
	int history_pos;        // Circular array position.      //
	size_t bufptr;            // ptr to end of current output  //
	size_t bufspace;        // space left in the output buffer  //
	struct iosystem::TextBlock *large_outbuf;    // ptr to large buffer, if we need it //
	// Байты, уже готовые к отправке, которые сокет не взял: ядро ответило «занято». Уходят
	// первыми, когда сокет снова готов. При включённом MCCP тут лежат УЖЕ СЖАТЫЕ байты --
	// пересжать их нельзя, поток deflate продолжается с того места, где остановился.
	std::string pending_output;
	// До конца такта копим текст и пакеты MSDP вместе, чтобы сжать их за один проход.
	std::string mccp_output;
	bool HasOutputTail() const
	{
		return !pending_output.empty() || !mccp_output.empty();
	}
	struct iosystem::TextBlocksQueue input;            // q of unprocessed input     //

	std::shared_ptr<CharData> character;    // linked to char       //
	std::shared_ptr<CharData> original;    // original char if switched     //

	DescriptorData *snooping;    // Who is this char snooping  //
	DescriptorData *snoop_by;    // And who is snooping this char //
	DescriptorData *next;    // link to next descriptor     //
	struct olc_data *olc;    //. OLC info - defined in olc.h   . //
	ubyte keytable;
	int options;        // descriptor flags       //
	z_stream *deflate;    // compression engine        //
	int mccp_version;
	unsigned long ip; // ип адрес в виде числа для внутреннего пользования
	std::weak_ptr<Boards::Board> board; // редактируемая доска
	Message::shared_ptr message; // редактируемое сообщение
	std::shared_ptr<vedun::Session> vedun_session; // Vedun editor session (issue.vedun-editor)
	std::shared_ptr<struct ClanOLC> clan_olc; // редактирование привилегий клана
	std::shared_ptr<struct ClanInvite> clan_invite; // приглашение в дружину
	bool registered_email; // чтобы не шарить каждую секунду по списку мыл
	FILE *pers_log; // чтобы не открывать файл на каждую команду чара при персональном логе
	std::shared_ptr<class Glory::spend_glory> glory; // вливание славы
	std::shared_ptr<GloryConst::glory_olc> glory_const; // вливание славы2
	std::shared_ptr<NamedStuff::stuff_node> named_obj;    // редактируемая именная шмотка
	ObjVnum cur_vnum;                    // текущий внум именной шмотки (и что ЭТО тут делает?! убрать)
	ObjVnum old_vnum;                    // старый внум именной шмотки
	std::shared_ptr<MapSystem::Options> map_options; // редактирование опций режима карты
	bool snoop_with_map; // показывать снуперу карту цели с опциями самого снупера
	std::shared_ptr<obj_sets_olc::sedit> sedit; // редактирование сетов
	bool mxp{}; // Для MXP

	// Admin API support
	bool admin_api_mode{}; // Admin API connection (JSON protocol)
	bool admin_api_authenticated{}; // Admin API authenticated flag
	std::string admin_api_large_buffer; // Buffer for large JSON messages
	long admin_user_id{}; // Authenticated user ID (UID)
	std::string admin_user_name; // Authenticated user name

	// Размер окна клиента, присланный по NAWS (telnet window size). Нули -- клиент
	// не сообщал. Держим на соединении: NAWS приходит до входа в игру, а применять
	// его есть к кому только после выбора персонажа.
	int naws_width{};
	int naws_height{};

 private:
	bool m_msdp_support;

	std::unordered_set<std::string> m_msdp_requested_report;
	int m_msdp_last_max_hit, m_msdp_last_max_move;
};

#endif //BYLINS_SRC_STRUCTS_DESCRIPTOR_DATA_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
