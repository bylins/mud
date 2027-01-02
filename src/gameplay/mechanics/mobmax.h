// $RCSfile$     $Date$     $Revision$
// Copyright (c) 2008 Krodo
// Part of Bylins http://www.mud.ru

#ifndef MOBMAX_HPP_INCLUDED
#define MOBMAX_HPP_INCLUDED

#include "engine/core/conf.h"
#include "engine/core/sysdep.h"
#include "engine/structs/structs.h"

#include <cstdint>
#include <list>
#include <map>

int get_max_kills(const int level);

class BufferedFileWriter;

class MobMax {
 public:
	using mobmax_stats_t = std::map<int, int>;    ///< maps level to count

	void get_stats(mobmax_stats_t &result) const;

	static void init();
	static int get_level_by_vnum(int vnum);

	int get_kill_count(int vnum) const;
	bool add(CharData* ch, int vnum, int count, int level);
	std::uint64_t Revision() const
	{
		return revision_ > thresholds_ ? revision_ : thresholds_;
	}
	void load(CharData *ch, int vnum, int count, int level);
	void remove(int vnum);
	void save(BufferedFileWriter &saved) const;
	void clear();

 private:
	// Версия меняется при личном зачёте и при пересчёте общих порогов после обновления зон.
	inline static std::uint64_t sequence_{};
	inline static std::uint64_t thresholds_{};
	std::uint64_t revision_ = ++sequence_;
	void refresh(int level);

	struct mobmax_data {
		mobmax_data(int in_vnum, int in_count, int in_level)
			: vnum(in_vnum), count(in_count), level(in_level) {};
		// внум моба
		int vnum;
		// кол-во мобов
		int count;
		// их уровень
		int level;
	};

	typedef std::list<mobmax_data> MobMaxType;
	MobMaxType mobmax_;
};

#endif // MOBMAX_HPP_INCLUDED

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
