#ifndef BYLINS_MEMORIZE_H
#define BYLINS_MEMORIZE_H

#include <utility>
#include <vector>

class CharData;
enum class ESpell;

std::vector<std::pair<ESpell, int>> MemorizationOrder(const CharData* ch);
int NextMemorizationSeconds(CharData* ch, int gain);

void do_memorize(CharData *ch, char *argument, int/* cmd*/, int/* subcmd*/);

#endif //BYLINS_MEMORIZE_H
