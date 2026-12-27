#include "accum_profiler.h"

#include "logger.h"

#include <algorithm>

#include <fmt/format.h>

namespace utils {

void CAccumProfiler::Start() {
	m_slots.clear();
	m_active = true;
	m_timer.restart();
}

void CAccumProfiler::Add(const char *name, double seconds) {
	for (auto &slot : m_slots) {
		if (slot.name == name) {
			slot.seconds += seconds;
			++slot.calls;
			return;
		}
	}
	m_slots.push_back({name, seconds, 1});
}

void CAccumProfiler::Finish() {
	// Сначала выключаем: сама запись отчета в сислог не должна попасть в замер.
	m_active = false;
	const double total = m_timer.delta().count();
	if (total <= m_threshold) {
		return;
	}
	std::sort(m_slots.begin(), m_slots.end(),
			  [](const Slot &a, const Slot &b) { return a.seconds > b.seconds; });
	std::string report = fmt::format("{} profile {:.6f} s:", m_name, total);
	for (const auto &slot : m_slots) {
		report += fmt::format(" {} {:.6f} ({}),", slot.name, slot.seconds, slot.calls);
	}
	report.pop_back();
	log("%s", report.c_str());
}

CAccumProfiler &ViolenceProfiler() {
	// Порог 20 мс: обычный раунд укладывается в единицы миллисекунд, отчет пишется только
	// по тяжелым (рейды, большие бои).
	static CAccumProfiler profiler("Violence", 0.020);
	return profiler;
}

}  // namespace utils

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
