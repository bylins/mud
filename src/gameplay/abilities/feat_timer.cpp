#include "feat_timer.h"
#include "feat_text.h"

#include "utils/logger.h"
#include "utils/utils_parse.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace feats {

namespace {

// Reads the optional integer attribute `key`; returns false if there is none.
bool ReadTimerAttr(parser_wrapper::DataNode &node, const char *key, int &out) {
	const char *value = node.GetValue(key);
	if (!value || !*value) {
		return false;
	}
	try {
		out = parse::ReadAsInt(value);
	} catch (const std::exception &) {
		throw std::runtime_error(std::string("bad ") + key + " " + value);
	}
	return true;
}

FeatTimer ParseTimer(parser_wrapper::DataNode &node) {
	FeatTimer timer;
	timer.has_base = ReadTimerAttr(node, "base", timer.base);
	const bool has_min = ReadTimerAttr(node, "min", timer.min);
	const bool has_divisor = ReadTimerAttr(node, "remort_divisor", timer.remort_divisor);
	const bool has_charges = ReadTimerAttr(node, "charges", timer.charges);
	if (!timer.has_base) {
		if (has_min || has_divisor || has_charges) {
			throw std::runtime_error("min, remort_divisor and charges need base");
		}
		return timer;
	}
	if (timer.base < 1 || timer.base > FeatTimer::kMaxDelay) {
		throw std::runtime_error("base must be within 1.." + std::to_string(FeatTimer::kMaxDelay));
	}
	if (timer.min < 1) {
		throw std::runtime_error("min must be at least 1");
	}
	if (timer.min > timer.base) {
		throw std::runtime_error("min is above base");
	}
	if (timer.remort_divisor < 0) {
		throw std::runtime_error("remort_divisor must not be negative");
	}
	if (timer.charges < 1) {
		throw std::runtime_error("charges must be at least 1");
	}
	if (timer.base * timer.charges > FeatTimer::kMaxDelay) {
		throw std::runtime_error("base * charges must not exceed " + std::to_string(FeatTimer::kMaxDelay));
	}
	return timer;
}

} // namespace

int FeatTimer::CalcDelay(int remorts) const {
	int delay = base;
	if (remort_divisor > 0) {
		delay -= std::max(0, remorts) / remort_divisor;
	}
	return std::max(min, delay);
}

int FeatTimer::ChargesLeft(int remorts, int hours_left) const {
	if (!has_base) {
		return 0;
	}
	const int delay = CalcDelay(remorts);
	return std::max(0, delay * charges - std::max(0, hours_left)) / delay;
}

int FeatTimer::NextChargeIn(int remorts, int hours_left) const {
	if (!has_base || hours_left <= 0) {
		return 0;
	}
	const int missing = charges - ChargesLeft(remorts, hours_left);
	if (missing <= 0) {
		return 0;
	}
	// The timer holds `missing` delays at most; all of them but the next one's are still ahead.
	return hours_left - CalcDelay(remorts) * (missing - 1);
}

std::string FeatTimer::Describe() const {
	if (!has_base) {
		return "set in code";
	}
	const std::string uses = (charges > 1) ? fmt::format(", {} charges", charges) : std::string{};
	if (remort_divisor > 0) {
		return fmt::format("{} - {} hours, at least {}{}", base, RemortsShare(remort_divisor), min, uses);
	}
	return fmt::format("{} hours{}", base, uses);
}

std::optional<FeatTimer> FeatTimer::Parse(parser_wrapper::DataNode &node, EFeat owner) {
	if (!node.GoToChild("timed")) {
		return std::nullopt;
	}
	std::optional<FeatTimer> result;
	try {
		result = ParseTimer(node);
	} catch (const std::exception &e) {
		err_log("Feat [%s]: invalid <timed> dropped (%s).", NAME_BY_ITEM<EFeat>(owner).c_str(), e.what());
	}
	node.GoToParent();
	return result;
}

} // namespace feats

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
