#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

class CharData;
class ObjData;
struct DescriptorData;

namespace msdp {
class AbstractReporter;

struct KillState
{
	bool details{};
	std::map<std::string, std::size_t> species;
	std::string progress;
	std::uint64_t revision{};
};

struct BattleShare
{
	std::weak_ptr<CharData> player;
	std::uint64_t fight;
	long before{};
};

using BattleShares = std::vector<BattleShare>;

void UpdateKillProgress(DescriptorData* d, bool requested);
void NotifyKill(CharData* victim, CharData* killer, const std::set<CharData*>& credited);
void ExperienceReceived(CharData* player, long before);
BattleShares BattleParticipants(CharData* victim, CharData* killer);
void MarkBattleMoney(ObjData* corpse, const BattleShares& shares);
void BeginPickup(BattleShares& shares, int currency);
void EndPickup(const BattleShares& shares, int currency);
std::shared_ptr<AbstractReporter> KillPacket(CharData* viewer, CharData* victim, bool participated, bool last_hit, bool credited);
} // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
