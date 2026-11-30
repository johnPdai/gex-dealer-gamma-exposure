// Runs the M2 market (noise + informed traders, no market maker yet), prints a
// summary and writes two CSV files for plotting.
//
//   sim [seed] [horizon_seconds] [output_dir]
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "mm/simulator.hpp"

using namespace mm;

static const char* name(Owner o) {
    return o == Owner::Noise ? "noise" : o == Owner::Informed ? "informed" : "strategy";
}

int main(int argc, char** argv) {
    SimConfig cfg;
    if (argc > 1) cfg.seed = std::strtoull(argv[1], nullptr, 10);
    if (argc > 2) cfg.horizon = std::atof(argv[2]);
    const std::string out = argc > 3 ? argv[3] : "build";

    Simulator sim(cfg);
    const SimResult r = sim.run();

    // --- quote quality: how wide is the spread, how far is the mid from the truth
    std::size_t two_sided = 0;
    double spread_sum = 0, err_sum = 0;
    for (const Sample& s : r.samples) {
        if (!s.bid || !s.ask) continue;
        ++two_sided;
        spread_sum += static_cast<double>(*s.ask - *s.bid);
        err_sum += std::fabs(0.5 * static_cast<double>(*s.bid + *s.ask) - s.fair);
    }

    // --- who wins: taker's edge = how much better than fair value they traded
    struct Agg { std::size_t n = 0; Qty qty = 0; double edge = 0; } agg[2];
    for (const TradeRecord& t : r.trades) {
        if (t.taker == Owner::Strategy) continue;
        Agg& a = agg[t.taker == Owner::Informed ? 1 : 0];
        const double sign = t.taker_side == Side::Buy ? 1.0 : -1.0;
        ++a.n;
        a.qty += t.qty;
        a.edge += sign * (t.fair - static_cast<double>(t.price)) * static_cast<double>(t.qty);
    }

    std::printf("seed %llu  horizon %.0f s  events %zu\n",
                static_cast<unsigned long long>(cfg.seed), cfg.horizon, r.events);
    std::printf("noise: %zu limit, %zu market, %zu cancelled   informed: %zu looks, %zu orders\n",
                r.noise_limits, r.noise_markets, r.noise_cancels, r.informed_looks, r.informed_orders);
    std::printf("fair value %.1f -> %.1f   resting orders at end %zu\n",
                cfg.initial_fair ? *cfg.initial_fair : static_cast<double>(cfg.initial_price),
                r.final_fair, sim.book().order_count());
    if (two_sided) {
        std::printf("two-sided book %.1f%% of samples   mean spread %.2f ticks   mean |mid - fair| %.2f ticks\n",
                    100.0 * static_cast<double>(two_sided) / static_cast<double>(r.samples.size()),
                    spread_sum / static_cast<double>(two_sided), err_sum / static_cast<double>(two_sided));
    }
    for (int i = 0; i < 2; ++i) {
        const Agg& a = agg[i];
        std::printf("%-8s takers: %6zu trades, %7lld units, edge vs fair %+.2f ticks/unit\n",
                    i ? "informed" : "noise", a.n, static_cast<long long>(a.qty),
                    a.qty ? a.edge / static_cast<double>(a.qty) : 0.0);
    }

    // --- CSV output
    const std::string sp = out + "/sim_samples.csv", tp = out + "/sim_trades.csv";
    if (std::FILE* f = std::fopen(sp.c_str(), "w")) {
        std::fprintf(f, "time,fair,bid,ask\n");
        for (const Sample& s : r.samples) {
            std::fprintf(f, "%.3f,%.4f,", s.time, s.fair);
            if (s.bid) std::fprintf(f, "%lld", static_cast<long long>(*s.bid));
            std::fprintf(f, ",");
            if (s.ask) std::fprintf(f, "%lld", static_cast<long long>(*s.ask));
            std::fprintf(f, "\n");
        }
        std::fclose(f);
    } else {
        std::printf("could not write %s (does the directory exist?)\n", sp.c_str());
        return 1;
    }
    if (std::FILE* f = std::fopen(tp.c_str(), "w")) {
        std::fprintf(f, "time,price,qty,taker_side,taker,maker,fair\n");
        for (const TradeRecord& t : r.trades)
            std::fprintf(f, "%.3f,%lld,%lld,%s,%s,%s,%.4f\n", t.time, static_cast<long long>(t.price),
                         static_cast<long long>(t.qty), t.taker_side == Side::Buy ? "buy" : "sell",
                         name(t.taker), name(t.maker), t.fair);
        std::fclose(f);
    }
    std::printf("wrote %s and %s\n", sp.c_str(), tp.c_str());
    return 0;
}
