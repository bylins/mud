#pragma once

#include "gameplay/economics/trade_offer.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class CharData;

namespace msdp {
class ArrayValue;

struct Quote {
	trade::OfferKey key;
	std::uint64_t id;
	int number;
	long price;
	bool primary;
};

// One last displayed list per market. The server keeps neither objects nor
// merchants alive, and never issues an object UID as a public identifier.
struct TradeSnapshot {
	std::weak_ptr<CharData> buyer;
	std::weak_ptr<CharData> keeper;
	std::string currency;
	std::vector<Quote> quotes;

	std::optional<Quote> find(std::string_view argument) const;
};

enum class Market { kShop, kBazaar, kAuction };

struct TradeViews {
	TradeSnapshot shop;
	TradeSnapshot bazaar;
	TradeSnapshot auction;

	TradeSnapshot &get(Market market) {
		if (market == Market::kShop) {
			return shop;
		}
		return market == Market::kAuction ? auction : bazaar;
	}
};

bool TradeSubscribed(const CharData *buyer);
std::optional<Quote> FindQuote(const CharData *buyer, Market market, CharData *keeper, const std::string &currency,
							   std::string_view argument);

class TradeList {
 public:
	TradeList(const CharData *buyer, Market market, CharData *keeper, const std::string &currency);
	explicit operator bool() const { return items_ != nullptr; }
	void add(trade::OfferKey key, int number, const std::string &name, long price,
			 int count, const char *kind, bool primary = true, const std::string &condition = {});
	void send();

 private:
	const CharData *buyer_;
	Market market_;
	CharData *keeper_;
	std::shared_ptr<ArrayValue> items_;
	TradeSnapshot snapshot_;
};
}  // namespace msdp
