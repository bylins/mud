#pragma once

#include <memory>
#include <string>

class CharData;
struct DescriptorData;

namespace msdp {

class TableValue;
struct ServiceState;

inline const std::string kServices = "SERVICE_OFFERS";

struct RepairOffer
{
	std::string provider;
	std::string item;
	std::string offer;
	std::string revision;
	int total{};
	int damage{};
};

bool CanAddressCharacter(CharData* viewer, CharData* candidate);
bool AnnounceService(CharData* viewer, CharData* npc, const std::string& command);
void ShowServices(CharData* viewer, char* argument, int cmd, int subcmd);
void DescribeServices(CharData* viewer, CharData* npc, const std::shared_ptr<TableValue>& person);
void UpdateServices(DescriptorData* d, bool requested);
void ForgetServices(DescriptorData* d, CharData* leaving);
RepairOffer CurrentRepair(DescriptorData* d);
void ForgetRepair(DescriptorData* d, CharData* leaving);

} // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
