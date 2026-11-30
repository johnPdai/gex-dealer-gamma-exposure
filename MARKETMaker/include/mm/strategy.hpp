// What a market-making strategy sees and what it is allowed to do.
//
// The strategy sees only public information (the book, the clock, its own
// account). It never sees the hidden fair value or who it traded with -- that is
// exactly the information disadvantage a real market maker has.
#pragma once

#include <cstddef>
#include <optional>

#include "mm/order_book.hpp"

namespace mm {

struct MarketView {
    double time = 0.0;
    std::optional<Price> best_bid;
    std::optional<Price> best_ask;
    std::optional<Price> last_trade;
    const OrderBook* book = nullptr;  // read-only access to depth / snapshot

    std::optional<double> mid() const {
        if (!best_bid || !best_ask) return std::nullopt;
        return 0.5 * static_cast<double>(*best_bid + *best_ask);
    }
};

// The strategy's position. Cash and prices are in ticks.
struct Account {
    Qty inventory = 0;  // +long / -short
    double cash = 0.0;  // starts at 0: selling adds, buying subtracts
    Qty bought = 0;
    Qty sold = 0;
    std::size_t fills = 0;

    // Mark-to-market value if the inventory were closed at `mark`.
    double equity(double mark) const { return cash + static_cast<double>(inventory) * mark; }
};

struct Fill {
    double time;
    Side side;      // the strategy's side: Buy = it bought
    Price price;
    Qty qty;
    bool is_maker;  // true = its resting quote was hit; false = it crossed the spread
};

struct QuoteSide {
    Price price;
    Qty qty;
};

// Desired quotes for the next interval. An empty side means "pull that quote".
struct Quotes {
    std::optional<QuoteSide> bid;
    std::optional<QuoteSide> ask;
};

class Strategy {
public:
    virtual ~Strategy() = default;

    // Called every `strategy_interval` seconds. The simulator cancels/replaces
    // the strategy's resting orders so the book matches the returned quotes.
    // A quote left at the same price and size keeps its place in the queue.
    virtual Quotes on_tick(const MarketView& market, const Account& account) = 0;

    // Called once per fill, after `account` has been updated.
    virtual void on_fill(const Fill& /*fill*/, const Account& /*account*/) {}
};

}  // namespace mm
