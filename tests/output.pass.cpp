#include <gtest/gtest.h>

#include "engine/core/config.h"
#include "engine/core/iosystem.h"
#include "engine/db/db.h"
#include "engine/entities/char_data.h"
#include "engine/network/descriptor_data.h"

#include "utils/logger.h"
#include "utils/logging/file_log_sender.h"
#include "utils/logging/log_manager.h"

#include <cstdio>
#include <map>
#include <memory>
#include <string>

// Фаза вывода решает, что сделать с дескриптором: полный проход (вывод плюс промпт) или
// только досылку неотправленного хвоста. Спутать их дорого: полный проход всегда дописывает
// промпт, а хвост за собой оставляет каждый MSDP-отчёт -- так в #4238 вышло, что игрок,
// стоящий рядом с дерущейся группой, получал промпт на пустом месте каждый боевой раунд
// (GROUP уходит всем согруппникам в комнате раз в раунд), не имея ни строки своего вывода.

namespace {

using iosystem::ChooseOutputPass;
using iosystem::EOutputPass;

constexpr bool kPromptShown = true;
constexpr bool kPromptPending = false;
constexpr bool kHasOutput = true;
constexpr bool kNoOutput = false;
constexpr bool kHasTail = true;
constexpr bool kNoTail = false;

}  // namespace

// Собственно та регрессия: промпт уже выведен, своего вывода нет, а хвост остался.
TEST(OutputPass, TailAloneDoesNotReprintThePrompt) {
	EXPECT_EQ(EOutputPass::kTailOnly, ChooseOutputPass(kPromptShown, kNoOutput, kHasTail));
}

TEST(OutputPass, NewOutputGetsTheFullPass) {
	EXPECT_EQ(EOutputPass::kFull, ChooseOutputPass(kPromptShown, kHasOutput, kNoTail));
}

// Промпт ещё не выведен (игрок только что ввёл команду) -- проход нужен даже без вывода.
TEST(OutputPass, PendingPromptGetsTheFullPass) {
	EXPECT_EQ(EOutputPass::kFull, ChooseOutputPass(kPromptPending, kNoOutput, kNoTail));
}

// Если есть и то и другое, хвост всё равно уйдёт: полный проход кончается его досылкой.
TEST(OutputPass, OutputAndTailTogetherGetTheFullPass) {
	EXPECT_EQ(EOutputPass::kFull, ChooseOutputPass(kPromptShown, kHasOutput, kHasTail));
	EXPECT_EQ(EOutputPass::kFull, ChooseOutputPass(kPromptPending, kNoOutput, kHasTail));
}

TEST(OutputPass, NothingWaitingIsNothingToDo) {
	EXPECT_EQ(EOutputPass::kNothing, ChooseOutputPass(kPromptShown, kNoOutput, kNoTail));
}

namespace {

class MobDiagnostic final : public logging::FileLogSender
{
 public:
	using FileLogSender::Info;
	void Info(const std::string& message, const std::map<std::string, std::string>&) override
	{
		messages += message;
	}

	std::string messages;
};

}  // namespace

TEST(OutputPass, ReleasingMobWithoutPrototypeAfterInvalidSwitch)
{
	const auto saved_index = mob_index;
	const auto saved_top = top_of_mobt;
	const auto saved_file = logfile;
	const bool was_enabled = runtime_config.logging_enabled();
	auto& logs = logging::LogManager::Instance();
	auto saved_senders = std::move(logs.m_senders);
	auto capture = std::make_unique<MobDiagnostic>();
	auto* diagnostic = capture.get();
	logs.AddSender(std::move(capture));
	logfile = stderr;
	runtime_config.enable_logging();

	// После ошибочного переключения у моба остались настройки игрока.
	auto release = [&](MobRnum rnum, int expected_vnum)
	{
		diagnostic->messages.clear();
		DescriptorData d;
		d.character = std::make_shared<CharData>();
		d.character->SetNpcAttribute(true);
		d.character->set_rnum(rnum);
		d.character->set_name("Wolf");
		d.character->player_specials = std::make_shared<player_special_data>();
		const std::weak_ptr<player_special_data> settings = d.character->player_specials;
		EXPECT_FALSE(settings.expired());
		d.character.reset();
		EXPECT_TRUE(settings.expired());
		const auto number = "(#" + std::to_string(expected_vnum) + ") had player_specials allocated!";
		EXPECT_NE(diagnostic->messages.find(number), std::string::npos) << diagnostic->messages;
	};

	IndexData index(9704);
	mob_index = &index;
	top_of_mobt = 0;
	release(kNobody, kNobody);
	release(0, 9704);
	release(1, kNobody);
	mob_index = nullptr;
	release(0, kNobody);

	if (!was_enabled)
	{
		runtime_config.disable_logging();
	}
	logfile = saved_file;
	logs.m_senders = std::move(saved_senders);
	top_of_mobt = saved_top;
	mob_index = saved_index;
}
