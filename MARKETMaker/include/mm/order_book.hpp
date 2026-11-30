// Limit order book with a price-time priority matching engine.
//
// Prices are integer ticks (e.g. 1 tick = $0.01) so there is no floating-point
// comparison anywhere in the matching logic.
//
// v0 design (clear first, fast later):
//   bids: std::map<price, Level, greater>  -> begin() is the best bid
//   asks: std::map<price, Level, less>     -> begin() is the best ask
//   Level: std::list<Order> in arrival order (time priority) + cached total qty
//   index: order id -> (side, price, list iterator) for O(1) cancel
#pragma once

#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace mm {

using Price = std::int64_t;
using Qty = std::int64_t;
using OrderId = std::uint64_t;

enum class Side { Buy, Sell };

struct Trade {
    OrderId taker_id;   // the incoming (aggressive) order
    OrderId maker_id;   // the resting (passive) order it hit
    Side taker_side;
    Price price;        // always the maker's price
    Qty qty;
    Qty maker_remaining;  // maker's size left after this fill (0 = fully filled)
};

struct Order {
    OrderId id;
    Side side;
    Price price;
    Qty qty;  // remaining quantity
};

class OrderBook {
public:
    // Match against the opposite side, then rest any remainder at `price`.
    // Throws std::invalid_argument on qty <= 0 or a duplicate live id.
    std::vector<Trade> add_limit(OrderId id, Side side, Price price, Qty qty);

    // Immediate-or-cancel at any price; unfilled remainder is discarded.
    std::vector<Trade> add_market(OrderId id, Side side, Qty qty);

    // Returns false if the id is not resting in the book.
    bool cancel(OrderId id);

    // Reduce a resting order's size without losing time priority.
    bool reduce(OrderId id, Qty new_qty);

    std::optional<Price> best_bid() const;
    std::optional<Price> best_ask() const;
    Qty depth_at(Side side, Price price) const;
    std::size_t order_count() const { return index_.size(); }
    std::size_t level_count(Side side) const;
    const Order* find(OrderId id) const;

    // Top `levels` price levels as (price, total qty), best first.
    std::vector<std::pair<Price, Qty>> snapshot(Side side, std::size_t levels) const;

private:
    struct Level {
        std::list<Order> orders;  // arrival order = time priority
        Qty total = 0;            // sum of orders[i].qty, kept in sync on every change
    };
    using BidMap = std::map<Price, Level, std::greater<Price>>;
    using AskMap = std::map<Price, Level, std::less<Price>>;

    struct Locator {
        Side side;
        Price price;
        std::list<Order>::iterator it;
    };

    template <class BookSide>
    void match(BookSide& opposite, OrderId taker, Side taker_side, std::optional<Price> limit,
               Qty& remaining, std::vector<Trade>& trades);

    void rest(OrderId id, Side side, Price price, Qty qty);

    BidMap bids_;
    AskMap asks_;
    std::unordered_map<OrderId, Locator> index_;
};

}  // namespace mm
