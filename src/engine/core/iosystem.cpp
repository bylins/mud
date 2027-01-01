/**
\file iosystem.cpp - a part of the Bylins engine.
\authors Created by Sventovit.
\date 15.09.2024.
\brief Система ввода-вывода.
\detail Сетевой ввод-вывод: получение команд от пользователей и отправка ответов сервера.
*/

#include "engine/core/iosystem.h"
#include "utils/native_text.h"
#include <cstring>
#include <string_view>
#include "gameplay/core/experience.h"
#include "administration/privilege.h"
#include "utils/utils_encoding.h"
#include "utils/grammar/gender.h"
#include "gameplay/mechanics/sight.h"

#include "engine/entities/char_data.h"
#include "gameplay/abilities/timed_abilities.h"
#include "gameplay/abilities/feat_messages.h"
#include "engine/network/descriptor_data.h"
#include "engine/ui/cmd/do_mode.h"   // ApplyNawsScreenSize и границы размеров экрана
#include "engine/network/naws.h"
#include "engine/network/msdp/msdp.h"
#include "engine/ui/color.h"
#include "utils/logger.h"
#include "utils/utils.h"
#include "utils/utils_string.h"
#include "engine/db/global_objects.h"
#include "engine/network/msdp/msdp_constants.h"
#include "gameplay/core/game_limits.h"

#include <fmt/format.h>


namespace iosystem {

int buf_largecount = 0;        // # of large buffers which exist
int buf_overflows = 0;        // # of overflows of output
int buf_switches = 0;        // # of switches from small to large buf
int buf_deferred = 0;        // # of times the socket left a tail behind
int buf_stalled = 0;        // # of connections closed by the pending-tail cap
struct TextBlock *bufpool = nullptr;    // pool of large output buffers
unsigned long int number_of_bytes_read = 0;
unsigned long int number_of_bytes_written = 0;

const char str_goahead[] = {(char) IAC, (char) GA, 0};

#if defined(HAVE_ZLIB)
/*
 * MUD Client for Linux and mcclient compression support.
 * "The COMPRESS option (unofficial and completely arbitary) is
 * option 85." -- mcclient documentation as of Dec '98.
 *
 * [ Compression protocol documentation below, from Compress.cpp ]
 *
 * Server sends  IAC WILL COMPRESS
 * We reply with IAC DO COMPRESS
 *
 * Later the server sends IAC SB COMPRESS WILL SE, and immediately following
 * that, begins compressing
 *
 * Compression ends on a Z_STREAM_END, no other marker is used
 */

int mccp_start(DescriptorData *t, int ver);
int mccp_end(DescriptorData *t, int ver);

const char compress_start_v1[] = {(char) IAC, (char) SB, (char) TELOPT_COMPRESS, (char) WILL, (char) SE};
const char compress_start_v2[] = {(char) IAC, (char) SB, (char) TELOPT_COMPRESS2, (char) IAC, (char) SE};

void *zlib_alloc(void *opaque, unsigned int items, unsigned int size);
void zlib_free(void *opaque, void *address);
#endif

ssize_t perform_socket_read(socket_t desc, char *read_point, size_t space_left);
int perform_subst(DescriptorData *t, char *orig, char *subst);
std::string MakePrompt(DescriptorData *d);
std::string show_state(CharData *ch, CharData *victim);

void write_to_q(const char *txt, struct TextBlocksQueue *queue, int aliased) {
	struct TextBlock *newt;

	CREATE(newt, 1);
	newt->text = str_dup(txt);
	newt->aliased = aliased;

	// queue empty?
	if (!queue->head) {
		newt->next = nullptr;
		queue->head = queue->tail = newt;
	} else {
		queue->tail->next = newt;
		queue->tail = newt;
		newt->next = nullptr;
	}
}

int get_from_q(struct TextBlocksQueue *queue, char *dest, int *aliased) {
	struct TextBlock *tmp;

	// queue empty?
	if (!queue->head)
		return (0);

	tmp = queue->head;
	strcpy(dest, queue->head->text);
	*aliased = queue->head->aliased;
	queue->head = queue->head->next;

	free(tmp->text);
	free(tmp);

	return (1);
}

// Empty the queues before closing connection
void flush_queues(DescriptorData *d) {
	int dummy;
	char discard[kMaxStringLength];

	if (d->large_outbuf) {
		d->large_outbuf->next = bufpool;
		bufpool = d->large_outbuf;
	}
	while (get_from_q(&d->input, discard, &dummy));
}

// Add a new string to a player's output queue
void write_to_output(const char *txt, DescriptorData *t) {
	// if we're in the overflow state already, ignore this new output
	if (t->bufptr == static_cast<size_t>(~0ull))
		return;

	if ((ubyte) *txt == 255) {
		return;
	}

	size_t size = strlen(txt);

	// if we have enough space, just write to buffer and that's it!
	if (t->bufspace >= size) {
		strcpy(t->output + t->bufptr, txt);
		t->bufspace -= size;
		t->bufptr += size;

		return;
	}
	/*
	 * If the text is too big to fit into even a large buffer, chuck the
	 * new text and switch to the overflow state.
	 */
	if (size + t->bufptr > kLargeBufSize - 1) {
		t->bufptr = static_cast<size_t>(~0ull);
		buf_overflows++;
		// Дальше и до конца такта весь вывод этому дескриптору молча выбрасывается (проверка
		// bufptr == ~0ull в начале функции), а игрок об этом не узнает. Пишем в сислог, кому и
		// на какой команде не хватило буфера -- иначе такие случаи видны только счётчиком в
		// "показать статистика", без единой подробности.
		// last_input заполняется на ЛЮБОЙ строке от клиента -- проверки состояния над той
		// записью нет, -- так что в парольных состояниях там лежит сам пароль. В лог его
		// отдавать нельзя: сислог читают и хранят.
		const bool secret_input = t->state == EConState::kPassword
			|| t->state == EConState::kNewpasswd
			|| t->state == EConState::kCnfpasswd
			|| t->state == EConState::kChpwdGetOld
			|| t->state == EConState::kChpwdGetNew
			|| t->state == EConState::kChpwdVrfy
			|| t->state == EConState::kDelcnf1;
		// bufspace -- это остаток СВОБОДНОГО места (в обычной ветке он уменьшается по мере
		// записи), поэтому подпись и говорит «свободно». Печатать занятое нечем: bufptr, по
		// которому его считают, строкой выше затёрт в ~0ull.
		log("SYSERR: output overflow: %s [%s], команда '%s', свободно %zu б, отброшено %zu б",
			t->character ? GET_NAME(t->character) : "<без персонажа>",
			*t->host ? t->host : "?",
			secret_input ? "<ввод скрыт>" : t->last_input,
			t->bufspace, size);
		return;
	}
	buf_switches++;

	// if the pool has a buffer in it, grab it
	if (bufpool != nullptr) {
		t->large_outbuf = bufpool;
		bufpool = bufpool->next;
	} else        // else create a new one
	{
		CREATE(t->large_outbuf, 1);
		CREATE(t->large_outbuf->text, kLargeBufSize);
		buf_largecount++;
	}

	strcpy(t->large_outbuf->text, t->output);    // copy to big buffer
	t->output = t->large_outbuf->text;    // make big buffer primary
	strcat(t->output, txt);    // now add new text

	// set the pointer for the next write
	t->bufptr = strlen(t->output);
	// calculate how much space is left in the buffer
	t->bufspace = kLargeBufSize - 1 - t->bufptr;
}

/*
 * ASSUMPTION: There will be no newlines in the raw input buffer when this
 * function is called.  We must maintain that before returning.
 */
/**
 * Принимает размер окна от клиента: разбирает подпереговоры и применяет их к персонажу.
 *
 * Возвращает длину разобранной последовательности -- её вырезает вызывающий; 0 значит,
 * что последовательность пришла не целиком и дождётся следующего чтения.
 */
static size_t HandleNaws(DescriptorData *t, const char *begin, size_t available) {
	const auto parsed = naws::Parse(std::string_view(begin, available));
	if (parsed.complete) {
		t->naws_width = parsed.width;
		t->naws_height = parsed.height;
		ApplyNawsScreenSize(t);
	}
	return parsed.consumed;
}

int process_input(DescriptorData *t) {
	int failed_subst;
	ssize_t bytes_read;
	size_t space_left;
	char *ptr, *read_point, *write_point, *nl_pos;
	char tmp[kMaxInputLength];

	// first, find the point where we left off reading data
	size_t buf_length = strlen(t->inbuf);
	read_point = t->inbuf + buf_length;
	space_left = kMaxRawInputLength - buf_length - 1;

	// с переходом на ивенты это необходимо для предотвращения некоторых маловероятных крешей
	if (t == nullptr) {
		log("%s", fmt::format("SYSERR: NULL descriptor in {}() at {}:{}",
							  __func__, __FILE__, __LINE__).c_str());
		return -1;
	}

	do {
		if (space_left <= 0) {
			// Строка была безымянной, а соединение она закрывает: следом в логе остаётся только
			// "Closing link to: <имя>", и связать одно с другим можно лишь по времени. Бывает это
			// редко -- клиент прислал строку длиннее буфера и ни одного перевода строки, -- и
			// именно поэтому разбирать её хочется по самой строке, а не по соседям.
			log("WARNING: process_input: about to close connection: input overflow: %s [%s], буфер %d б",
				t->character ? GET_NAME(t->character) : "<без персонажа>",
				*t->host ? t->host : "?", kMaxRawInputLength);
			return (-1);
		}

		bytes_read = perform_socket_read(t->descriptor, read_point, space_left);

		if (bytes_read < 0)    // Error, disconnect them.
		{
			return (-1);
		} else if (bytes_read == 0)    // Just blocking, no problems.
		{
			return (0);
		}

		// at this point, we know we got some data from the read

		read_point[bytes_read] = '\0';    // terminate the string

		// Search for an "Interpret As Command" marker.
		for (ptr = read_point; *ptr; ptr++) {
			if (ptr[0] != (char) IAC) {
				continue;
			}

			if (ptr[1] == (char) IAC) {
				// последовательность IAC IAC
				// следует заменить просто на один IAC, но
				// для раскладок kCodePageWin/kCodePageWinz это произойдет ниже.
				// Почему так сделано - не знаю, но заменять не буду.
				// II: потому что второй IAC может прочитаться в другом socket_read
				++ptr;
			} else if (ptr[1] == (char) DO) {
				switch (ptr[2]) {
					case TELOPT_COMPRESS:
#if defined HAVE_ZLIB
						mccp_start(t, 1);
#endif
						break;

					case TELOPT_COMPRESS2:
#if defined HAVE_ZLIB
						mccp_start(t, 2);
#endif
						break;

					case ::msdp::constants::TELOPT_MSDP:
						if (runtime_config.msdp_disabled()) {
							continue;
						}

						t->msdp_support(true);
						break;

					default: continue;
				}

				memmove(ptr, ptr + 3, bytes_read - (ptr - read_point) - 3 + 1);
				bytes_read -= 3;
				--ptr;
			} else if (ptr[1] == (char) DONT) {
				switch (ptr[2]) {
					case TELOPT_COMPRESS:
#if defined HAVE_ZLIB
						mccp_end(t, 1);
#endif
						break;

					case TELOPT_COMPRESS2:
#if defined HAVE_ZLIB
						mccp_end(t, 2);
#endif
						break;

					case ::msdp::constants::TELOPT_MSDP:
						if (runtime_config.msdp_disabled()) {
							continue;
						}

						t->msdp_support(false);
						break;

					default: continue;
				}

				memmove(ptr, ptr + 3, bytes_read - (ptr - read_point) - 3 + 1);
				bytes_read -= 3;
				--ptr;
			} else if (ptr[1] == (char) WILL || ptr[1] == (char) WONT) {
				// WILL/WONT прежде не разбирались вовсе, и их байты оставались в тексте:
				// клиент, сообщающий о своих возможностях, подсовывал игроку мусор в ввод
				if (ptr[1] == (char) WILL && ptr[2] == (char) TELOPT_NAWS) {
					// Клиент готов сообщать размер окна -- просим сообщать
					const char do_naws[] = {(char) IAC, (char) DO, (char) TELOPT_NAWS};
					write_to_descriptor(t->descriptor, do_naws, sizeof(do_naws));
				}
				memmove(ptr, ptr + 3, bytes_read - (ptr - read_point) - 3 + 1);
				bytes_read -= 3;
				--ptr;
			} else if (ptr[1] == char(SB)) {
				size_t sb_length = 0;
				switch (ptr[2]) {
					case ::msdp::constants::TELOPT_MSDP:
						if (!runtime_config.msdp_disabled()) {
							sb_length = msdp::handle_conversation(t, ptr, bytes_read - (ptr - read_point));
						}
						break;

					case TELOPT_NAWS:
						sb_length = HandleNaws(t, ptr, bytes_read - (ptr - read_point));
						break;

					default: break;
				}

				if (0 < sb_length) {
					memmove(ptr, ptr + sb_length, bytes_read - (ptr - read_point) - sb_length + 1);
					bytes_read -= static_cast<int>(sb_length);
					--ptr;
				}
			}
		}

		// search for a newline in the data we just read
		for (ptr = read_point, nl_pos = nullptr; *ptr && !nl_pos;) {
			if (ISNEWL(*ptr))
				nl_pos = ptr;
			ptr++;
		}

		read_point += bytes_read;
		space_left -= bytes_read;

		/*
		 * on some systems such as AIX, POSIX-standard nonblocking I/O is broken,
		 * causing the MUD to hang when it encounters input not terminated by a
		 * newline.  This was causing hangs at the Password: prompt, for example.
		 * I attempt to compensate by always returning after the _first_ read, instead
		 * of looping forever until a read returns -1.  This simulates non-blocking
		 * I/O because the result is we never call read unless we know from select()
		 * that data is ready (process_input is only called if select indicates that
		 * this descriptor is in the read set).  JE 2/23/95.
		 */
#if !defined(POSIX_NONBLOCK_BROKEN)
	} while (nl_pos == nullptr);
#else
	}
	while (0);

	if (nl_pos == nullptr)
		return (0);
#endif                // POSIX_NONBLOCK_BROKEN

	/*
	 * okay, at this point we have at least one newline in the string; now we
	 * can copy the formatted data to a new array for further processing.
	 */

	read_point = t->inbuf;

	while (nl_pos != nullptr) {
		int tilde = 0;
		write_point = tmp;
		space_left = kMaxInputLength - 1;

		for (ptr = read_point; (space_left > 1) && (ptr < nl_pos); ptr++) {
			// ANSI-последовательность целиком, а не один байт ESC. Клиентские триггеры
			// отдают перехваченную строку вместе с цветом, игрок отправляет её обратно, и
			// раньше непечатный ESC отбрасывался ниже, а печатный остаток "[1;35m" уходил
			// в текст и был виден всем в канале (точку с запятой в нём ещё и заменяло на
			// запятую правило строкой ниже).
			if (const auto escape = utils::AnsiEscapeLength(ptr, nl_pos); escape > 0) {
				ptr += escape - 1;
				continue;
			}

			// Нафиг точку с запятой - задрали уроды с тригерами (Кард)
			if (*ptr == ';'
				&&  (t->state == EConState::kPlaying
					||  t->state == EConState::kExdesc
					||  t->state == EConState::kWriteboard
					||  t->state == EConState::kWriteNote
					||  t->state == EConState::kWriteMod)) {
				// Иммам или морталам с EGodFlag::DEMIGOD разрешено использовать ";".
				if (GetRealLevel(t->character) < kLvlImmortal && !GET_GOD_FLAG(t->character, EGf::kDemigod))
					*ptr = ',';
			}
			if (*ptr == '&'
				&&  (t->state == EConState::kPlaying
					||  t->state == EConState::kExdesc
					||  t->state == EConState::kWriteboard
					||  t->state == EConState::kWriteNote
					||  t->state == EConState::kWriteMod)) {
				if (GetRealLevel(t->character) < kLvlImplementator)
					*ptr = '8';
			}
			if (*ptr == '$'
				&&  (t->state == EConState::kPlaying
					||  t->state == EConState::kExdesc
					||  t->state == EConState::kWriteNote
					||  t->state == EConState::kWriteboard
					||  t->state == EConState::kWriteMod)) {
				if (GetRealLevel(t->character) < kLvlImplementator)
					*ptr = '4';
			}
			if (*ptr == '\\'
				&&  (t->state == EConState::kPlaying
					||  t->state == EConState::kExdesc
					||  t->state == EConState::kWriteboard
					||  t->state == EConState::kWriteNote
					||  t->state == EConState::kWriteMod)) {
				if (GetRealLevel(t->character) < kLvlGreatGod)
					*ptr = '/';
			}
			if (*ptr == '\b' || *ptr == 127)    // handle backspacing or delete key
			{
				if (write_point > tmp) {
					if (*(--write_point) == '$') {
						write_point--;
						space_left += 2;
					} else
						space_left++;
				}
			} else if (isascii(*ptr) && isprint(*ptr)) {
				*(write_point++) = *ptr;
				space_left--;
				if (*ptr == '$' &&  t->state != EConState::kSedit && t->state != EConState::kVedun)    // copy one character
				{
					*(write_point++) = '$';    // if it's a $, double it
					space_left--;
				}
			} else if ((ubyte) *ptr > 127) {
				switch (t->keytable) {
					default: t->keytable = 0;
						// fall through
					case 0:
					case kCodePageUTF8: *(write_point++) = *ptr;
						break;
					case kCodePageAlt: *(write_point++) = codepages::AtoK(*ptr);
						break;
					case kCodePageWin:
					case kCodePageWinz:
					case kCodePageWinzZ: *(write_point++) = codepages::WtoK(*ptr);
						if (*ptr == (char) 255 && *(ptr + 1) == (char) 255 && ptr + 1 < nl_pos)
							ptr++;
						break;
					case kCodePageWinzOld: *(write_point++) = codepages::WtoK(*ptr);
						break;
				}
				space_left--;
			}

			// Для того чтобы работали все триги в старом zMUD, заменяем все вводимые 'z' на 'я'
			// Увы, это кое-что ломает, напр. wizhelp, или "г я использую zMUD"
			if  (t->state == EConState::kPlaying ||  (t->state == EConState::kExdesc)) {
				if (t->keytable == kCodePageWinzZ || t->keytable == kCodePageWinzOld) {
					// Буква задана СТРОКОВЫМ литералом: он байт-прозрачен, поэтому один и тот
					// же код верен и для KOI8-R (1 байт), и для UTF-8 (2 байта) -- в отличие от
					// символьного литерала, который под UTF-8 не помещается в char (issue #3681).
					// В этой точке буфер содержит KOI8-R (таблицы легаси-кодировок выше отдают
					// именно его), поэтому букву тоже берём в KOI8-R. Под KOI8-R-рантаймом
					// to_koi8 - тождество, под UTF-8 - перекодировка литерала.
					static const std::string kYaStorage = native_text::to_koi8("я");
					const std::string_view kYaLetter = kYaStorage;
					if (*(write_point - 1) == 'z' && space_left + 1 >= kYaLetter.size()) {
						--write_point;
						++space_left;
						std::memcpy(write_point, kYaLetter.data(), kYaLetter.size());
						write_point += kYaLetter.size();
						space_left -= kYaLetter.size();
					}
				}
			}

		}

		*write_point = '\0';

		// Приводим собранную строку к нативной кодировке движка (issue #3681). После разбора
		// выше в tmp лежит либо UTF-8 (клиент UTF-8), либо KOI8-R (все остальные кодировки
		// клиентов - их таблицы отдают именно KOI8-R).
		if (t->keytable != kCodePageUTF8) {
			const size_t len_i = strlen(tmp);
			const std::string native = native_text::from_koi8(tmp);
			// После конверсии строка длиннее (кириллица идёт по два байта), так что в буфер
			// она может не влезть. Отступаем до границы символа: обрезать посреди символа --
			// значит отдать движку битый UTF-8 (issue #3681).
			const std::size_t fits = native_text::truncate_offset(native, kMaxInputLength - 1);
			std::memcpy(tmp, native.data(), fits);
			tmp[fits] = '\0';
			space_left = space_left + len_i - strlen(tmp);
		}

		if ((space_left <= 0) && (ptr < nl_pos)) {
			char buffer[kMaxInputLength + 64];

			snprintf(buffer, sizeof(buffer), "Line too long.  Truncated to:\r\n%s\r\n", tmp);
		iosystem::write_to_output(buffer, t);
		}
		if (t->snoop_by) {
		iosystem::write_to_output("<< ", t->snoop_by);
//		iosystem::write_to_output("% ", t->snoop_by); Попытаюсь сделать вменяемый вывод снупаемого трафика в отдельное окно
		iosystem::write_to_output(tmp, t->snoop_by);
		iosystem::write_to_output("\r\n", t->snoop_by);
		}
		failed_subst = 0;

		// В редакторе Ведун одиночная "~" -- команда "удалить атрибут", ее надо отдать редактору,
		// а не чистить ею очередь ввода.
		if ((tmp[0] == '~') && (tmp[1] == 0) && t->state != EConState::kVedun) {
			// очистка входной очереди
			int dummy;
			char discard[kMaxStringLength];
			tilde = 1;
			while (get_from_q(&t->input, discard, &dummy));
		iosystem::write_to_output("Очередь очищена.\r\n", t);
			tmp[0] = 0;
		} else if (*tmp == '!' && !(*(tmp + 1)))
			// Redo last command.
			strcpy(tmp, t->last_input);
		else if (*tmp == '!' && *(tmp + 1)) {
			char *commandln = (tmp + 1);
			int starting_pos = t->history_pos,
				cnt = (t->history_pos == 0 ? kHistorySize - 1 : t->history_pos - 1);

			skip_spaces(&commandln);
			for (; cnt != starting_pos; cnt--) {
				if (t->history[cnt] && utils::IsAbbr(commandln, t->history[cnt])) {
					strcpy(tmp, t->history[cnt]);
					strcpy(t->last_input, tmp);
				iosystem::write_to_output(tmp, t);
				iosystem::write_to_output("\r\n", t);
					break;
				}
				if (cnt == 0)    // At top, loop to bottom.
					cnt = kHistorySize;
			}
		} else if (*tmp == '^') {
			if (!(failed_subst = perform_subst(t, t->last_input, tmp)))
				strcpy(t->last_input, tmp);
		} else {
			strcpy(t->last_input, tmp);
			if (t->history[t->history_pos])
				free(t->history[t->history_pos]);    // Clear the old line.
			t->history[t->history_pos] = str_dup(tmp);    // Save the new.
			if (++t->history_pos >= kHistorySize)    // Wrap to top.
				t->history_pos = 0;
		}

		if (!failed_subst && !tilde)
			write_to_q(tmp, &t->input, 0);

		// find the end of this line
		while (ISNEWL(*nl_pos))
			nl_pos++;

		// see if there's another newline in the input buffer
		read_point = ptr = nl_pos;
		for (nl_pos = nullptr; *ptr && !nl_pos; ptr++)
			if (ISNEWL(*ptr))
				nl_pos = ptr;
	}

	// now move the rest of the buffer up to the beginning for the next pass
	write_point = t->inbuf;
	while (*read_point)
		*(write_point++) = *(read_point++);
	*write_point = '\0';

	return (1);
}

/* perform substitution for the '^..^' csh-esque syntax orig is the
 * orig string, i.e. the one being modified.  subst contains the
 * substition string, i.e. "^telm^tell"
 */
int perform_subst(DescriptorData *t, char *orig, char *subst) {
	char newsub[kMaxInputLength + 5];

	char *first, *second, *strpos;

	/*
	 * first is the position of the beginning of the first string (the one
	 * to be replaced
	 */
	first = subst + 1;

	// now find the second '^'
	if (!(second = strchr(first, '^'))) {
	iosystem::write_to_output("Invalid substitution.\r\n", t);
		return (1);
	}
	/* terminate "first" at the position of the '^' and make 'second' point
	 * to the beginning of the second string */
	*(second++) = '\0';

	// now, see if the contents of the first string appear in the original
	if (!(strpos = strstr(orig, first))) {
	iosystem::write_to_output("Invalid substitution.\r\n", t);
		return (1);
	}
	// now, we construct the new string for output.

	// first, everything in the original, up to the string to be replaced
	strncpy(newsub, orig, (strpos - orig));
	newsub[(strpos - orig)] = '\0';

	// now, the replacement string
	strncat(newsub, second, (kMaxInputLength - strlen(newsub) - 1));

	/* now, if there's anything left in the original after the string to
	 * replaced, copy that too. */
	if (((strpos - orig) + strlen(first)) < strlen(orig))
		strncat(newsub, strpos + strlen(first), (kMaxInputLength - strlen(newsub) - 1));

	// terminate the string in case of an overflow from strncat
	newsub[kMaxInputLength - 1] = '\0';
	// ...и, если strncat оборвал строку посреди символа, отступаем до его границы (issue #3681).
	newsub[native_text::truncate_offset(newsub, strlen(newsub))] = '\0';
	strcpy(subst, newsub);

	return (0);
}

/*
 * Same information about perform_socket_write applies here. I like
 * standards, there are so many of them. -gg 6/30/98
 */
ssize_t perform_socket_read(socket_t desc, char *read_point, size_t space_left) {
	ssize_t ret;

#if defined(CIRCLE_ACORN)
	ret = recv(desc, read_point, space_left, MSG_DONTWAIT);
#elif defined(CIRCLE_WINDOWS)
	ret = recv(desc, read_point, static_cast<int>(space_left), 0);
#else
	ret = read(desc, read_point, space_left);
#endif

	// Read was successful.
	if (ret > 0) {
		number_of_bytes_read += ret;
		return (ret);
	}

	// read() returned 0, meaning we got an EOF.
	if (ret == 0) {
		log("WARNING: EOF on socket read (connection broken by peer)");
		return (-1);
	}

	// * read returned a value < 0: there was an error

#if defined(CIRCLE_WINDOWS)    // Windows
	if (WSAGetLastError() == WSAEWOULDBLOCK || WSAGetLastError() == WSAEINTR)
		return (0);
#else

#ifdef EINTR            // Interrupted system call - various platforms
	if (errno == EINTR)
		return (0);
#endif

#ifdef EAGAIN            // POSIX
	if (errno == EAGAIN)
		return (0);
#endif

#ifdef EWOULDBLOCK        // BSD
	if (errno == EWOULDBLOCK)
		return (0);
#endif                // EWOULDBLOCK

#ifdef EDEADLK            // Macintosh
	if (errno == EDEADLK)
		return (0);
#endif

#endif                // CIRCLE_WINDOWS

	/*
	 * We don't know what happened, cut them off. This qualifies for
	 * a SYSERR because we have no idea what happened at this point.
	 */
	perror("SYSERR: perform_socket_read: about to lose connection");
	return (-1);
}

// Предел неотправленного хвоста. Клиент, который перестал читать совсем, иначе копил бы его
// без конца; на этом рубеже считаем связь оборванной. Полмегабайта -- это десяток полных
// подушек вывода, то есть заведомо не рядовая задержка канала.
constexpr size_t kMaxPendingOutput = 512 * 1024;

ssize_t perform_socket_write(socket_t desc, const char *txt, size_t length);

// Как write_to_descriptor, но отличает «сокет занят» от «сокет умер»: первое для нас не
// ошибка, а повод отложить остаток. sent -- сколько байт ядро забрало.
static bool write_some(socket_t desc, const char *txt, size_t total, size_t &sent) {
	sent = 0;
	while (sent < total) {
		const ssize_t bytes_written = perform_socket_write(desc, txt + sent, total - sent);
		if (bytes_written < 0) {
			perror("SYSERR: write_to_descriptor");
			return false;
		}
		if (bytes_written == 0) {
			// Буфер сокета полон. Раньше тут игрока отключали (или молча теряли остаток);
			// теперь остаток остаётся в pending_output и уйдёт следующим заходом.
			return true;
		}
		sent += static_cast<size_t>(bytes_written);
	}
	return true;
}

// Сумма неотправленных хвостов по всем дескрипторам: показывается в "показать статистика",
// чтобы было видно, сливаются хвосты или копятся.
size_t PendingOutputTotal() {
	size_t total = 0;
	for (auto *d = descriptor_list; d; d = d->next) {
		total += d->pending_output.size();
	}
	return total;
}

// Отдаёт сокету накопленный хвост с начала. Что не взяли -- остаётся на следующий раз.
static bool flush_pending_output(DescriptorData *t) {
	if (t->pending_output.empty()) {
		return true;
	}
	const size_t was = t->pending_output.size();
	size_t sent = 0;
	const bool alive = write_some(t->descriptor, t->pending_output.data(), was, sent);
	t->pending_output.erase(0, sent);

	if (alive && !t->pending_output.empty()) {
		// Сокет взял не всё. Строка заменяет прежнюю "socket write would block" и говорит
		// не только о факте, но и о размере: по ней видно, сливается хвост или растёт.
		buf_deferred++;
		log("WARNING: output deferred: %s [%s], ушло %zu из %zu б, в хвосте %zu б",
			t->character ? GET_NAME(t->character) : "<без персонажа>",
			*t->host ? t->host : "?",
			sent, was, t->pending_output.size());
	}
	return alive;
}

EOutputPass ChooseOutputPass(bool prompt_shown, bool has_output, bool has_tail) {
	if (!prompt_shown || has_output) {
		return EOutputPass::kFull;
	}
	if (has_tail) {
		return EOutputPass::kTailOnly;
	}
	return EOutputPass::kNothing;
}

// Досылает один хвост и ничего больше: ни вывода, ни промпта. Нужна там, где нового вывода нет,
// а хвост остался, -- полный process_output в этом случае печатал бы промпт заново.
// Возвращает -1, если дескриптор дальше не жилец, и 0 иначе.
int FlushOutputTail(DescriptorData *t) {
	if (t == nullptr) {
		log("%s", fmt::format("SYSERR: NULL descriptor in {}() at {}:{}",
							  __func__, __FILE__, __LINE__).c_str());
		return -1;
	}

	if (!flush_pending_output(t)) {
		return -1;    // сокет умер
	}

	if (t->pending_output.size() > kMaxPendingOutput) {
		// Клиент не забирает так долго, что хвост перестал быть задержкой канала. Дальше
		// копить нечестно: это чужая память и вывод, которого игрок всё равно не увидит.
		buf_stalled++;
		log("SYSERR: output stalled: %s [%s], неотправленный хвост %zu б -- закрываю соединение",
			t->character ? GET_NAME(t->character) : "<без персонажа>",
			*t->host ? t->host : "?",
			t->pending_output.size());
		return -1;
	}

	return 0;
}

// Кладёт готовый текст в хвост дескриптора. Сам в сокет не пишет: отправкой занимается
// flush_pending_output, и только она решает, сколько ядро взяло. Поэтому и сказать, сколько
// байт ушло, тут нечем -- прежний выходной параметр written всегда повторял длину буфера.
bool write_to_descriptor_with_options(DescriptorData *t, const char *buffer, size_t buffer_size) {
#if defined(HAVE_ZLIB)
	if (t->deflate)    // Complex case: compress first, the stream must stay continuous.
	{
		Bytef compressed[kSmallBufsize];

		t->deflate->avail_in = static_cast<uInt>(buffer_size);
		t->deflate->next_in = (Bytef *) (buffer);
		do {
			t->deflate->next_out = compressed;
			t->deflate->avail_out = kSmallBufsize;

			const int df = deflate(t->deflate, Z_SYNC_FLUSH);
			if (df != Z_OK) {
				log("SYSERR: process_output: deflate() returned %d.", df);
				return false;
			}

			const size_t produced = kSmallBufsize - t->deflate->avail_out;
			if (produced > 0) {
				t->pending_output.append(reinterpret_cast<const char *>(compressed), produced);
			}
			// Пока есть вход или пока очередной проход заполнил выход целиком -- может быть
			// ещё, крутим дальше.
		} while (t->deflate->avail_in || t->deflate->avail_out == 0);
	} else {
		t->pending_output.append(buffer, buffer_size);
	}
#else
	t->pending_output.append(buffer, buffer_size);
#endif

	return true;
}

/*
 * Send all the output that we've accumulated for a player out to
 * the player's descriptor.
 */

// \TODO Никакой чардаты тут быть не должно. Нужно сделать флаги/режимы для аккаунта или дескриптора
int process_output(DescriptorData *t) {
	char i[kMaxSockBuf * 2], o[kMaxSockBuf * 2 * 3], *pi, *po;
	int offset;

	// с переходом на ивенты это необходимо для предотвращения некоторых маловероятных крешей
	if (t == nullptr) {
		log("%s", fmt::format("SYSERR: NULL descriptor in {}() at {}:{}",
							  __func__, __FILE__, __LINE__).c_str());
		return -1;
	}

#ifdef ENABLE_ADMIN_API
	// Admin API uses raw JSON output, skip formatting
	if (t->admin_api_mode) {
		if (!t->output || !*t->output)
			return 0;

		int result = write_to_descriptor(t->descriptor, t->output, strlen(t->output));
		t->bufptr = 0;
		*t->output = '\0';
		return (result >= 0 ? 1 : -1);
	}
#endif

	// Отправляю данные снуперам
	// handle snooping: prepend "% " and send to snooper
	if (t->output && t->snoop_by) {
	iosystem::write_to_output("% ", t->snoop_by);
	iosystem::write_to_output(t->output, t->snoop_by);
	iosystem::write_to_output("%%", t->snoop_by);
	}

	pi = i;
	po = o;
	// we may need this \r\n for later -- see below
	strcpy(i, "\r\n");

	// now, append the 'real' output
	strcpy(i + 2, t->output);

	// if we're in the overflow state, notify the user
	if (t->bufptr == static_cast<size_t>(~0ull)) {
		strcat(i, "***ПЕРЕПОЛНЕНИЕ***\r\n");
	}

	// add the extra CRLF if the person isn't in compact mode
	if  (t->state == EConState::kPlaying && t->character && !t->character->IsNpc()
		&& !t->character->IsFlagged(EPrf::kCompact)) {
		strcat(i, "\r\n");
	} else if  (t->state == EConState::kPlaying && t->character && !t->character->IsNpc()
		&& t->character->IsFlagged(EPrf::kCompact)) {
		// added by WorM (Видолюб)
		//фикс сжатого режима добавляет в конец строки \r\n если его там нету, чтобы промпт был всегда на след. строке
		for (size_t c = strlen(i) - 1; c > 0; c--) {
			if (*(i + c) == '\n' || *(i + c) == '\r')
				break;
			else if (*(i + c) != ';' && *(i + c) != '\033' && *(i + c) != 'm' && !(*(i + c) >= '0' && *(i + c) <= '9')
				&&
					*(i + c) != '[' && *(i + c) != '&' && *(i + c) != 'n' && *(i + c) != 'R' && *(i + c) != 'Y'
				&& *(i + c) != 'Q' && *(i + c) != 'q') {
				strcat(i, "\r\n");
				break;
			}
		}
	}// end by WorM

	if  (t->state == EConState::kPlaying && t->character)
		t->msdp_report_changed_vars();

	// add a prompt
	strncat(i, MakePrompt(t).c_str(), kMaxPromptLength);

	// easy color
	int pos;
	if ((t->character) && (pos = proc_color(i))) {
		mudlog(fmt::format("SYSERR: {} pos:{} player:{} in proc_color!",
						   (pos < 0 ? (pos == -1 ? "NULL buffer" : "zero length buffer") : "go out of buffer"),
						   pos,
						   GET_NAME(t->character)),
			   BRF, kLvlGod, SYSLOG, true);
	}

	t->string_to_client_encoding(pi, po);

	if (t->has_prompt)
		offset = 0;
	else
		offset = 2;

	if (t->character && t->character->IsFlagged(EPrf::kGoAhead))
		strncat(o, str_goahead, kMaxPromptLength);

	// Пустой проход бывает: промпт ещё не выведен, а показать нечего (меню, где приглашение
	// пустое). Отправлять нечего -- но и дескриптор это не хоронит: прежний код звал запись
	// с нулевой длиной, получал от неё ноль и трактовал его как мёртвый сокет.
	const auto text_length = strlen(o + offset);
	if (text_length > 0 && !write_to_descriptor_with_options(t, o + offset, text_length)) {
		return -1;    // deflate сломался -- дальше поток всё равно не собрать
	}

	if (FlushOutputTail(t) < 0) {
		return -1;    // сокет умер или хвост перестал сливаться
	}

	/*
	 * if we were using a large buffer, put the large buffer on the buffer pool
	 * and switch back to the small one
	 */
	if (t->large_outbuf) {
		t->large_outbuf->next = bufpool;
		bufpool = t->large_outbuf;
		t->large_outbuf = nullptr;
		t->output = t->small_outbuf;
	}
	// reset total bufspace back to that of a small buffer
	t->bufspace = kSmallBufsize - 1;
	t->bufptr = 0;
	*(t->output) = '\0';

	// Частичной записи тут больше не бывает: вывод кладётся в хвост целиком, а сколько из него
	// взял сокет -- дело FlushOutputTail. Поэтому и ветки "восстановить неотправленное" не
	// осталось: она возвращала остаток в буфер вывода, а теперь это был бы второй экземпляр
	// тех же байтов (и у снупера -- третий).
	return 1;
}

/*
 * perform_socket_write: takes a descriptor, a pointer to text, and a
 * text length, and tries once to send that text to the OS.  This is
 * where we stuff all the platform-dependent stuff that used to be
 * ugly #ifdef's in write_to_descriptor().
 *
 * This function must return:
 *
 * -1  If a fatal error was encountered in writing to the descriptor.
 *  0  If a transient failure was encountered (e.g. socket buffer full).
 * >0  To indicate the number of bytes successfully written, possibly
 *     fewer than the number the caller requested be written.
 *
 * Right now there are two versions of this function: one for Windows,
 * and one for all other platforms.
 */

#if defined(CIRCLE_WINDOWS)

ssize_t perform_socket_write(socket_t desc, const char *txt, size_t length)
{
	ssize_t result;

	/* Windows signature: int send(SOCKET s, const char* buf, int len, int flags);
	** ... -=>
	**/
#if defined WIN32
	int l = static_cast<int>(length);
#else
	size_t l = length;
#endif
	/* >=- ... */
	result = static_cast<decltype(result)>(send(desc, txt, l, 0));

	if (result > 0)
	{
		// Write was successful
		number_of_bytes_written += result;
		return (result);
	}

	if (result == 0)
	{
		// This should never happen!
		log("SYSERR: Huh??  write() returned 0???  Please report this!");
		return (-1);
	}

	// result < 0: An error was encountered.

	// Transient error?
	if (WSAGetLastError() == WSAEWOULDBLOCK || WSAGetLastError() == WSAEINTR)
		return (0);

	// Must be a fatal error.
	return (-1);
}

#else

#if defined(CIRCLE_ACORN)
#define write	socketwrite
#endif

#include <sys/socket.h>
#if defined(__APPLE__) || defined(__MACH__) || defined(__CYGWIN__)
# ifndef MSG_NOSIGNAL
#   define MSG_NOSIGNAL SO_NOSIGPIPE
# endif
#endif

// perform_socket_write for all Non-Windows platforms
ssize_t perform_socket_write(socket_t desc, const char *txt, size_t length) {
	ssize_t result;

	result = send(desc, txt, length, MSG_NOSIGNAL);

	if (result > 0) {
		// Write was successful.
		number_of_bytes_written += result;
		return (result);
	}

	if (result == 0) {
		// This should never happen!
		log("SYSERR: Huh??  write() returned 0???  Please report this!");
		return (-1);
	}

	/*
	 * result < 0, so an error was encountered - is it transient?
	 * Unfortunately, different systems use different constants to
	 * indicate this.
	 */

#ifdef EAGAIN            // POSIX
	if (errno == EAGAIN)
		return (0);
#endif

#ifdef EWOULDBLOCK        // BSD
	if (errno == EWOULDBLOCK)
		return (0);
#endif

#ifdef EDEADLK            // Macintosh
	if (errno == EDEADLK)
		return (0);
#endif

	// Looks like the error was fatal.  Too bad.
	return (-1);
}

#endif                // CIRCLE_WINDOWS

/*
 * write_to_descriptor takes a descriptor, and text to write to the
 * descriptor.  It keeps calling the system-level send() until all
 * the text has been delivered to the OS, or until an error is
 * encountered. 'written' is updated to add how many bytes were sent
 * over the socket successfully prior to the return. It is not zero'd.
 *
 * Returns:
 *  +  All is well and good.
 *  0  A fatal or unexpected error was encountered.
 *  -  The socket write would block.
 */
int write_to_descriptor(socket_t desc, const char *txt, size_t total) {
	ssize_t bytes_written, total_written = 0;

	if (total == 0) {
		log("write_to_descriptor: write nothing?!");
		return 0;
	}

	while (total > 0) {
		bytes_written = perform_socket_write(desc, txt, total);

		if (bytes_written < 0) {
			// Fatal error.  Disconnect the player_data.
			perror("SYSERR: write_to_descriptor");
			return (0);
		} else if (bytes_written == 0) {
			/*
			 * Temporary failure -- socket buffer full. For now, we'll just
			 * cut off the player, but eventually we'll stuff the unsent
			 * text into a buffer and retry to write later.  JE 30 June 98.
			 * Implemented the anti-cut-off code he wanted. GG 13 Jan 99.
			 */
			log("WARNING: write_to_descriptor: socket write would block.");
			return (-total_written);
		} else {
			txt += bytes_written;
			total -= bytes_written;
			total_written += bytes_written;
		}
	}

	return (total_written);
}

#if defined(HAVE_ZLIB)

int mccp_start(DescriptorData *t, int ver) {
	int derr;

	if (t->deflate) {
		return 1;    // компрессия уже включена
	}

	// Set up zlib structures.
	CREATE(t->deflate, 1);
	t->deflate->zalloc = zlib_alloc;
	t->deflate->zfree = zlib_free;
	t->deflate->opaque = nullptr;

	// Initialize.
	if ((derr = deflateInit(t->deflate, Z_DEFAULT_COMPRESSION)) != 0) {
		log("SYSERR: deflateEnd returned %d.", derr);
		free(t->deflate);
		t->deflate = nullptr;
		return 0;
	}

	if (ver != 2) {
		iosystem::write_to_descriptor(t->descriptor, compress_start_v1, sizeof(compress_start_v1));
	} else {
		iosystem::write_to_descriptor(t->descriptor, compress_start_v2, sizeof(compress_start_v2));
	}

	t->mccp_version = ver;
	return 1;
}

int mccp_end(DescriptorData *t, int ver) {
	int derr;
	int prevsize, pending;
	unsigned char tmp[1];

	if (t->deflate == nullptr)
		return 1;

	if (t->mccp_version != ver)
		return 0;

	t->deflate->avail_in = 0;
	t->deflate->next_in = tmp;
	prevsize = kSmallBufsize - t->deflate->avail_out;

	if ((derr = deflate(t->deflate, Z_FINISH)) != Z_STREAM_END) {
		log("SYSERR: deflate returned %d upon Z_FINISH. (in: %d, out: %d)",
			derr, t->deflate->avail_in, t->deflate->avail_out);
		return 0;
	}

	pending = kSmallBufsize - t->deflate->avail_out - prevsize;

	if (!iosystem::write_to_descriptor(t->descriptor, t->small_outbuf + prevsize, pending))
		return 0;

	if ((derr = deflateEnd(t->deflate)) != Z_OK)
		log("SYSERR: deflateEnd returned %d. (in: %d, out: %d)", derr,
			t->deflate->avail_in, t->deflate->avail_out);

	free(t->deflate);
	t->deflate = nullptr;

	return 1;
}
#endif

int toggle_compression([[maybe_unused]] DescriptorData *t) {
#if defined(HAVE_ZLIB)
	if (t->mccp_version == 0)
		return 0;
	if (t->deflate == nullptr) {
		return mccp_start(t, t->mccp_version) ? 1 : 0;
	} else {
		return mccp_end(t, t->mccp_version) ? 0 : 1;
	}
#endif
	return 0;
}

#if defined(HAVE_ZLIB)

// Compression stuff.

void *zlib_alloc(void * /*opaque*/, unsigned int items, unsigned int size) {
	return calloc(items, size);
}

void zlib_free(void * /*opaque*/, void *address) {
	free(address);
}

#endif

// \TODO Вообще, этому скорей место в UI. Надо подумать, как перенести.
std::string MakePrompt(DescriptorData *d) {
	const auto& ch = d->character;
	auto out = fmt::memory_buffer();
	out.reserve(kMaxPromptLength);
	if (d->showstr_count) {
		fmt::format_to(std::back_inserter(out),
				  "\rЛистать : <RETURN>, Q<К>онец, R<П>овтор, B<Н>азад, или номер страницы ({}/{}).",
				  d->showstr_page, d->showstr_count);
	} else if (d->writer) {
		fmt::format_to(std::back_inserter(out), "] ");
	} else if (d->state == EConState::kPlaying && ch && ch->in_room != kNowhere && !ch->IsNpc()) {
		if (GET_INVIS_LEV(ch)) {
			fmt::format_to(std::back_inserter(out), "i{} ", GET_INVIS_LEV(ch));
		}

		if (ch->IsFlagged(EPrf::kDispHp)) {
			fmt::format_to(std::back_inserter(out), "{}{}H{} ",
					  GetWarmValueColor(ch->get_hit(), ch->get_real_max_hit()), ch->get_hit(), kColorNrm);
		}

		if (ch->IsFlagged(EPrf::kDispMove)) {
			fmt::format_to(std::back_inserter(out), "{}{}M{} ",
					  GetWarmValueColor(ch->get_move(), ch->get_real_max_move()), ch->get_move(), kColorNrm);
		}

		if (ch->IsFlagged(EPrf::kDispMana) && IS_MANA_CASTER(ch)) {
			int current_mana = 100 * ch->mem_queue.stored;
			fmt::format_to(std::back_inserter(out), "{}э{}{} ",
					  GetColdValueColor(current_mana, Mana(GetRealWis((ch).get()))), ch->mem_queue.stored, kColorNrm);
		}

		if (ch->IsFlagged(EPrf::kDispExp)) {
			if (privilege::IsImmortal(ch.get())) {
				fmt::format_to(std::back_inserter(out), "??? ");
			} else {
				fmt::format_to(std::back_inserter(out), "{}o ",
						  experience::GetExpUntilNextLvl(ch.get(), GetRealLevel(ch) + 1) - ch->get_exp());
			}
		}

		if (ch->IsFlagged(EPrf::kDispMana) && !IS_MANA_CASTER(ch)) {
			if (!ch->mem_queue.Empty()) {
				auto mana_gain = CalcManaGain(ch.get());
				if (mana_gain) {
					int sec_hp = std::max(0, 1 + ch->mem_queue.total - ch->mem_queue.stored);
					sec_hp = sec_hp*60/mana_gain;
					int ch_hp = sec_hp/60;
					sec_hp %= 60;
					fmt::format_to(std::back_inserter(out), "Зауч:{}:{:02} ", ch_hp, sec_hp);
				} else {
					fmt::format_to(std::back_inserter(out), "Зауч:- ");
				}
			} else {
				fmt::format_to(std::back_inserter(out), "Зауч:0 ");
			}
		}

		if (ch->IsFlagged(EPrf::kDispCooldowns)) {
			fmt::format_to(std::back_inserter(out), "{}:{} ",
					  MUD::Skill(ESkill::kGlobalCooldown).GetAbbr(),
					  ch->Skills().GetCooldownInPulses(ESkill::kGlobalCooldown));

			for (const auto &skill : MUD::Skills()) {
				if (skill.IsAvailable() && !skill.IsFlagged(ESkillFlag::kHidden)) {
					int cooldown = ch->Skills().GetCooldownInPulses(skill.GetId());
					if (cooldown > 0) {
						fmt::format_to(std::back_inserter(out), "{}:{} ", skill.GetAbbr(), cooldown);
					}
				}
			}
		}

		if (ch->IsFlagged(EPrf::kDispTimed)) {
			for (auto timed : ch->timed_skill) {
				int display_time = (timed.second - time(0) - 1) / 60 + 1;

				if (display_time > 0 && timed.first != ESkill::kWarcry && timed.first != ESkill::kTurnUndead
					&& !MUD::Skill(timed.first).IsFlagged(ESkillFlag::kHidden)) {
					fmt::format_to(std::back_inserter(out), "{}:{} ",
							  MUD::Skill(timed.first).GetAbbr(), +display_time);
				}
			}
			if (GetSkill(ch.get(), ESkill::kWarcry)) {
				fmt::format_to(std::back_inserter(out), "{}:{} ",
						  MUD::Skill(ESkill::kWarcry).GetAbbr(), SkillChargesLeft(ch.get(), ESkill::kWarcry));
			}
			if (GetSkill(ch.get(), ESkill::kTurnUndead)) {
				fmt::format_to(std::back_inserter(out), "{}:{} ",
						  MUD::Skill(ESkill::kTurnUndead).GetAbbr(), SkillChargesLeft(ch.get(), ESkill::kTurnUndead));
			}
			// #4520: a feat with charges and a short name: charges left, then minutes to the next one.
			for (const auto &feat : MUD::Class(ch->GetClass()).feats) {
				const auto *timer = MUD::Feat(feat.GetId()).GetTimer();
				const auto &abbr = MUD::FeatMessages().GetAbbr(feat.GetId());
				if (!timer || timer->charges <= 1 || abbr.empty() || !CanUseFeat(ch.get(), feat.GetId())) {
					continue;
				}
				fmt::format_to(std::back_inserter(out), "{}:{}", abbr, FeatChargesLeft(ch.get(), feat.GetId()));
				if (const int next = FeatNextChargeIn(ch.get(), feat.GetId()); next > 0) {
					fmt::format_to(std::back_inserter(out), "({})", next);
				}
				out.push_back(' ');
			}
		}

		if (!ch->GetEnemy() || ch->in_room != ch->GetEnemy()->in_room) {
			if (ch->IsFlagged(EPrf::kDispLvl)) {
				fmt::format_to(std::back_inserter(out), "{}L ", GetRealLevel(ch));
			}

			if (ch->IsFlagged(EPrf::kDispMoney)) {
				fmt::format_to(std::back_inserter(out), "{}G ", currencies::GetHand(*ch, currencies::kGold));
			}

			if (ch->IsFlagged(EPrf::kDispExits)) {
				static const char *dirs[] = {"С", "В", "Ю", "З", "^", "v"};
				fmt::format_to(std::back_inserter(out), "Вых:");
				if (!AFF_FLAGGED(ch, EAffect::kBlind)) {
					for (auto dir = 0; dir < EDirection::kMaxDirNum; ++dir) {
						if (EXIT(ch, dir) && EXIT(ch, dir)->to_room() != kNowhere &&
							!EXIT_FLAGGED(EXIT(ch, dir), EExitFlag::kHidden)) {
							if (EXIT_FLAGGED(EXIT(ch, dir), EExitFlag::kClosed))
								fmt::format_to(std::back_inserter(out), "({})", dirs[dir]);
							else
								fmt::format_to(std::back_inserter(out), "{}", dirs[dir]);
						}
					}
				}
			}
		} else {
			if (ch->IsFlagged(EPrf::kDispFight)) {
				fmt::format_to(std::back_inserter(out), "{}", show_state(ch.get(), ch.get()));
			}
			if (ch->GetEnemy()->GetEnemy() && ch->GetEnemy()->GetEnemy() != ch.get()) {
				fmt::format_to(std::back_inserter(out), "{}",
						  show_state(ch.get(), ch->GetEnemy()->GetEnemy()));
			}
			fmt::format_to(std::back_inserter(out), "{}", show_state(ch.get(), ch->GetEnemy()));
		};
		fmt::format_to(std::back_inserter(out), "> ");
	} else if (d->state == EConState::kPlaying && ch->IsNpc()) {
		fmt::format_to(std::back_inserter(out), "{{}}-> ", ch->get_name());
	}

	return to_string(out);
}

std::string show_state(CharData *ch, CharData *victim) {
	static const char *WORD_STATE[12] = {"Смертельно ранен",
										 "О.тяжело ранен",
										 "О.тяжело ранен",
										 "Тяжело ранен",
										 "Тяжело ранен",
										 "Ранен",
										 "Ранен",
										 "Ранен",
										 "Легко ранен",
										 "Легко ранен",
										 "Слегка ранен",
										 "Невредим"
	};

	const int ch_hp = posi_value(victim->get_hit(), victim->get_real_max_hit()) + 1;
	// &w, не &n: тот же &q[...]&w&Q статус-блок, что в do_affects.cpp -- один из
	// мэппер-чувствительных мест из PR #3897, closing-цвет там должен остаться белым.
	return fmt::format("{}&q[{}:{}{}]&w&Q ",
					   GetWarmValueColor(victim->get_hit(), victim->get_real_max_hit()),
					   sight::PersonName(victim, ch, 0), WORD_STATE[ch_hp], grammar::SexEnding((victim)->get_sex(), 6));
}

} // namespace iosystem

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
