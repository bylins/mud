#pragma once

#include <map>
#include <string>

class BufferedFileWriter;
class CharData;
class Player;
struct DescriptorData;

namespace journal {
inline const std::string kState = "QUEST_STATE";

struct Objective
{
	int prototype{};
	int required{};
	int turned{};
	int credited{};
	std::string name;
};

struct Entry
{
	int stage{};
	bool completed{};
	std::string title;
	std::map<int, Objective> goals;
};

using Journal = std::map<int, Entry>;

void Save(const Journal& entries, BufferedFileWriter& file);
void Restore(Journal& entries, const std::string& line);
bool Apply(CharData* ch, const std::string& command);
void DailyPaid(CharData* ch, int id, const std::string& title, long amount);
void Show(CharData* ch);
void Update(DescriptorData* d, bool requested);
} // namespace journal

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
