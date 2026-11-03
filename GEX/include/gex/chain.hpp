// Option chain snapshot loaded from the normalized CSV written by
// scripts/fetch_cboe_chain.py (or scripts/make_sample_chain.py).
//
// File format:
//   # underlying=QQQ
//   # asof=2026-10-23 10:00:00 ET
//   # spot=705.12
//   # session_date=2026-10-23          (optional; any other "# key=value" is kept in meta)
//   expiration,t_years,strike,type,open_interest,iv,volume
//   2026-10-23,0.000685,700,C,15234,0.2154,8812
#pragma once

#include <map>
#include <string>
#include <vector>

#include "gex/black_scholes.hpp"

namespace gex {

struct OptionRow {
    std::string expiration;  // YYYY-MM-DD
    double t_years = 0.0;    // time to expiry at snapshot time
    double strike = 0.0;
    OptionType type = OptionType::Call;
    double open_interest = 0.0;
    double iv = 0.0;
    double volume = 0.0;
};

struct Chain {
    std::string underlying;
    std::string asof;
    double spot = 0.0;
    std::vector<OptionRow> rows;
    int skipped_lines = 0;  // malformed rows ignored by the loader
    std::map<std::string, std::string> meta;  // every "# key=value" header line

    std::string meta_or(const std::string& key, const std::string& fallback) const {
        auto it = meta.find(key);
        return it == meta.end() ? fallback : it->second;
    }
};

// Throws std::runtime_error if the file cannot be opened or has no spot.
Chain load_chain_csv(const std::string& path);

}  // namespace gex
