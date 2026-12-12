#ifndef BYLINS_UTILS_ACCUM_PROFILER_H_
#define BYLINS_UTILS_ACCUM_PROFILER_H_

#include "utils_time.h"

#include <string>
#include <vector>

namespace utils {

// Накопительный профайлер. Пошаговый (CSteppedProfiler) мерит этапы, идущие подряд, а в раунде
// боя урон, сообщения, обереги и смерть чередуются по сотням целей. Этот суммирует время по
// именованным участкам за один проход (Start .. Finish) и, если проход вышел дольше порога,
// пишет в сислог одну строку: участки по убыванию суммарного времени и сколько раз каждый
// вызывался. Время участка включает вложенные участки.
//
// Вне прохода (между Finish и следующим Start) участки ничего не считают, так что ставить их
// можно и в общий код, который зовется не только из боя.
class CAccumProfiler {
 public:
	CAccumProfiler(const char *name, double threshold) : m_name(name), m_threshold(threshold) {}

	void Start();
	void Finish();
	bool active() const { return m_active; }
	// name -- строковый литерал: участки ищутся по адресу строки, без сравнения текста.
	void Add(const char *name, double seconds);

 private:
	struct Slot {
		const char *name;
		double seconds;
		long calls;
	};

	const char *m_name;
	double m_threshold;
	bool m_active{false};
	std::vector<Slot> m_slots;
	CExecutionTimer m_timer;
};

// Замер одного участка: от создания до выхода из области видимости.
class CAccumScope {
 public:
	CAccumScope(CAccumProfiler &profiler, const char *name)
		: m_profiler(profiler.active() ? &profiler : nullptr), m_name(name) {}
	~CAccumScope() { Stop(); }
	// Закончить замер раньше выхода из области видимости.
	void Stop() {
		if (m_profiler) {
			m_profiler->Add(m_name, m_timer.delta().count());
			m_profiler = nullptr;
		}
	}
	CAccumScope(const CAccumScope &) = delete;
	CAccumScope &operator=(const CAccumScope &) = delete;

 private:
	CAccumProfiler *m_profiler;
	const char *m_name;
	CExecutionTimer m_timer;
};

// Профайлер пульса боя (perform_violence).
CAccumProfiler &ViolenceProfiler();

}  // namespace utils

#endif  // BYLINS_UTILS_ACCUM_PROFILER_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
