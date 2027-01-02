#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>

class CharData;

namespace combat_log {
struct Totals
{
	std::uint64_t damage{};
	std::uint64_t healing{};
};

struct Journal
{
	bool show_events{};
	// Участник может уйти или погибнуть до конца боя. Не удерживаем его в мире.
	std::map<std::weak_ptr<CharData>, Totals, std::owner_less<>> members;
};

class Action
{
public:
	explicit Action(CharData* actor);
	~Action();
	Action(const Action&) = delete;
	Action& operator=(const Action&) = delete;

	static std::string Id(const CharData* source, std::uint64_t event);

private:
	CharData* actor_;
	Action* previous_;
	std::uint64_t first_{};
};

struct Result
{
	CharData* source;
	CharData* target;
	const char* kind;
	int amount;
	int absorbed;
	bool critical;
};

void DamageDone(CharData* source, CharData* target, int amount, int absorbed, bool critical);
void HealDone(CharData* source, CharData* target, int amount);
void PrintFight(CharData* viewer);
Totals MemberTotals(const CharData* viewer, const CharData* member);
} // namespace combat_log

namespace msdp {
void SendCombatResult(CharData* viewer, const combat_log::Result& result);
} // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
