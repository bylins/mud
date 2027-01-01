#pragma once

#include <chrono>
#include <memory>
#include <string>

struct DescriptorData;

namespace msdp {
class TableValue;
inline const std::string kSpellbook = "SPELLBOOK";
inline const std::string kSkills = "SKILLS";

bool IsBook(const std::string& name) noexcept;
void ResetBooks(DescriptorData* d);
void UpdateBooks(DescriptorData* d, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
void UpdateBooksForPulse(DescriptorData* first, int pulse);
void SendBook(DescriptorData* d, const std::string& name);
void ForgetBook(DescriptorData* d, const std::string& name);
std::string ViewText(const DescriptorData* descriptor, std::string text);
void DeliverBook(DescriptorData* d, const std::string& name, const std::shared_ptr<TableValue>& table);
}  // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
