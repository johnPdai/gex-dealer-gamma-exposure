// Throughput / latency benchmark for the v0 order book.
// Random flow around a mid price: 60% limit, 10% market, 30% cancel.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <random>
#include <vector>

#include "mm/order_book.hpp"

using namespace mm;
using Clock = std::chrono::steady_clock;

int main(int argc, char** argv) {
    const int n = argc > 1 ? std::atoi(argv[1]) : 1'000'000;
    std::mt19937_64 rng(1);
    std::normal_distribution<double> offset(0.0, 8.0);
    std::uniform_int_distribution<int> qty(1, 50), kind(0, 9);

    OrderBook book;
    std::vector<OrderId> live;
    live.reserve(n);
    std::vector<double> ns;
    ns.reserve(n);
    OrderId next = 1;
    std::size_t trades = 0;
    const Price mid = 10000;

    for (int i = 0; i < n; ++i) {
        const int k = kind(rng);
        const Side s = (rng() & 1) ? Side::Buy : Side::Sell;
        const auto t0 = Clock::now();
        if (k < 6) {
            const Price p = mid + static_cast<Price>(offset(rng)) * (s == Side::Buy ? -1 : 1);
            trades += book.add_limit(next, s, p, qty(rng)).size();
            live.push_back(next++);
        } else if (k < 7) {
            trades += book.add_market(next++, s, qty(rng)).size();
        } else if (!live.empty()) {
            const std::size_t j = rng() % live.size();
            book.cancel(live[j]);
            live[j] = live.back();
            live.pop_back();
        }
        ns.push_back(std::chrono::duration<double, std::nano>(Clock::now() - t0).count());
    }
    std::sort(ns.begin(), ns.end());
    double sum = 0;
    for (double x : ns) sum += x;
    auto pct = [&](double p) { return ns[static_cast<std::size_t>(p * (ns.size() - 1))]; };
    std::printf("ops %d  trades %zu  resting %zu\n", n, trades, book.order_count());
    std::printf("mean %.0f ns  p50 %.0f  p90 %.0f  p99 %.0f  p99.9 %.0f  max %.0f\n", sum / n,
                pct(0.5), pct(0.9), pct(0.99), pct(0.999), ns.back());
    std::printf("throughput ~%.2f M ops/s\n", 1e3 * n / sum);
    return 0;
}
