// Dealer gamma exposure (GEX) from an option chain snapshot.
//
// Convention ("naive GEX"): customers are assumed to sell calls and buy puts,
// so dealers are LONG call gamma and SHORT put gamma.
//
//   GEX_i = sign_i * Gamma_i * OI_i * 100 * S^2 * 0.01      sign = +1 call, -1 put
//
// GEX_i is the dollar value of the underlying dealers must trade to stay
// delta-hedged for a 1% move in S. Positive total GEX: dealers sell rallies and
// buy dips (dampening). Negative total GEX: dealers chase moves (amplifying).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "gex/chain.hpp"

namespace gex {

struct GexParams {
    double r = 0.04;                   // risk-free rate
    double q = 0.0;                    // dividend yield
    double max_t_years = 1e9;          // keep only expiries with t <= this
    std::string only_expiration;       // if set, keep only this YYYY-MM-DD
    double contract_multiplier = 100.0;
};

struct StrikeGex {
    double strike = 0.0;
    double call_gex = 0.0;  // >= 0
    double put_gex = 0.0;   // <= 0
    double call_oi = 0.0;
    double put_oi = 0.0;
    double net() const { return call_gex + put_gex; }
};

struct GexReport {
    double spot = 0.0;
    double total = 0.0;                  // $ per 1% move
    std::vector<StrikeGex> by_strike;    // sorted by strike
    std::optional<double> call_wall;     // strike with the largest call GEX
    std::optional<double> put_wall;      // strike with the most negative put GEX
    std::optional<double> zero_gamma;    // spot level where total GEX crosses 0
    int rows_used = 0;
    int rows_skipped = 0;                // no OI / bad IV / filtered out
};

bool row_included(const OptionRow& row, const GexParams& p);

// Signed GEX of one contract line evaluated at a (possibly hypothetical) spot.
double row_gex(const OptionRow& row, double spot, const GexParams& p);

// Total GEX if the underlying were at `spot` (IV held fixed per contract: sticky strike).
double total_gex_at(const Chain& chain, double spot, const GexParams& p);

// Scan spot in [lo_frac*S, hi_frac*S]; return the sign change closest to the
// current spot, refined by bisection. nullopt if GEX never changes sign there.
std::optional<double> find_zero_gamma(const Chain& chain, const GexParams& p,
                                      double lo_frac = 0.85, double hi_frac = 1.15,
                                      int grid = 300);

GexReport compute_gex(const Chain& chain, const GexParams& p);

// (spot, total GEX) pairs for plotting the GEX profile.
std::vector<std::pair<double, double>> gex_profile(const Chain& chain, const GexParams& p,
                                                   double lo_frac, double hi_frac, int points);

}  // namespace gex
