#include "gex/gex.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace gex {

bool row_included(const OptionRow& row, const GexParams& p) {
    if (row.open_interest <= 0.0) return false;
    if (!(row.iv > 0.0 && row.iv < 10.0)) return false;
    if (row.t_years <= 0.0 || row.t_years > p.max_t_years) return false;
    if (!p.only_expiration.empty() && row.expiration != p.only_expiration) return false;
    return true;
}

double row_gex(const OptionRow& row, double spot, const GexParams& p) {
    const BSInputs in{spot, row.strike, row.t_years, p.r, p.q, row.iv};
    const double gamma = bs_gamma(in);
    const double sign = row.type == OptionType::Call ? 1.0 : -1.0;
    return sign * gamma * row.open_interest * p.contract_multiplier * spot * spot * 0.01;
}

double total_gex_at(const Chain& chain, double spot, const GexParams& p) {
    double total = 0.0;
    for (const auto& row : chain.rows) {
        if (row_included(row, p)) total += row_gex(row, spot, p);
    }
    return total;
}

std::optional<double> find_zero_gamma(const Chain& chain, const GexParams& p, double lo_frac,
                                      double hi_frac, int grid) {
    const double S0 = chain.spot;
    const double lo = lo_frac * S0, hi = hi_frac * S0;
    const double step = (hi - lo) / grid;

    std::optional<double> best;
    double prev_x = lo, prev_g = total_gex_at(chain, lo, p);
    for (int i = 1; i <= grid; ++i) {
        const double x = lo + i * step;
        const double g = total_gex_at(chain, x, p);
        if ((prev_g < 0.0) != (g < 0.0)) {
            // Bisection on [prev_x, x].
            double a = prev_x, b = x, ga = prev_g;
            for (int k = 0; k < 60; ++k) {
                const double m = 0.5 * (a + b);
                const double gm = total_gex_at(chain, m, p);
                if ((ga < 0.0) == (gm < 0.0)) { a = m; ga = gm; } else { b = m; }
            }
            const double root = 0.5 * (a + b);
            if (!best || std::fabs(root - S0) < std::fabs(*best - S0)) best = root;
        }
        prev_x = x;
        prev_g = g;
    }
    return best;
}

GexReport compute_gex(const Chain& chain, const GexParams& p) {
    GexReport rep;
    rep.spot = chain.spot;
    std::map<double, StrikeGex> by;
    for (const auto& row : chain.rows) {
        if (!row_included(row, p)) { ++rep.rows_skipped; continue; }
        ++rep.rows_used;
        const double g = row_gex(row, chain.spot, p);
        auto& s = by[row.strike];
        s.strike = row.strike;
        if (row.type == OptionType::Call) { s.call_gex += g; s.call_oi += row.open_interest; }
        else { s.put_gex += g; s.put_oi += row.open_interest; }
        rep.total += g;
    }
    double best_call = 0.0, best_put = 0.0;
    for (const auto& [k, s] : by) {
        rep.by_strike.push_back(s);
        if (s.call_gex > best_call) { best_call = s.call_gex; rep.call_wall = k; }
        if (s.put_gex < best_put) { best_put = s.put_gex; rep.put_wall = k; }
    }
    rep.zero_gamma = find_zero_gamma(chain, p);
    return rep;
}

std::vector<std::pair<double, double>> gex_profile(const Chain& chain, const GexParams& p,
                                                   double lo_frac, double hi_frac, int points) {
    std::vector<std::pair<double, double>> out;
    out.reserve(points);
    const double lo = lo_frac * chain.spot, hi = hi_frac * chain.spot;
    for (int i = 0; i < points; ++i) {
        const double x = lo + (hi - lo) * i / std::max(points - 1, 1);
        out.emplace_back(x, total_gex_at(chain, x, p));
    }
    return out;
}

}  // namespace gex
