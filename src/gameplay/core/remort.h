//
// Created by Sventovit on 11.06.2026.
//

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :

#ifndef MUD_SRC_GAMEPLAY_CORE_REMORT_H_
#define MUD_SRC_GAMEPLAY_CORE_REMORT_H_

#include "engine/boot/cfg_manager.h"   // cfg_manager::ICfgLoader
#include "utils/parser_wrapper.h"      // parser_wrapper::DataNode
#include "engine/entities/entities_constants.h"   // EBaseStat

#include <memory>
#include <string>
#include <vector>

class CharData;

namespace remort {

void ProcessRemort(CharData *ch, char *argument, int subcmd);

int GetRealRemort(const CharData *ch);
int GetRealRemort(const std::shared_ptr<CharData> &ch);

void SetSkillAfterRemort(CharData *ch);
// The obligatory skill reset: clears every skill except those flagged kKeepOnRemort.
void ClearSkillsOnRemort(CharData *ch);

// --- issue.remort-system: parameters from cfg/remort.xml ---

// false: legacy system (+1 to every base stat per remort).
// true:  proportional system (the highest start stat gains +1/remort, the others scale to keep
//        their original ratio to it). See ApplyRemortStatGains.
[[nodiscard]] bool IsPointsBuy();

// The per-character skill cap: SkillCapStart() + remort_count * SkillCapIncrement().
[[nodiscard]] int SkillCapStart();
[[nodiscard]] int SkillCapIncrement();
[[nodiscard]] int CalcSkillCap(int remort_count);

// The obligatory full skill/spell reset gate (remort.cpp): true when
// remort_count >= stop_obligatory_reset && remort_count % period == 0.
[[nodiscard]] bool IsObligatoryResetDue(int remort_count);

// Base max-HP / max-moves a character is reset to on remort (remort.cpp).
[[nodiscard]] int RemortHp();
[[nodiscard]] int RemortMoves();

// issue.remort-system: compute the base stats a character has for `remort_count` remorts from their
// six start (creation) stats. Writes out[G_STR..G_CHA]. Legacy: start + remort_count each.
// Proportional (points_buy): out[i] = floor((max_start + remort_count) * start[i] / max_start).
// Glory is added by the caller on top. `start`/`out` are indexed by G_STR..G_CHA.
void ApplyRemortStatGains(const int *start, int *out, int remort_count);

// #4339: the base value of `stat` the character would have at the current remort had it been created
// with the most of that stat its class allows (gen_max), the other start stats as they really are.
// Follows the remort system in force (ApplyRemortStatGains); capped by the class cap of the stat.
// Glory and worn items are not included -- this is what the remort system itself gives.
[[nodiscard]] int ExpectedBaseStat(const CharData *ch, EBaseStat stat);

// cfg/remort.xml loader (boot via cfg_manager; `reload remort`; `vedun remort`). The editable
// elements are the file's sections, keyed by their tag names: system, abilities_reset, skill_cap,
// hp, moves, prices. A value that fails the checks keeps its default at load and refuses a Vedun
// save (Validate).
class RemortLoader : virtual public cfg_manager::IEditableCfgLoader {
 public:
	void Load(parser_wrapper::DataNode data) final;
	void Reload(parser_wrapper::DataNode data) final;
	[[nodiscard]] std::string EditableWhat() const final;
	[[nodiscard]] std::vector<cfg_manager::EditableElement> ListElements() const final;
	[[nodiscard]] cfg_manager::ValidationResult Validate(parser_wrapper::DataNode &doc) const final;
	[[nodiscard]] parser_wrapper::DataNode FindElementNode(parser_wrapper::DataNode root, const std::string &id) const final;
	[[nodiscard]] std::string CanonicalElementId(const std::string &id) const final;
	[[nodiscard]] parser_wrapper::DataNode CreateElementNode(parser_wrapper::DataNode root, const std::string &id) const final;
};

} // namespace remort

#endif //MUD_SRC_GAMEPLAY_CORE_REMORT_H_
