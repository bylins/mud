#include "engine/db/global_objects.h"
#include "utils/utils.h"
#include "engine/structs/structs.h"
#include "engine/core/comm.h"
#include "administration/privilege.h"
#include "gameplay/mechanics/minions.h"
#include "engine/entities/char_data.h"
#include "utils/native_text.h"
#include "utils/utils_string.h"
#include "engine/ui/color.h"
#include "backtrace.h"
#include "utils/accum_profiler.h"

#include <iostream>
#include <ctime>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <fmt/chrono.h>
#include <fmt/format.h>

#include <ctime>

#if defined(__clang__) || defined(__CYGWIN__) || \
    (defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 13)
#define HAS_TIME_ZONE 0
#else
#define HAS_TIME_ZONE 1
#endif

/**
* Файл персонального лога терь открывается один раз за каждый вход плеера в игру.
* Дескриптор открытого файла у плеера же и хранится (закрывает при con_close).
*/
// дескрипторы открытых файлов логов для сброса буфера при креше
std::list<FILE *> opened_files;

namespace {
// Запись логов, которые идут прямо в файл мимо LogManager (shop/olc/imm и персональные).
// Лог лежит в нативной кодировке, поэтому текст уходит как есть (issue #3787).
void vfprintf_native(FILE *file, const char *format, va_list args) {
	va_list measure;
	va_copy(measure, args);
	const int need = vsnprintf(nullptr, 0, format, measure);
	va_end(measure);
	if (need < 0) {
		return;
	}
	std::string text(static_cast<std::size_t>(need) + 1, '\0');
	vsnprintf(&text[0], text.size(), format, args);
	text.resize(static_cast<std::size_t>(need));
	fputs(text.c_str(), file);
}
}  // namespace

void pers_log(CharData *ch, const char *format, ...) {
	if (!ch) {
		log("NULL character resieved! (%s %s %d)", __FILE__, __func__, __LINE__);
		return;
	}

	if (!format) {
		format = "SYSERR: pers_log received a NULL format.";
	}

	if (!ch->desc->pers_log) {
		char filename[256];
		// Имя файла персонального лога строится из байтов KOI8-R, как и до миграции
		// (issue #3681).
		std::string name = GET_NAME(ch);
		CreateFileName(name);
		snprintf(filename, sizeof(filename), "%s/perslog/%s.log", runtime_config.log_dir().c_str(), name.c_str());
		ch->desc->pers_log = fopen(filename, "a");
		if (!ch->desc->pers_log) {
			log("SYSERR: error open %s (%s %s %d)", filename, __FILE__, __func__, __LINE__);
			return;
		}
		opened_files.push_back(ch->desc->pers_log);
	}

	write_time(ch->desc->pers_log);
	va_list args;
	va_start(args, format);
	vfprintf_native(ch->desc->pers_log, format, args);
	va_end(args);
	fprintf(ch->desc->pers_log, "\n");
}

// Файл для вывода
FILE *logfile = nullptr;

static std::string make_timestamp() {
#if HAS_TIME_ZONE
    // Зону берём один раз за запуск: current_zone() в libstdc++ на каждый вызов лезет в
    // tzdb и делает read_symlink по "/etc/localtime", то есть сисколл на КАЖДУЮ строку лога.
    // В issue #4083 процесс поймали отладчиком ровно там: зациклившийся DieFollower писал
    // строку за строкой, и весь сервер стоял в чтении симлинка.
    // Переход на летнее время и обратно это не ломает: смещение считает zoned_time по
    // правилам зоны для конкретного момента. Не подхватится только смена самой зоны хоста --
    // тогда нужен рестарт, что для боевого сервера приемлемо.
    static const std::chrono::time_zone *const time_zone = []() -> const std::chrono::time_zone * {
        try {
            return std::chrono::current_zone();
        }
        catch (const std::runtime_error &) {
            puts("SYSERR: failed to get local timezone.");
            return nullptr;
        }
    }();
    if (!time_zone) {
        return {};
    }
    const auto utc_now = std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::system_clock::now());
    const auto now = std::chrono::zoned_time{time_zone, utc_now};
    // fmt v12 не имеет formatter'а для zoned_time / local_time напрямую,
    // подсовываем локальное time_point под видом sys_time -- для
    // спецификаторов %Y-%m-%d %T fmt смотрит только на time_since_epoch.
    const auto local_as_sys = std::chrono::sys_time<std::chrono::milliseconds>{
        now.get_local_time().time_since_epoch()};
    return fmt::format("{:%Y-%m-%d %T}", local_as_sys);
#else
    const auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::system_clock::now());
    const auto time_t_now = std::chrono::system_clock::to_time_t(now);
    auto* local_tm = std::localtime(&time_t_now);
    if (!local_tm) {
        puts("SYSERR: failed to get local time.");
        return {};
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    char time_str[64];
    std::strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", local_tm);
    std::snprintf(time_str + std::strlen(time_str), sizeof(time_str) - std::strlen(time_str), ".%03lld", static_cast<long long>(ms.count()));
    return time_str;
#endif
}

static std::string format_log_message(const char *format, va_list args) {
    const std::string ts = make_timestamp();
    if (ts.empty()) {
        return {};
    }

    va_list args_copy;
    va_copy(args_copy, args);
    const int len = vsnprintf(nullptr, 0, format, args_copy);
    va_end(args_copy);

    if (len < 0) {
        puts("SYSERR: failed to format log message.");
        return {};
    }

    std::string msg(len, '\0');
    va_copy(args_copy, args);
    vsnprintf(&msg[0], len + 1, format, args_copy);
    va_end(args_copy);

    return ts + " :: " + msg;
}

// Имя потока, которое уезжает в атрибут log_type: по нему FileLogSender выбирает
// файл, а Loki кладёт его в structured metadata (фильтр `| log_type="trade"`).
static const char* stream_name_for_stream(EOutputStream stream) {
	switch (stream) {
		case SYSLOG:    return "syslog";
		case ERRLOG:    return "errlog";
		case IMLOG:     return "imlog";
		case MSDP_LOG:  return "msdp";
		case MONEY_LOG: return "money";
		default:        return "syslog";
	}
}

static const char* stream_name_for_file(FILE* file) {
	for (int i = 0; i <= LAST_LOG; i++) {
		const auto stream = static_cast<EOutputStream>(i);
		if (runtime_config.logs(stream).handle() == file) {
			return stream_name_for_stream(stream);
		}
	}
	return "syslog";
}


void vlog(const char *format, va_list args, FILE *logfile) {
	utils::CAccumScope profile_scope(utils::ViolenceProfiler(), "syslog");
	if (!runtime_config.logging_enabled()) {
		return;
	}

	if (logfile == nullptr) {
		debug::backtrace(runtime_config.logs(SYSLOG).handle());
		puts("SYSERR: Using log() before stream was initialized!");
		return;
	}

	if (format == nullptr) {
		format = "SYSERR: log() received a NULL format.";
	}

	const std::string message = format_log_message(format, args);
	if (message.empty()) {
		return;
	}

	const char* stream_name = stream_name_for_file(logfile);
	logging::LogManager::Info(message, {{"log_type", stream_name}});
}

void vlog(const char *format, va_list args) {
	vlog(format, args, ::logfile);
}

void vlog(const EOutputStream steam, const char *format, va_list rargs) {
	utils::CAccumScope profile_scope(utils::ViolenceProfiler(), "syslog");
	if (!runtime_config.logging_enabled()) {
		return;
	}

	if (format == nullptr) {
		format = "SYSERR: log() received a NULL format.";
	}

	va_list args;
	va_copy(args, rargs);
	const std::string message = format_log_message(format, args);
	va_end(args);
	if (message.empty()) {
		return;
	}

	logging::LogManager::Info(message, {{"log_type", stream_name_for_stream(steam)}});
}

void log_event(const char *log_type, const std::map<std::string, std::string> &attributes, const char *format, ...) {
	if (!runtime_config.logging_enabled()) {
		return;
	}

	if (format == nullptr) {
		format = "SYSERR: log_event() received a NULL format.";
	}

	va_list args;
	va_start(args, format);
	const std::string message = format_log_message(format, args);
	va_end(args);
	if (message.empty()) {
		return;
	}

	// Атрибуты уходят в OTLP как structured metadata (Loki умеет по ним фильтровать
	// и агрегировать без regex). Пишется ли событие ещё и в файл, решает
	// FileLogSender по log_type: у чисто телеметрических типов файла нет.
	std::map<std::string, std::string> attrs(attributes);
	attrs["log_type"] = log_type ? log_type : "syslog";
	logging::LogManager::Info(message, attrs);
}

void log(std::string format) {
	log("%s", format.c_str());
} 

void log(FILE *log, const char *format, ...) {
	va_list args;
	va_start(args, format);
	vlog(format, args, log);
	va_end(args);
}

void log(const char *format, ...) {
	va_list args;
	va_start(args, format);
	vlog(format, args, ::logfile);
	va_end(args);
}

void shop_log(const char *format, ...) {
	const auto filename = runtime_config.log_dir() + "/shop.log";

	FILE *file = fopen(filename.c_str(), "a");
	if (!file) {
		log("SYSERR: can't open %s!", filename.c_str());
		return;
	}

	if (!format)
		format = "SYSERR: olc_log received a NULL format.";

	write_time(file);
	va_list args;
	va_start(args, format);
	vfprintf_native(file, format, args);
	va_end(args);
	fprintf(file, "\n");

	fclose(file);
}

void olc_log(const char *format, ...) {
	const auto filename = runtime_config.log_dir() + "/olc.log";

	FILE *file = fopen(filename.c_str(), "a");
	if (!file) {
		log("SYSERR: can't open %s!", filename.c_str());
		return;
	}

	if (!format)
		format = "SYSERR: olc_log received a NULL format.";

	write_time(file);
	va_list args;
	va_start(args, format);
	vfprintf_native(file, format, args);
	va_end(args);
	fprintf(file, "\n");

	fclose(file);
}

void vedun_log(const char *format, ...) {
	const auto filename = runtime_config.log_dir() + "/vedun.log";

	FILE *file = fopen(filename.c_str(), "a");
	if (!file) {
		log("SYSERR: can't open %s!", filename.c_str());
		return;
	}

	if (!format)
		format = "SYSERR: vedun_log received a NULL format.";

	write_time(file);
	va_list args;
	va_start(args, format);
	vfprintf_native(file, format, args);
	va_end(args);
	fprintf(file, "\n");

	fclose(file);
}

void imm_log(const char *format, ...) {
	const auto filename = runtime_config.log_dir() + "/imm.log";

	FILE *file = fopen(filename.c_str(), "a");
	if (!file) {
		log("SYSERR: can't open %s!", filename.c_str());
		return;
	}

	if (!format)
		format = "SYSERR: imm_log received a NULL format.";

	write_time(file);
	va_list args;
	va_start(args, format);
	vfprintf_native(file, format, args);
	va_end(args);
	fprintf(file, "\n");

	fclose(file);
}

void err_log(const char *format, ...) {
	static char buf_[kMaxRawInputLength];
	int cnt = snprintf(buf_, sizeof(buf_), "SYSERROR: ");

	va_list args;
	va_start(args, format);
	vsnprintf(buf_ + cnt, sizeof(buf_) - cnt, format, args);
	va_end(args);

	if (ErrLogCapture *capture = ErrLogCapture::Current()) {
		capture->Add(buf_ + cnt);
		return;
	}
	mudlog(buf_, LGH, kLvlImmortal, SYSLOG, true);
}

namespace {
ErrLogCapture *current_err_log_capture = nullptr;
}

ErrLogCapture::ErrLogCapture() : previous_(current_err_log_capture) {
	current_err_log_capture = this;
}

ErrLogCapture::~ErrLogCapture() {
	current_err_log_capture = previous_;
}

ErrLogCapture *ErrLogCapture::Current() {
	return current_err_log_capture;
}


void fatal_log(const char *format, ...) {
	char buf_[kMaxRawInputLength];

	va_list args;
	va_start(args, format);
	vsnprintf(buf_, sizeof(buf_), format, args);
	va_end(args);

	// Print to stderr so the user sees the error when running from terminal
	fprintf(stderr, "FATAL: %s\n", buf_);

	// Also write to syslog for post-mortem analysis
	log("FATAL: %s", buf_);

	exit(1);
}

void ip_log(const char *ip) {
	FILE *iplog;

	const auto ip_log_path = runtime_config.log_dir() + "/ip.log";
	if (!(iplog = fopen(ip_log_path.c_str(), "a"))) {
		log("SYSERR: %s", ip_log_path.c_str());
		return;
	}

	fprintf(iplog, "%s\n", ip);
	fclose(iplog);
}

// Лог неудачных входов в админ-панель (Admin API) для fail2ban (issue #3388).
// Формат строки языконезависимый и стабильный для разбора:
//   <дата> :: accesadminpanel: login failed ip=<IP> user='<name>'
void admin_panel_access_log(const char *ip, const char *username) {
	const auto filename = runtime_config.log_dir() + "/accesadminpanel.log";

	FILE *file = fopen(filename.c_str(), "a");
	if (!file) {
		log("SYSERR: can't open %s!", filename.c_str());
		return;
	}

	write_time(file);
	fprintf(file, "accesadminpanel: login failed ip=%s user='%s'\n",
			ip && *ip ? ip : "unknown",
			username ? username : "");
	fclose(file);
}

/*
 * Перегрузка функции mudlog, которая первым параметром вместо char *, принимает строку
 */
void mudlog(std::string str, LogMode type, int level, EOutputStream channel, bool file) {
	mudlog(str.c_str(), type, level, channel, file);
}

/*
* mudlog -- log mud messages to a file & to online imm's syslogs
* file - номер файла для вывода (0..NLOG), -1 не выводить в файл
*/
void mudlog(const char *str, LogMode type, int level, EOutputStream channel, bool file) {
	char tmpbuf[kMaxStringLength];
	DescriptorData *i;

	if (str == nullptr) {
		return;        // eh, oh well.
	}

	if (channel < 0 || channel > LAST_LOG) {
		return;
	}

	if (file) {
		const auto log = runtime_config.logs(channel).handle();
		::log(log, "%s", str);
	}

	if (level < 0) {
		return;
	}

	char time_buf[20];
	time_t ct = time(0);
	strftime(time_buf, sizeof(time_buf), "%d-%m-%y %H:%M:%S", localtime(&ct));
	// \r\n добавляем после переноса по ширине; в файл строка уже ушла сырой выше
	snprintf(tmpbuf, sizeof(tmpbuf), "[%s][ %s ]", time_buf, str);
	for (i = descriptor_list; i; i = i->next) {
		if  (i->state != EConState::kPlaying || i->character->IsNpc())    // switch
			continue;
		if (GET_LOGS(i->character)[channel] < type && type != DEF)
			continue;
		if (type == DEF && GetRealLevel(i->character) < kLvlImmortal && !i->character->IsFlagged(EPrf::kCoderinfo))
			continue;
		if (GetRealLevel(i->character) < level && !i->character->IsFlagged(EPrf::kCoderinfo))
			continue;
		if (i->character->IsFlagged(EPlrFlag::kWriting) || i->character->IsFlagged(EPlrFlag::kFrozen))
			continue;

		SendMsgToChar(kColorGrn, i->character.get());
		// переносим строку лога по ширине вывода бога (stringLength == 0 -- без переноса)
		SendMsgToChar(utils::WrapText(tmpbuf, i->character->player_specials->saved.stringLength) + "\r\n",
				i->character.get());
		SendMsgToChar(kColorNrm, i->character.get());
	}
}

void mudlog_python(const std::string &str, LogMode type, int level, const EOutputStream channel, int file) {
	mudlog(str.c_str(), type, level, channel, file);
}

void hexdump(FILE *file, const char *ptr, size_t buflen, const char *title/* = nullptr*/) {
	unsigned char *buf = (unsigned char *) ptr;
	size_t i, j;

	if (nullptr != title) {
		fprintf(file, "%s\n", title);
	}

	fprintf(file, "        | 00 01 02 03 04 05 06 07 08 09 0a 0b 0c 0d 0e 0f\n");
	fprintf(file, "--------+------------------------------------------------\n");

	for (i = 0; i < buflen; i += 16) {
		fprintf(file, "%06zx: | ", i);
		for (j = 0; j < 16; j++) {
			if (i + j < buflen) {
				fprintf(file, "%02x ", buf[i + j]);
			} else {
				fprintf(file, "   ");
			}
		}

		fprintf(file, " ");
		for (j = 0; j < 16; j++) {
			if (i + j < buflen) {
				fprintf(file, "%c", isprint(buf[i + j]) ? buf[i + j] : '.');
			}
		}
		fprintf(file, "\n");
	}
}

// * Чтобы не дублировать создание даты в каждом виде лога.
void write_time(FILE *file) {
	char time_buf[20];
	time_t ct = time(0);
	strftime(time_buf, sizeof(time_buf), "%d-%m-%y %H:%M:%S", localtime(&ct));
	fprintf(file, "%s :: ", time_buf);
}

void Logger::operator()(const char *format, ...) {
	const size_t BUFFER_SIZE = 4096;

	va_list args;
	va_start(args, format);
	char buffer[BUFFER_SIZE];
	char *p = buffer;
	size_t free_space = BUFFER_SIZE;

	std::string prefix;
	for (const auto &part : m_prefix) {
		prefix += part;
	}
	const size_t plength = std::min(BUFFER_SIZE, prefix.length());
	strncpy(p, prefix.c_str(), plength - 1);
	free_space -= plength;
	p += plength;

	const size_t length = vsnprintf(p, free_space, format, args);
	va_end(args);

	if (free_space <= length) {
		const char truncated[] = "[TRUNCATED]\n";
		strncpy(buffer + BUFFER_SIZE - sizeof(truncated), truncated, (size_t)sizeof(truncated));
	}

	// Use the following line to redirect crafts log into syslog:
	if (false) {
		::log("%s", buffer);
	} else {
		// instead of output just onto console:
		const auto syslog_converter = runtime_config.syslog_converter();
		if (syslog_converter) {
			// Таблицы koi_to_win/koi_to_alt индексируются koi8-байтами, а текст у нас
			// нативный, поэтому приводим его к KOI8-R прямо перед подстановкой (#3787).
			std::string legacy = native_text::to_koi8(std::string(buffer, length));
			syslog_converter(legacy.data(), static_cast<int>(legacy.size()));
			std::cerr << legacy;
		} else {
			std::cerr << buffer;
		}
	}
}

OutputThread::OutputThread(const std::size_t queue_size) :
	m_output_queue(queue_size),
	m_destroying(false) {
	m_thread.reset(new std::thread(&OutputThread::output_loop, this));
}

OutputThread::~OutputThread() {
	m_destroying = true;
	m_output_queue.destroy();

	m_thread->join();
}

namespace {
void output_message(const char *message, FILE *file) {
	fputs(message, file);
	fputs("\n", file);
}
}

void OutputThread::output_loop() {
	while (!m_destroying || !m_output_queue.empty()) {
		message_t message;
		if (m_output_queue.pop(message)) {
			if (!runtime_config.log_stderr().empty()) {
				const auto syslog_converter = runtime_config.syslog_converter();
				if (syslog_converter) {
					// То же, что и выше: таблица ждёт koi8-байты, текст в очереди нативный.
					std::string legacy = native_text::to_koi8(std::string(message.text.get(), message.size));
					syslog_converter(legacy.data(), static_cast<int>(legacy.size()));
					output_message(legacy.c_str(), message.channel);
					continue;
				}
			}

			output_message(message.text.get(), message.channel);
		}
	}
}

// issue.chardata-cleaning: was CharData::send_to_TC -- a tester/coder/impl debug channel.
void SendToTC(CharData *ch, bool to_impl, bool to_tester, bool to_coder, const char *msg, ...) {
	bool needSend = false;
	// проверка на ситуацию "чармис стоит, хозяина уже нет с нами"
	if (IsCharmice(ch) && !ch->has_master()) {
		mudlog(fmt::format("[WARNING] SendToTC. Чармис без хозяина: {}", ch->get_name()), CMP, kLvlGod, SYSLOG, true);
		return;
	}
	if ((IsCharmice(ch) && ch->get_master()->IsNpc()) //если это чармис у нпц
		|| (ch->IsNpc() && !IsCharmice(ch))) //просто непись
		return;

	if (to_impl &&
		(privilege::IsImpl(ch) || (IsCharmice(ch) && privilege::IsImpl(ch->get_master()))))
		needSend = true;
	if (!needSend && to_coder &&
		(ch->IsFlagged(EPrf::kCoderinfo) || (IsCharmice(ch) && (ch->get_master()->IsFlagged(EPrf::kCoderinfo)))))
		needSend = true;
	if (!needSend && to_tester &&
		(ch->IsFlagged(EPrf::kTester) || (IsCharmice(ch) && (ch->get_master()->IsFlagged(EPrf::kTester)))))
		needSend = true;
	if (!needSend)
		return;

	va_list args;
	char tmpbuf[kMaxStringLength];

	va_start(args, msg);
	vsnprintf(tmpbuf, sizeof(tmpbuf), msg, args);
	va_end(args);

	if (tmpbuf[0] == '\0') {
		mudlog("[WARNING] SendToTC. Передано пустое сообщение", BRF, kLvlGod, SYSLOG, true);
		return;
	}
	// проверка на нпц была ранее. Шлем хозяину чармиса или самому тестеру
	SendMsgToChar(tmpbuf, IsCharmice(ch) ? ch->get_master() : ch);
}

/* vim: set ts=4 sw=4 tw=0 noet syntax=cpp :*/
