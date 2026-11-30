#include "mm/simulator.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mm {

Simulator::Simulator(const SimConfig& cfg, Strategy* strategy)
    : cfg_(cfg),
      strategy_(strategy),
      rng_(cfg.seed),
      fair_(cfg.initial_fair ? *cfg.initial_fair : static_cast<double>(cfg.initial_price)),
      ref_(static_cast<double>(cfg.initial_price)) {
    if (cfg.horizon <= 0 || cfg.fv_dt <= 0 || cfg.sample_interval <= 0 || cfg.strategy_interval <= 0)
        throw std::invalid_argument("horizon and intervals must be positive");
    if (cfg.noise_max_qty <= 0 || cfg.informed_max_qty <= 0)
        throw std::invalid_argument("max quantities must be positive");
    if (cfg.noise_offset_mean < 0) throw std::invalid_argument("noise_offset_mean must be >= 0");
}

double Simulator::gap(double rate) { return std::exponential_distribution<double>(rate)(rng_); }

Side Simulator::random_side() { return (rng_() & 1) ? Side::Buy : Side::Sell; }

Qty Simulator::random_qty(Qty max) { return std::uniform_int_distribution<Qty>(1, max)(rng_); }

SimResult Simulator::run() {
    if (ran_) throw std::logic_error("Simulator::run() may only be called once");
    ran_ = true;

    // Seed the queue with the first event of every stream. Each handler then
    // re-schedules its own next occurrence.
    queue_.push(cfg_.fv_dt, EventType::FairValueStep);
    queue_.push(cfg_.sample_interval, EventType::Sample);
    if (cfg_.noise_limit_rate > 0) queue_.push(gap(cfg_.noise_limit_rate), EventType::NoiseLimit);
    if (cfg_.noise_market_rate > 0) queue_.push(gap(cfg_.noise_market_rate), EventType::NoiseMarket);
    if (cfg_.informed_rate > 0) queue_.push(gap(cfg_.informed_rate), EventType::InformedArrival);
    if (strategy_) queue_.push(cfg_.strategy_start, EventType::StrategyTick);

    while (!queue_.empty()) {
        const Event e = queue_.pop();
        if (e.time > cfg_.horizon) break;  // earliest event is past the end -> all are
        now_ = e.time;
        ++result_.events;
        switch (e.type) {
            case EventType::FairValueStep:   on_fair_value_step(); break;
            case EventType::NoiseLimit:      on_noise_limit(); break;
            case EventType::NoiseMarket:     on_noise_market(); break;
            case EventType::NoiseCancel:     on_noise_cancel(e.order_id); break;
            case EventType::InformedArrival: on_informed(); break;
            case EventType::StrategyTick:    on_strategy_tick(); break;
            case EventType::Sample:          on_sample(); break;
        }
    }
    result_.account = account_;
    result_.final_fair = fair_;
    return std::move(result_);
}

// ---------------------------------------------------------------- fair value

void Simulator::on_fair_value_step() {
    std::normal_distribution<double> z(0.0, 1.0);
    fair_ += cfg_.sigma * std::sqrt(cfg_.fv_dt) * z(rng_);
    if (cfg_.jump_rate > 0) {
        const double p_jump = 1.0 - std::exp(-cfg_.jump_rate * cfg_.fv_dt);
        if (std::uniform_real_distribution<double>(0.0, 1.0)(rng_) < p_jump)
            fair_ += cfg_.jump_sigma * z(rng_);
    }
    queue_.push(now_ + cfg_.fv_dt, EventType::FairValueStep);
}

// ------------------------------------------------------------- noise traders

// Noise traders centre their orders on the visible mid, not on the fair value
// (they do not know it). If one side is empty we fall back to the last mid,
// nudged so that it stays on the correct side of whatever quote is left.
double Simulator::reference_price() {
    const auto b = book_.best_bid(), a = book_.best_ask();
    if (b && a) ref_ = 0.5 * static_cast<double>(*b + *a);
    else if (b) ref_ = std::max(ref_, static_cast<double>(*b) + 0.5);
    else if (a) ref_ = std::min(ref_, static_cast<double>(*a) - 0.5);
    return ref_;
}

void Simulator::on_noise_limit() {
    const double ref = reference_price();
    const Side side = random_side();
    // Distance from the mid: 0, 1, 2, ... ticks with mean noise_offset_mean.
    const double p = 1.0 / (1.0 + cfg_.noise_offset_mean);
    const Price d = std::geometric_distribution<int>(p)(rng_);
    // Closest non-crossing price is the first tick strictly on our side of the mid.
    const Price price = side == Side::Buy ? static_cast<Price>(std::ceil(ref)) - 1 - d
                                          : static_cast<Price>(std::floor(ref)) + 1 + d;
    const OrderId id = next_id_++;
    owner_[id] = Owner::Noise;
    ++result_.noise_limits;
    process_trades(book_.add_limit(id, side, price, random_qty(cfg_.noise_max_qty)), Owner::Noise);
    if (book_.find(id)) {
        if (cfg_.noise_cancel_rate > 0)
            queue_.push(now_ + gap(cfg_.noise_cancel_rate), EventType::NoiseCancel, id);
    } else {
        owner_.erase(id);  // fully filled on arrival
    }
    queue_.push(now_ + gap(cfg_.noise_limit_rate), EventType::NoiseLimit);
}

void Simulator::on_noise_market() {
    const OrderId id = next_id_++;
    ++result_.noise_markets;
    // Draw side, then size, in separate statements: the order in which function
    // arguments are evaluated is unspecified, and a run must not depend on it.
    const Side side = random_side();
    const Qty qty = random_qty(cfg_.noise_max_qty);
    process_trades(book_.add_market(id, side, qty), Owner::Noise);
    queue_.push(now_ + gap(cfg_.noise_market_rate), EventType::NoiseMarket);
}

void Simulator::on_noise_cancel(OrderId id) {
    if (book_.cancel(id)) {  // false if it was already filled
        owner_.erase(id);
        ++result_.noise_cancels;
    }
}

// ----------------------------------------------------------- informed traders

void Simulator::on_informed() {
    ++result_.informed_looks;
    const auto b = book_.best_bid(), a = book_.best_ask();
    std::optional<Side> side;
    Price limit = 0;
    if (a && static_cast<double>(*a) <= fair_ - cfg_.informed_edge) {
        side = Side::Buy;  // asks are too cheap: buy everything up to V - edge
        limit = static_cast<Price>(std::floor(fair_ - cfg_.informed_edge));
    } else if (b && static_cast<double>(*b) >= fair_ + cfg_.informed_edge) {
        side = Side::Sell;  // bids are too rich: sell everything down to V + edge
        limit = static_cast<Price>(std::ceil(fair_ + cfg_.informed_edge));
    }
    if (side) {
        const OrderId id = next_id_++;
        owner_[id] = Owner::Informed;
        ++result_.informed_orders;
        process_trades(book_.add_limit(id, *side, limit, random_qty(cfg_.informed_max_qty)),
                       Owner::Informed);
        book_.cancel(id);  // immediate-or-cancel: never leave a resting order
        owner_.erase(id);
    }
    queue_.push(now_ + gap(cfg_.informed_rate), EventType::InformedArrival);
}

// ------------------------------------------------------------------ strategy

void Simulator::pull_quote(std::optional<LiveQuote>& live) {
    if (!live) return;
    book_.cancel(live->id);
    owner_.erase(live->id);
    live.reset();
}

void Simulator::place_quote(std::optional<LiveQuote>& live, const QuoteSide& want, Side side) {
    const OrderId id = next_id_++;
    owner_[id] = Owner::Strategy;
    // If the quote crosses the spread it trades immediately as a taker.
    process_trades(book_.add_limit(id, side, want.price, want.qty), Owner::Strategy);
    if (const Order* o = book_.find(id)) live = LiveQuote{id, want.price, o->qty};
    else owner_.erase(id);
}

void Simulator::on_strategy_tick() {
    ++result_.strategy_ticks;
    MarketView view;
    view.time = now_;
    view.best_bid = book_.best_bid();
    view.best_ask = book_.best_ask();
    view.last_trade = last_trade_;
    view.book = &book_;
    const Quotes q = strategy_->on_tick(view, account_);

    const bool bad_size = (q.bid && q.bid->qty <= 0) || (q.ask && q.ask->qty <= 0);
    const bool self_cross = q.bid && q.ask && q.bid->price >= q.ask->price;
    if (bad_size || self_cross) {
        ++result_.rejected_quotes;  // keep whatever is resting, change nothing
    } else {
        auto unchanged = [](const std::optional<LiveQuote>& live, const std::optional<QuoteSide>& want) {
            return live && want && live->price == want->price && live->qty == want->qty;
        };
        const bool keep_bid = unchanged(live_bid_, q.bid), keep_ask = unchanged(live_ask_, q.ask);
        // Cancel both stale sides before posting, so a new bid can never hit our own old ask.
        if (!keep_bid) pull_quote(live_bid_);
        if (!keep_ask) pull_quote(live_ask_);
        if (!keep_bid && q.bid) place_quote(live_bid_, *q.bid, Side::Buy);
        if (!keep_ask && q.ask) place_quote(live_ask_, *q.ask, Side::Sell);
    }
    queue_.push(now_ + cfg_.strategy_interval, EventType::StrategyTick);
}

void Simulator::strategy_fill(Side side, Price price, Qty qty, bool is_maker, Owner counterparty) {
    const double notional = static_cast<double>(price) * static_cast<double>(qty);
    if (side == Side::Buy) {
        account_.inventory += qty;
        account_.cash -= notional;
        account_.bought += qty;
    } else {
        account_.inventory -= qty;
        account_.cash += notional;
        account_.sold += qty;
    }
    ++account_.fills;
    const Fill fill{now_, side, price, qty, is_maker};
    result_.fills.push_back({fill, counterparty, fair_});
    if (strategy_) strategy_->on_fill(fill, account_);
}

// -------------------------------------------------------------- bookkeeping

void Simulator::process_trades(const std::vector<Trade>& trades, Owner taker) {
    for (const Trade& t : trades) {
        const auto found = owner_.find(t.maker_id);
        if (found == owner_.end()) throw std::logic_error("trade against an order with no owner");
        const Owner maker = found->second;
        const Side maker_side = t.taker_side == Side::Buy ? Side::Sell : Side::Buy;
        result_.trades.push_back({now_, t.price, t.qty, t.taker_side, taker, maker, fair_});
        last_trade_ = t.price;

        if (maker == Owner::Strategy) {
            auto& live = maker_side == Side::Buy ? live_bid_ : live_ask_;
            if (t.maker_remaining == 0) live.reset();
            else if (live) live->qty = t.maker_remaining;
            strategy_fill(maker_side, t.price, t.qty, true, taker);
        }
        if (taker == Owner::Strategy) strategy_fill(t.taker_side, t.price, t.qty, false, maker);
        if (t.maker_remaining == 0) owner_.erase(t.maker_id);
    }
}

void Simulator::on_sample() {
    result_.samples.push_back(
        {now_, fair_, book_.best_bid(), book_.best_ask(), account_.inventory, account_.equity(fair_)});
    queue_.push(now_ + cfg_.sample_interval, EventType::Sample);
}

}  // namespace mm
