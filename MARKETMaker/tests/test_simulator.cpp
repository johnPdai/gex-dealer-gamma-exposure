#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "mm/simulator.hpp"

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

// Quotes a fixed distance either side of the mid. Only here to exercise the
// strategy plumbing; the real fixed-spread study is M3.
class FixedSpread : public Strategy {
public:
    explicit FixedSpread(Price half, Qty size) : half_(half), size_(size) {}
    Quotes on_tick(const MarketView& m, const Account&) override {
        ++ticks;
        Quotes q;
        if (const auto mid = m.mid()) {
            q.bid = QuoteSide{static_cast<Price>(std::floor(*mid)) - half_, size_};
            q.ask = QuoteSide{static_cast<Price>(std::ceil(*mid)) + half_, size_};
        }
        return q;
    }
    void on_fill(const Fill& f, const Account& a) override {
        ++fills;
        net += f.side == Side::Buy ? f.qty : -f.qty;
        last_inventory = a.inventory;
    }
    int ticks = 0, fills = 0;
    Qty net = 0, last_inventory = 0;

private:
    Price half_;
    Qty size_;
};

class CrossedQuotes : public Strategy {
public:
    Quotes on_tick(const MarketView&, const Account&) override {
        return {QuoteSide{10010, 1}, QuoteSide{10000, 1}};  // bid above ask
    }
};

static void test_event_queue_order() {
    EventQueue q;
    q.push(2.0, EventType::Sample);
    q.push(1.0, EventType::NoiseLimit);
    q.push(1.0, EventType::NoiseMarket);  // same time: scheduled later -> comes out later
    q.push(0.5, EventType::NoiseCancel, 77);
    CHECK(q.size() == 4);
    const Event a = q.pop(), b = q.pop(), c = q.pop(), d = q.pop();
    CHECK(a.type == EventType::NoiseCancel && a.order_id == 77 && a.time == 0.5);
    CHECK(b.type == EventType::NoiseLimit && c.type == EventType::NoiseMarket);
    CHECK(d.type == EventType::Sample && q.empty());
}

static void test_deterministic() {
    SimConfig cfg;
    cfg.horizon = 600;
    const SimResult a = Simulator(cfg).run(), b = Simulator(cfg).run();
    CHECK(a.trades.size() == b.trades.size() && a.events == b.events);
    CHECK(a.final_fair == b.final_fair);
    bool same = a.trades.size() == b.trades.size();
    for (std::size_t i = 0; same && i < a.trades.size(); ++i)
        same = a.trades[i].time == b.trades[i].time && a.trades[i].price == b.trades[i].price &&
               a.trades[i].qty == b.trades[i].qty;
    CHECK(same);
    cfg.seed = 43;
    const SimResult c = Simulator(cfg).run();
    CHECK(c.final_fair != a.final_fair);
}

static void test_market_is_sane() {
    SimConfig cfg;
    cfg.horizon = 1800;
    const SimResult r = Simulator(cfg).run();
    CHECK(r.samples.size() == 1800);
    CHECK(!r.trades.empty());
    std::size_t two_sided = 0;
    for (const Sample& s : r.samples) {
        if (s.bid && s.ask) {
            ++two_sided;
            CHECK(*s.bid < *s.ask);  // never crossed
        }
        CHECK(s.inventory == 0 && s.equity == 0.0);  // no strategy attached
    }
    CHECK(two_sided > r.samples.size() * 9 / 10);
    double last = 0;
    for (const TradeRecord& t : r.trades) {
        CHECK(t.time >= last && t.time <= cfg.horizon && t.qty > 0);
        CHECK(t.maker == Owner::Noise);  // informed traders never rest orders
        last = t.time;
    }
    CHECK(r.fills.empty() && r.account.fills == 0);
}

static void test_poisson_rate() {
    SimConfig cfg;
    cfg.horizon = 3600;
    const SimResult r = Simulator(cfg).run();
    // N ~ Poisson(rate * T): mean 900, sd 30 for markets; mean 7200, sd ~85 for limits.
    CHECK(std::fabs(static_cast<double>(r.noise_markets) - 900.0) < 5 * 30.0);
    CHECK(std::fabs(static_cast<double>(r.noise_limits) - 7200.0) < 5 * 85.0);
}

static void test_fair_value_moments() {
    // No traders at all: only the fair-value process runs.
    // Var[V(T)] = sigma^2 T + (number of jumps) * jump_sigma^2.
    SimConfig cfg;
    cfg.horizon = 600;
    cfg.noise_limit_rate = cfg.noise_market_rate = cfg.informed_rate = 0;
    cfg.sigma = 0.5;
    cfg.jump_rate = 0.01;
    cfg.jump_sigma = 10;
    const int n = 2000;
    double sum = 0, sum2 = 0;
    for (int i = 0; i < n; ++i) {
        cfg.seed = 1000 + static_cast<std::uint64_t>(i);
        const SimResult r = Simulator(cfg).run();
        const double d = r.final_fair - 10000.0;
        sum += d;
        sum2 += d * d;
        if (i == 0) CHECK(r.trades.empty());
    }
    const double mean = sum / n, var = sum2 / n - mean * mean;
    const double expected = 0.25 * 600 + 600 * (1.0 - std::exp(-0.01)) * 100.0;  // ~747
    CHECK(std::fabs(mean) < 4 * std::sqrt(expected / n));
    CHECK(std::fabs(var / expected - 1.0) < 0.15);

    cfg.sigma = 0;
    cfg.jump_rate = 0;
    cfg.seed = 5;
    CHECK(Simulator(cfg).run().final_fair == 10000.0);  // no noise -> constant
}

// Fair value sits 50 ticks above where the book starts and never moves.
// Informed traders should drag the mid up to it; without them it stays lost.
static double mean_abs_error(double informed_rate) {
    SimConfig cfg;
    cfg.horizon = 1800;
    cfg.sigma = 0;
    cfg.jump_rate = 0;
    cfg.initial_fair = 10050.0;
    cfg.informed_rate = informed_rate;
    const SimResult r = Simulator(cfg).run();
    double err = 0;
    int n = 0;
    for (const Sample& s : r.samples) {
        if (s.time < 900 || !s.bid || !s.ask) continue;  // second half only
        err += std::fabs(0.5 * static_cast<double>(*s.bid + *s.ask) - s.fair);
        ++n;
    }
    return n ? err / n : 1e9;
}

static void test_price_discovery() {
    const double with = mean_abs_error(0.5), without = mean_abs_error(0.0);
    CHECK(with < 5.0);
    CHECK(without > 3 * with);
}

static void test_strategy_accounting() {
    SimConfig cfg;
    cfg.horizon = 1800;
    FixedSpread strat(1, 5);
    Simulator sim(cfg, &strat);
    const SimResult r = sim.run();

    CHECK(strat.ticks == static_cast<int>(r.strategy_ticks) && strat.ticks == 1741);  // t = 60..1800
    CHECK(r.rejected_quotes == 0);
    CHECK(!r.fills.empty());
    CHECK(strat.fills == static_cast<int>(r.fills.size()) && r.account.fills == r.fills.size());

    // Rebuild the account from the fill log and from the public trade tape.
    Qty inv = 0, bought = 0, sold = 0;
    double cash = 0;
    for (const FillRecord& fr : r.fills) {
        const Fill& f = fr.fill;
        CHECK(f.time >= cfg.strategy_start && f.qty > 0);
        CHECK(fr.counterparty != Owner::Strategy);  // never trades with itself
        const double notional = static_cast<double>(f.price) * static_cast<double>(f.qty);
        if (f.side == Side::Buy) { inv += f.qty; bought += f.qty; cash -= notional; }
        else { inv -= f.qty; sold += f.qty; cash += notional; }
    }
    CHECK(inv == r.account.inventory && inv == strat.net && inv == strat.last_inventory);
    CHECK(bought == r.account.bought && sold == r.account.sold && bought - sold == inv);
    CHECK(cash == r.account.cash);

    Qty tape = 0;
    for (const TradeRecord& t : r.trades) {
        const Qty signed_qty = t.taker_side == Side::Buy ? t.qty : -t.qty;
        if (t.taker == Owner::Strategy) tape += signed_qty;
        if (t.maker == Owner::Strategy) tape -= signed_qty;
    }
    CHECK(tape == inv);

    // Equity in the last sample = cash + inventory * fair, and the strategy has at
    // most one live order per side.
    const Sample& s = r.samples.back();
    CHECK(s.inventory == r.account.inventory);
    CHECK(std::fabs(s.equity - r.account.equity(s.fair)) < 1e-6);
    for (const Sample& x : r.samples)
        if (x.bid && x.ask) CHECK(*x.bid < *x.ask);
}

static void test_rejects_crossed_quotes() {
    SimConfig cfg;
    cfg.horizon = 120;
    CrossedQuotes strat;
    const SimResult r = Simulator(cfg, &strat).run();
    CHECK(r.strategy_ticks == 61 && r.rejected_quotes == 61);
    CHECK(r.fills.empty() && r.account.inventory == 0);
}

static void test_bad_config() {
    SimConfig cfg;
    cfg.horizon = 0;
    bool threw = false;
    try { Simulator s(cfg); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    cfg = SimConfig{};
    cfg.horizon = 10;
    Simulator once(cfg);
    once.run();
    threw = false;
    try { once.run(); } catch (const std::logic_error&) { threw = true; }
    CHECK(threw);
}

int main() {
    test_event_queue_order();
    test_deterministic();
    test_market_is_sane();
    test_poisson_rate();
    test_fair_value_moments();
    test_price_discovery();
    test_strategy_accounting();
    test_rejects_crossed_quotes();
    test_bad_config();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
