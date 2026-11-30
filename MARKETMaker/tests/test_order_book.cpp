#include <cstdio>
#include <random>
#include <stdexcept>

#include "mm/order_book.hpp"

using namespace mm;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            ++g_failed;                                                 \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

static void test_resting_and_spread() {
    OrderBook b;
    CHECK(!b.best_bid() && !b.best_ask());
    CHECK(b.add_limit(1, Side::Buy, 150, 10).empty());
    CHECK(b.add_limit(2, Side::Sell, 152, 5).empty());
    CHECK(*b.best_bid() == 150 && *b.best_ask() == 152);  // spread = 2 ticks
    CHECK(b.order_count() == 2);
}

static void test_price_priority() {
    OrderBook b;
    b.add_limit(1, Side::Sell, 153, 5);
    b.add_limit(2, Side::Sell, 151, 5);  // better price arrives later
    const auto t = b.add_limit(3, Side::Buy, 153, 3);
    CHECK(t.size() == 1 && t[0].maker_id == 2 && t[0].price == 151 && t[0].qty == 3);
}

static void test_time_priority_and_partial_fill() {
    OrderBook b;
    b.add_limit(1, Side::Buy, 150, 4);
    b.add_limit(2, Side::Buy, 150, 6);
    const auto t = b.add_limit(3, Side::Sell, 150, 5);
    CHECK(t.size() == 2);
    CHECK(t[0].maker_id == 1 && t[0].qty == 4);  // first in, first filled
    CHECK(t[1].maker_id == 2 && t[1].qty == 1);
    CHECK(t[0].maker_remaining == 0 && t[1].maker_remaining == 5);
    CHECK(b.depth_at(Side::Buy, 150) == 5);
    CHECK(b.find(1) == nullptr && b.find(2)->qty == 5);
    CHECK(!b.best_ask());  // seller fully filled, nothing rests
}

static void test_sweep_and_rest_remainder() {
    OrderBook b;
    b.add_limit(1, Side::Sell, 151, 2);
    b.add_limit(2, Side::Sell, 152, 2);
    b.add_limit(3, Side::Sell, 155, 2);
    const auto t = b.add_limit(4, Side::Buy, 152, 7);  // takes 151 and 152, rests 3 @152
    CHECK(t.size() == 2 && t[0].price == 151 && t[1].price == 152);
    CHECK(*b.best_bid() == 152 && b.depth_at(Side::Buy, 152) == 3);
    CHECK(*b.best_ask() == 155);
}

static void test_market_order() {
    OrderBook b;
    b.add_limit(1, Side::Buy, 150, 2);
    b.add_limit(2, Side::Buy, 149, 2);
    const auto t = b.add_market(3, Side::Sell, 10);  // only 4 available; rest discarded
    CHECK(t.size() == 2 && t[1].price == 149);
    CHECK(!b.best_bid() && b.order_count() == 0);
    CHECK(b.add_market(4, Side::Buy, 1).empty());  // empty book
}

static void test_cancel_and_reduce() {
    OrderBook b;
    b.add_limit(1, Side::Buy, 150, 5);
    b.add_limit(2, Side::Buy, 150, 5);
    CHECK(b.cancel(1));
    CHECK(!b.cancel(1));
    CHECK(b.depth_at(Side::Buy, 150) == 5);
    CHECK(b.reduce(2, 2) && b.depth_at(Side::Buy, 150) == 2);
    CHECK(!b.reduce(2, 9));  // cannot increase in place
    CHECK(b.cancel(2) && b.level_count(Side::Buy) == 0);
}

static void test_rejects() {
    OrderBook b;
    b.add_limit(1, Side::Buy, 150, 5);
    bool threw = false;
    try { b.add_limit(1, Side::Sell, 160, 1); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { b.add_limit(2, Side::Sell, 160, 0); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
}

static void test_random_invariants() {
    // Fuzz: book must never be crossed and volume must be conserved.
    OrderBook b;
    std::mt19937_64 rng(7);
    std::uniform_int_distribution<int> px(90, 110), qty(1, 20), kind(0, 9);
    // Mix: 50% limit, 10% market, 20% cancel, 20% reduce.
    Qty submitted = 0, traded = 0, cancelled = 0, discarded = 0;
    OrderId next = 1;
    std::vector<OrderId> ids;
    for (int i = 0; i < 20000; ++i) {
        const int k = kind(rng);
        if (k < 5) {
            const Side s = (rng() & 1) ? Side::Buy : Side::Sell;
            const Qty q = qty(rng);
            submitted += q;
            for (const auto& t : b.add_limit(next, s, px(rng), q)) traded += t.qty;
            ids.push_back(next++);
        } else if (k < 6) {
            const Side s = (rng() & 1) ? Side::Buy : Side::Sell;
            const Qty q = qty(rng);
            submitted += q;
            Qty filled = 0;
            for (const auto& t : b.add_market(next++, s, q)) filled += t.qty;
            traded += filled;
            discarded += q - filled;  // market remainder never rests
        } else if (!ids.empty()) {
            const OrderId id = ids[rng() % ids.size()];
            if (const Order* o = b.find(id)) {
                const Qty q = o->qty;
                if (k < 8) {
                    if (b.cancel(id)) cancelled += q;
                } else if (q > 1) {
                    const Qty nq = 1 + static_cast<Qty>(rng() % static_cast<std::uint64_t>(q - 1));
                    if (b.reduce(id, nq)) cancelled += q - nq;
                }
            }
        }
        if (b.best_bid() && b.best_ask()) CHECK(*b.best_bid() < *b.best_ask());
    }
    Qty resting = 0;
    for (auto s : {Side::Buy, Side::Sell})
        for (const auto& [p, q] : b.snapshot(s, 1000)) resting += q;
    // Each trade removes qty from both the taker and the maker.
    CHECK(submitted == 2 * traded + cancelled + discarded + resting);
    // Cached level totals must equal the sum of the live orders behind them.
    Qty by_order = 0;
    for (OrderId id : ids)
        if (const Order* o = b.find(id)) by_order += o->qty;
    CHECK(by_order == resting);
    CHECK(b.order_count() > 0);
}

int main() {
    test_resting_and_spread();
    test_price_priority();
    test_time_priority_and_partial_fill();
    test_sweep_and_rest_remainder();
    test_market_order();
    test_cancel_and_reduce();
    test_rejects();
    test_random_invariants();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
