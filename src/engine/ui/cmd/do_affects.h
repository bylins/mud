//
// Created by Sventovit on 07.09.2024.
//

#ifndef BYLINS_SRC_CMD_DO_AFFECTS_H_
#define BYLINS_SRC_CMD_DO_AFFECTS_H_

#include <string>
#include "gameplay/affects/affect_data.h"

class CharData;

struct VisibleAffect
{
	std::string name;
	std::string source;
	std::string slot;
	std::string stat;
	int delta = 0;
	int stacks = 1;
	int hours = 0;
	bool operator==(const VisibleAffect&) const = default;
};

VisibleAffect DescribeAffect(CharData* ch, const Affect<EApply>::shared_ptr& affect);

void do_affects(CharData *ch, char *argument, int cmd, int subcmd);

#endif //BYLINS_SRC_CMD_DO_AFFECTS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
