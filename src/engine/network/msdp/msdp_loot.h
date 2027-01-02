#pragma once

#include <memory>

class CharData;
class ObjData;

namespace msdp {
struct LootSource;
struct LootFight;

// Запоминаем участников до остановки боя. При разборе трупа у них уже может быть другая цель.
class LootBattle
{
 public:
	LootBattle(CharData* victim, CharData* killer);
	~LootBattle();
	LootBattle(const LootBattle&) = delete;
	LootBattle& operator=(const LootBattle&) = delete;

 private:
	CharData* victim_;
};

void MarkCorpseLoot(CharData* victim, ObjData* corpse);
void MarkGroundLoot(CharData* victim, ObjData* item);
void InspectLoot(CharData* viewer, ObjData* container);
void ReceiveLoot(CharData* viewer, ObjData* item, ObjData* bag, const std::shared_ptr<LootSource>& source);
} // namespace msdp

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
