// Agent-based market simulator built on the order book.
//
// Who trades:
//   * Noise traders   - no information. Post limit orders around the current mid,
//                       cancel them after a random lifetime, and occasionally send
//                       market orders in a random direction. They provide the
//                       background liquidity and are who a market maker earns from.
//   * Informed traders- see the hidden fair value V. When a quote is stale
//                       (ask <= V - edge or bid >= V + edge) they take it. They are
//                       who a market maker loses to (adverse selection) and they are
//                       also what drags the book price toward V.
//   * The strategy    - optional. Quotes both sides through the Strategy interface.
//
// Fair value V (in ticks) follows a jump diffusion:
//   V(t+dt) = V(t) + sigma * sqrt(dt) * Z + [jump with prob 1-exp(-jump_rate*dt)] * jump_sigma * Z'
//
// All arrivals are Poisson: the gap to the next arrival is Exponential(rate).
// Time is in seconds, prices in integer ticks.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <unordered_map>
#include <vector>

#include "mm/event_queue.hpp"
#include "mm/order_book.hpp"
#include "mm/strategy.hpp"

namespace mm {

enum class Owner { Noise, Informed, Strategy };

struct SimConfig {
    std::uint64_t seed = 42;
    double horizon = 3600.0;             // seconds simulated
    Price initial_price = 10000;         // where noise traders first centre their orders
    std::optional<double> initial_fair;  // defaults to initial_price

    // Fair-value process
    double fv_dt = 1.0;               // step size, seconds
    double sigma = 0.5;               // diffusion vol, ticks per sqrt(second)
    double jump_rate = 1.0 / 600.0;   // jumps per second
    double jump_sigma = 10.0;         // std dev of one jump, ticks

    // Noise traders
    double noise_limit_rate = 2.0;    // limit orders per second
    double noise_market_rate = 0.25;  // market orders per second
    double noise_cancel_rate = 0.02;  // per resting order per second (mean life = 1/rate)
    double noise_offset_mean = 4.0;   // mean distance from the mid, ticks (geometric)
    Qty noise_max_qty = 10;           // size ~ Uniform{1..max}

    // Informed traders
    double informed_rate = 0.2;       // looks per second
    double informed_edge = 1.5;       // minimum profit per unit before trading, ticks
    Qty informed_max_qty = 20;

    // Strategy and recording
    double strategy_start = 60.0;     // let the book fill up first
    double strategy_interval = 1.0;
    double sample_interval = 1.0;
};

struct Sample {
    double time;
    double fair;
    std::optional<Price> bid, ask;
    Qty inventory;  // strategy inventory
    double equity;  // strategy cash + inventory marked at fair value
};

struct TradeRecord {
    double time;
    Price price;
    Qty qty;
    Side taker_side;
    Owner taker, maker;
    double fair;  // fair value at the moment of the trade
};

struct FillRecord {
    Fill fill;
    Owner counterparty;  // hidden from the strategy, kept for P&L attribution (M3)
    double fair;
};

struct SimResult {
    std::vector<Sample> samples;
    std::vector<TradeRecord> trades;
    std::vector<FillRecord> fills;  // strategy fills only
    Account account;
    double final_fair = 0.0;
    std::size_t events = 0;
    std::size_t noise_limits = 0, noise_markets = 0, noise_cancels = 0;
    std::size_t informed_looks = 0, informed_orders = 0;
    std::size_t strategy_ticks = 0, rejected_quotes = 0;
};

class Simulator {
public:
    // `strategy` may be null (market runs with noise + informed traders only).
    // The simulator does not own it.
    explicit Simulator(const SimConfig& cfg, Strategy* strategy = nullptr);

    // Runs the whole horizon. Call once per Simulator.
    SimResult run();

    const OrderBook& book() const { return book_; }

private:
    struct LiveQuote {
        OrderId id;
        Price price;
        Qty qty;  // remaining
    };

    void on_fair_value_step();
    void on_noise_limit();
    void on_noise_market();
    void on_noise_cancel(OrderId id);
    void on_informed();
    void on_strategy_tick();
    void on_sample();

    void process_trades(const std::vector<Trade>& trades, Owner taker);
    void strategy_fill(Side side, Price price, Qty qty, bool is_maker, Owner counterparty);
    void place_quote(std::optional<LiveQuote>& live, const QuoteSide& want, Side side);
    void pull_quote(std::optional<LiveQuote>& live);
    double reference_price();
    double gap(double rate);  // Exponential(rate) waiting time
    Side random_side();
    Qty random_qty(Qty max);

    SimConfig cfg_;
    Strategy* strategy_;
    std::mt19937_64 rng_;
    EventQueue queue_;
    OrderBook book_;
    SimResult result_;
    Account account_;

    double now_ = 0.0;
    double fair_;
    double ref_;  // last known mid, used when one side of the book is empty
    std::optional<Price> last_trade_;
    OrderId next_id_ = 1;
    std::unordered_map<OrderId, Owner> owner_;  // live orders only
    std::optional<LiveQuote> live_bid_, live_ask_;
    bool ran_ = false;
};

}  // namespace mm
