#include "mm/order_book.hpp"

#include <algorithm>
#include <stdexcept>

namespace mm {

template <class BookSide>
void OrderBook::match(BookSide& opposite, OrderId taker, Side taker_side,
                      std::optional<Price> limit, Qty& remaining, std::vector<Trade>& trades) {
    while (remaining > 0 && !opposite.empty()) {
        auto level_it = opposite.begin();  // best opposite price
        const Price px = level_it->first;
        if (limit) {
            const bool crosses = taker_side == Side::Buy ? px <= *limit : px >= *limit;
            if (!crosses) break;
        }
        Level& level = level_it->second;
        while (remaining > 0 && !level.orders.empty()) {
            Order& maker = level.orders.front();  // oldest order at this price = time priority
            const Qty fill = std::min(remaining, maker.qty);
            remaining -= fill;
            maker.qty -= fill;
            level.total -= fill;
            trades.push_back({taker, maker.id, taker_side, px, fill, maker.qty});
            if (maker.qty == 0) {
                index_.erase(maker.id);
                level.orders.pop_front();
            }
        }
        if (level.orders.empty()) opposite.erase(level_it);
    }
}

void OrderBook::rest(OrderId id, Side side, Price price, Qty qty) {
    Level& level = side == Side::Buy ? bids_[price] : asks_[price];
    level.orders.push_back({id, side, price, qty});
    level.total += qty;
    index_[id] = {side, price, std::prev(level.orders.end())};
}

std::vector<Trade> OrderBook::add_limit(OrderId id, Side side, Price price, Qty qty) {
    if (qty <= 0) throw std::invalid_argument("qty must be positive");
    if (index_.count(id)) throw std::invalid_argument("duplicate order id");
    std::vector<Trade> trades;
    Qty remaining = qty;
    if (side == Side::Buy) match(asks_, id, side, price, remaining, trades);
    else match(bids_, id, side, price, remaining, trades);
    if (remaining > 0) rest(id, side, price, remaining);
    return trades;
}

std::vector<Trade> OrderBook::add_market(OrderId id, Side side, Qty qty) {
    if (qty <= 0) throw std::invalid_argument("qty must be positive");
    if (index_.count(id)) throw std::invalid_argument("duplicate order id");
    std::vector<Trade> trades;
    Qty remaining = qty;
    if (side == Side::Buy) match(asks_, id, side, std::nullopt, remaining, trades);
    else match(bids_, id, side, std::nullopt, remaining, trades);
    return trades;
}

bool OrderBook::cancel(OrderId id) {
    auto found = index_.find(id);
    if (found == index_.end()) return false;
    const Locator loc = found->second;
    index_.erase(found);
    if (loc.side == Side::Buy) {
        auto lvl = bids_.find(loc.price);
        lvl->second.total -= loc.it->qty;
        lvl->second.orders.erase(loc.it);
        if (lvl->second.orders.empty()) bids_.erase(lvl);
    } else {
        auto lvl = asks_.find(loc.price);
        lvl->second.total -= loc.it->qty;
        lvl->second.orders.erase(loc.it);
        if (lvl->second.orders.empty()) asks_.erase(lvl);
    }
    return true;
}

bool OrderBook::reduce(OrderId id, Qty new_qty) {
    auto found = index_.find(id);
    if (found == index_.end()) return false;
    if (new_qty <= 0) return cancel(id);
    const Locator& loc = found->second;
    Order& o = *loc.it;
    if (new_qty >= o.qty) return false;  // increasing size would need a new time stamp
    const Qty removed = o.qty - new_qty;
    if (loc.side == Side::Buy) bids_.find(loc.price)->second.total -= removed;
    else asks_.find(loc.price)->second.total -= removed;
    o.qty = new_qty;
    return true;
}

std::optional<Price> OrderBook::best_bid() const {
    if (bids_.empty()) return std::nullopt;
    return bids_.begin()->first;
}

std::optional<Price> OrderBook::best_ask() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
}

namespace {
template <class M>
Qty level_qty(const M& side, Price price) {
    auto it = side.find(price);
    return it == side.end() ? 0 : it->second.total;  // O(log levels), no walk
}

template <class M>
std::vector<std::pair<Price, Qty>> top(const M& side, std::size_t levels) {
    std::vector<std::pair<Price, Qty>> out;
    for (auto it = side.begin(); it != side.end() && out.size() < levels; ++it)
        out.emplace_back(it->first, it->second.total);
    return out;
}
}  // namespace

Qty OrderBook::depth_at(Side side, Price price) const {
    return side == Side::Buy ? level_qty(bids_, price) : level_qty(asks_, price);
}

std::size_t OrderBook::level_count(Side side) const {
    return side == Side::Buy ? bids_.size() : asks_.size();
}

const Order* OrderBook::find(OrderId id) const {
    auto it = index_.find(id);
    return it == index_.end() ? nullptr : &*it->second.it;
}

std::vector<std::pair<Price, Qty>> OrderBook::snapshot(Side side, std::size_t levels) const {
    return side == Side::Buy ? top(bids_, levels) : top(asks_, levels);
}

}  // namespace mm
