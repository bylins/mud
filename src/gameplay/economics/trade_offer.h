#pragma once

#include <cstdint>

// The game loop is single-threaded. A new placement, even of the same
// object in a recycled lot or shelf slot, is a different offer.
namespace trade {
using OfferKey = std::uint64_t;

inline OfferKey NewOffer() {
	static OfferKey next = 1;
	return next++;
}
}  // namespace trade
