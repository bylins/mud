#include <gtest/gtest.h>

#include "engine/core/comm.h"
#include "engine/core/iosystem.h"
#include "engine/entities/char_data.h"
#include "engine/network/descriptor_data.h"
#include "engine/network/msdp/msdp_constants.h"
#include "engine/network/telnet.h"
#include "engine/structs/structs.h"

#if defined(HAVE_ZLIB)
#include <zlib.h>
#endif

#if defined(HAS_EPOLL)
#include <sys/epoll.h>
#endif
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <fstream>
#include <memory>
#include <string>

// Досылка хвоста против полного прохода -- на настоящем сокете. MSDP-отчёт не пишет в сокет
// сам, а кладёт байты в хвост дескриптора, и тут проверяется, что к ним ничего не
// приклеивается: полный проход всегда дописывает промпт, и именно поэтому в #4238 игрок
// получал промпт на пустом месте каждый раз, когда ему уходил отчёт.

namespace {

// Пара сокетов: один отдаём движку, из другого читаем как клиент.
class SocketPair {
 public:
	SocketPair() {
		EXPECT_EQ(0, socketpair(AF_UNIX, SOCK_STREAM, 0, m_fd));
		// Движок держит сокеты неблокирующими (nonblock() в comm.cpp), и для проверки это
		// важно: только на таком сокете «буфер полон» возвращается как ноль байтов, а не
		// подвешивает запись.
		EXPECT_EQ(0, fcntl(m_fd[0], F_SETFL, O_NONBLOCK));
	}
	~SocketPair() {
		close(m_fd[0]);
		close(m_fd[1]);
	}

	int server() const { return m_fd[0]; }

	// Всё, что уже лежит на клиентской стороне. Не блокирует: пусто -- значит пусто.
	std::string Drain() const {
		std::string out;
		char buffer[4096];
		for (;;) {
			const auto got = recv(m_fd[1], buffer, sizeof(buffer), MSG_DONTWAIT);
			if (got <= 0) {
				return out;
			}
			out.append(buffer, static_cast<size_t>(got));
		}
	}

 private:
	int m_fd[2] = {-1, -1};
};

// Дескриптор не в игре: промпт у такого пустой, а персонажа нет -- так из проверки уходит
// всё, кроме самого вывода.
void SetUpDescriptor(DescriptorData &d, const SocketPair &sockets) {
	d.descriptor = sockets.server();
	d.state = EConState::kMenu;
	d.output = d.small_outbuf;
	d.bufspace = kSmallBufsize - 1;
	d.bufptr = 0;
	*d.output = '\0';
	d.has_prompt = 1;
}

// WSL не соблюдает O_NONBLOCK на сокетах AF_UNIX: send() там ждёт читателя вместо того, чтобы
// вернуть «буфер полон». Проверка с полным буфером на такой платформе подвисает насмерть и
// уносит с собой весь прогон (в CI -- до таймаута в 180 с), а проверять там нечего: движок под
// Windows и WSL не держат. Остальные проверки файла буфер не переполняют и идут везде.
bool NonBlockingSocketsAreHonoured() {
	std::ifstream version("/proc/version");
	std::string line;
	std::getline(version, line);
	return line.find("Microsoft") == std::string::npos && line.find("WSL") == std::string::npos;
}

// Правдоподобный MSDP-отчёт: IAC SB MSDP VAR "GROUP" VAL IAC SE.
std::string MsdpReport() {
	std::string out;
	out += static_cast<char>(IAC);
	out += static_cast<char>(SB);
	out += static_cast<char>(msdp::constants::TELOPT_MSDP);
	out += static_cast<char>(1);    // MSDP_VAR
	out += "GROUP";
	out += static_cast<char>(2);    // MSDP_VAL
	out += static_cast<char>(IAC);
	out += static_cast<char>(SE);
	return out;
}

}  // namespace

// Отчёт уходит клиенту ровно теми байтами, что положили в хвост, и ничем больше.
TEST(OutputTail, FlushSendsTheTailAndNothingElse) {
	SocketPair sockets;
	DescriptorData d;
	SetUpDescriptor(d, sockets);

	const auto report = MsdpReport();
	ASSERT_TRUE(iosystem::write_to_descriptor_with_options(&d, report.data(), report.size()));
	// Запись в сокет -- дело досылки, до неё клиент не видит ничего.
	EXPECT_TRUE(sockets.Drain().empty());
	EXPECT_EQ(report, d.pending_output);

	ASSERT_EQ(0, iosystem::FlushOutputTail(&d));

	EXPECT_EQ(report, sockets.Drain());
	EXPECT_TRUE(d.pending_output.empty());
	// Промпт не выводился заново, значит и признак его не менялся.
	EXPECT_EQ(1, d.has_prompt);
}

// А полный проход к тому же хвосту дописывает свой перевод строки с промптом -- та самая
// разница, из-за которой досылку и отделили. У дескриптора вне игры промпт пустой, так что в
// глаза бросается только перевод строки; у играющего там же оказывается всё приглашение.
TEST(OutputTail, FullPassAppendsItsOwnLineToTheTail) {
	SocketPair sockets;
	DescriptorData d;
	SetUpDescriptor(d, sockets);

	const auto report = MsdpReport();
	ASSERT_TRUE(iosystem::write_to_descriptor_with_options(&d, report.data(), report.size()));

	ASSERT_LT(0, iosystem::process_output(&d));

	const auto received = sockets.Drain();
	EXPECT_EQ(report + "\r\n", received);
	EXPECT_LT(report.size(), received.size());
}

// Хвост, который сокет взял не целиком, остаётся с начала и уходит следующей досылкой --
// порядок байтов при этом не рвётся.
TEST(OutputTail, WhatTheSocketDidNotTakeStaysInOrder) {
	if (!NonBlockingSocketsAreHonoured()) {
		GTEST_SKIP() << "здесь O_NONBLOCK на сокете не работает: переполнять буфер нельзя";
	}

	SocketPair sockets;
	DescriptorData d;
	SetUpDescriptor(d, sockets);

	// Заведомо больше, чем ядро возьмёт за раз, но меньше предела хвоста (512 КБ), на
	// котором связь уже считается оборванной.
	const std::string lump(256 * 1024, 'x');
	ASSERT_TRUE(iosystem::write_to_descriptor_with_options(&d, lump.data(), lump.size()));

	std::string received;
	while (!d.pending_output.empty()) {
		const auto left = d.pending_output.size();
		ASSERT_EQ(0, iosystem::FlushOutputTail(&d));
		received += sockets.Drain();
		// Читателя мы опорожняем каждый заход, так что хвост обязан убывать. Если он замер --
		// дальше крутиться незачем: это уже не задержка канала, а поломка досылки.
		ASSERT_LT(d.pending_output.size(), left) << "хвост не убывает: осталось " << left << " б";
	}

	EXPECT_TRUE(d.pending_output.empty());
	ASSERT_EQ(lump.size(), received.size());
	EXPECT_TRUE(lump == received);
}

TEST(OutputTail, TextAndMsdpShareOneOutputPass)
{
	SocketPair sockets;
	DescriptorData d;
	SetUpDescriptor(d, sockets);
	const auto report = MsdpReport();
	iosystem::write_to_output("before", &d);
	iosystem::PrepareGameEvent(&d, "event");
	ASSERT_TRUE(iosystem::write_to_descriptor_with_options(&d, report.data(), report.size()));
	iosystem::write_to_output("after", &d);
	EXPECT_TRUE(sockets.Drain().empty());
	ASSERT_GT(iosystem::process_output(&d), 0);
	EXPECT_EQ(sockets.Drain(), "\r\nbefore" + report + "after");
	EXPECT_FALSE(d.HasOutputTail());
}

TEST(OutputTail, GoAheadOnlyFollowsTheFinalPrompt)
{
	SocketPair sockets;
	DescriptorData d;
	SetUpDescriptor(d, sockets);
	d.state = EConState::kPlaying;
	d.character = std::make_shared<CharData>();
	d.character->player_specials = std::make_shared<player_special_data>();
	d.character->in_room = kNowhere;
	d.character->desc = &d;
	d.character->SetFlag(EPrf::kGoAhead);
	const auto report = MsdpReport();
	iosystem::write_to_output("before", &d);
	iosystem::PrepareGameEvent(&d, "event");
	ASSERT_TRUE(iosystem::write_to_descriptor_with_options(&d, report.data(), report.size()));
	iosystem::write_to_output("after", &d);
	ASSERT_GT(iosystem::process_output(&d), 0);
	EXPECT_EQ(sockets.Drain(), "\r\nbefore" + report + "after\r\n\xff\xf9");

	d.character->UnsetFlag(EPrf::kGoAhead);
	d.has_prompt = 0;
	iosystem::write_to_output("next", &d);
	ASSERT_GT(iosystem::process_output(&d), 0);
	EXPECT_EQ(sockets.Drain(), "next\r\n");
	d.character->desc = nullptr;
}

#if defined(HAVE_ZLIB)
TEST(OutputTail, LargeMccpFlushIsCompleteBeforeTheStreamEnds)
{
	SocketPair sockets;
	DescriptorData d;
	SetUpDescriptor(d, sockets);
	d.mccp_version = 2;
	ASSERT_EQ(iosystem::toggle_compression(&d), 1);
	const auto offset = d.pending_output.size();
	std::string payload;
	for (int i = 0; i < 4096; ++i)
	{
		payload += static_cast<char>(i / 256);
		payload += static_cast<char>(i % 256);
	}
	ASSERT_TRUE(iosystem::write_to_descriptor_with_options(&d, payload.data(), payload.size()));
	ASSERT_EQ(iosystem::FlushOutputTail(&d), 0);
	const auto first = sockets.Drain();
	ASSERT_GT(first.size(), offset + 2u * kSmallBufsize);
	EXPECT_TRUE(first.ends_with(std::string("\0\0\xff\xff", 4)));
	ASSERT_EQ(iosystem::toggle_compression(&d), 0);
	ASSERT_EQ(iosystem::FlushOutputTail(&d), 0);
	const auto bytes = first.substr(offset) + sockets.Drain();
	std::string decoded(payload.size(), '\0');
	uLongf size = static_cast<uLongf>(decoded.size());
	ASSERT_EQ(uncompress(reinterpret_cast<Bytef*>(decoded.data()), &size,
		reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uLong>(bytes.size())), Z_OK);
	EXPECT_EQ(decoded, payload);
}

TEST(OutputTail, OneMccpFlushForInterleavedTextAndEvents)
{
	SocketPair sockets;
	DescriptorData d;
	SetUpDescriptor(d, sockets);
	d.mccp_version = 2;
	ASSERT_EQ(iosystem::toggle_compression(&d), 1);
	const auto report = MsdpReport();
	for (int n = 0; n < 2; ++n)
	{
		iosystem::write_to_output("line", &d);
		iosystem::PrepareGameEvent(&d, "event");
		ASSERT_TRUE(iosystem::write_to_descriptor_with_options(&d, report.data(), report.size()));
	}
	iosystem::write_to_output("last", &d);
	ASSERT_GT(iosystem::process_output(&d), 0);
	const auto first = sockets.Drain();
	const std::string marker = "\xff\xfa\x56\xff\xf0";
	const std::string flush("\0\0\xff\xff", 4);
	ASSERT_TRUE(first.starts_with(marker));
	EXPECT_TRUE(first.ends_with(flush));
	EXPECT_EQ(first.find(flush), first.size() - flush.size());
	ASSERT_TRUE(iosystem::write_to_descriptor_with_options(&d, report.data(), report.size()));
	EXPECT_TRUE(d.HasOutputTail());
	ASSERT_EQ(iosystem::FlushOutputTail(&d), 0);
	const auto second = sockets.Drain();
	EXPECT_TRUE(second.ends_with(flush));
	EXPECT_FALSE(d.HasOutputTail());
	ASSERT_EQ(iosystem::toggle_compression(&d), 0);
	ASSERT_EQ(iosystem::FlushOutputTail(&d), 0);
	const auto compressed = first.substr(marker.size()) + second + sockets.Drain();
	const auto expected = "\r\nline" + report + "line" + report + "last" + report;
	std::string received(expected.size(), '\0');
	uLongf size = static_cast<uLongf>(received.size());
	ASSERT_EQ(uncompress(reinterpret_cast<Bytef*>(received.data()), &size,
		reinterpret_cast<const Bytef*>(compressed.data()), static_cast<uLong>(compressed.size())), Z_OK);
	EXPECT_EQ(received, expected);
}
#endif

TEST(OutputTail, PromptRespectsLineEndingsAndSwitchedCharacters)
{
	SocketPair sockets;
	DescriptorData d;
	SetUpDescriptor(d, sockets);
	d.state = EConState::kPlaying;
	d.keytable = kCodePageUTF8;
	d.character = std::make_shared<CharData>();
	d.character->player_specials = std::make_shared<player_special_data>();
	d.character->in_room = kNowhere;
	d.character->desc = &d;
	auto output = [&](const char* line)
	{
		d.has_prompt = 0;
		iosystem::write_to_output(line, &d);
		EXPECT_GT(iosystem::process_output(&d), 0);
		return sockets.Drain();
	};
	EXPECT_EQ(output("line\r\n"), "line\r\n\r\n");
	d.character->SetFlag(EPrf::kCompact);
	EXPECT_EQ(output("line"), "line\r\n");
	EXPECT_EQ(output("line\r"), "line\r");
	EXPECT_EQ(output("line\r\n"), "line\r\n");
	// При переключении исходный персонаж остаётся в original со своими настройками.
	d.character->desc = nullptr;
	d.original = d.character;
	d.character = std::make_shared<CharData>();
	d.character->SetNpcAttribute(true);
	d.character->player_specials = player_special_data::s_for_mobiles;
	d.character->SetFlag(EMobFlag::kNpc);
	d.character->set_name("Wolf");
	d.character->desc = &d;
	EXPECT_EQ(output("line"), "lineWolf-> ");

	d.character->desc = nullptr;
	d.character = d.original;
	d.original.reset();
	d.character->desc = &d;
	EXPECT_EQ(output("line\r\n"), "line\r\n");
	d.character->desc = nullptr;
}

#if defined(HAS_EPOLL) && defined(HAVE_ZLIB)
TEST(OutputTail, EpollSendsCompressedEventsWithoutAnotherPrompt)
{
	SocketPair sockets;
	DescriptorData d;
	SetUpDescriptor(d, sockets);
	const int poller = epoll_create1(0);
	ASSERT_GE(poller, 0);
	epoll_event event{};
	event.events = EPOLLOUT;
	event.data.ptr = &d;
	const auto registered = epoll_ctl(poller, EPOLL_CTL_ADD, sockets.server(), &event);
	if (registered != 0)
	{
		close(poller);
		FAIL() << "epoll_ctl";
	}
	d.mccp_version = 2;
	EXPECT_EQ(iosystem::toggle_compression(&d), 1);
	process_io(poller, -1, &event, 1);
	EXPECT_EQ(sockets.Drain(), "\xff\xfa\x56\xff\xf0");

	// После маркера в очереди остаётся только несжатый отчёт. Без нового текста его тоже надо отдать.
	const auto report = MsdpReport();
	iosystem::write_to_descriptor_with_options(&d, report.data(), report.size());
	EXPECT_TRUE(d.pending_output.empty());
	EXPECT_FALSE(d.mccp_output.empty());
	process_io(poller, -1, &event, 1);
	const auto first = sockets.Drain();
	EXPECT_FALSE(first.empty());
	EXPECT_FALSE(d.HasOutputTail());
	EXPECT_EQ(d.has_prompt, 1);
	EXPECT_EQ(iosystem::toggle_compression(&d), 0);
	process_io(poller, -1, &event, 1);
	close(poller);

	const auto bytes = first + sockets.Drain();
	std::string decoded(report.size(), '\0');
	uLongf size = static_cast<uLongf>(decoded.size());
	ASSERT_EQ(uncompress(reinterpret_cast<Bytef*>(decoded.data()), &size,
		reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uLong>(bytes.size())), Z_OK);
	EXPECT_EQ(decoded, report);
}
#endif
