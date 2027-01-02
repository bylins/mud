#pragma once

#include <chrono>
#include <cstdint>

class CharData;
class ObjData;
struct DescriptorData;

namespace msdp {
class Variable;

void RequestAction(DescriptorData* d, const Variable& request,
	std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
std::uint64_t CurrentActionId(CharData* ch);
void ExecuteAction(DescriptorData* d, std::uint64_t id);
void ClearActions(DescriptorData* d);
void CancelPreparedAction(CharData* ch);
bool BeginPreparedAction(CharData* ch);
void EndPreparedAction(CharData* ch);
void ActionRefused(CharData* ch, const char* reason);
void MeleeMiss(CharData* ch);
bool MatchesActionCast(CharData* ch, CharData* target, int spell);
bool ConfirmRepair(CharData* ch, CharData* keeper, ObjData* item, int price, int damage);
void RepairCompleted(CharData* ch);
void ActionSpent(CharData* ch);
void CastOutcome(CharData* ch, bool success);
void AttackOutcome(CharData* ch, bool success);
void ActionPrepared(CharData* ch);
} // namespace msdp
