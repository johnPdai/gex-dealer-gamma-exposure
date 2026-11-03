// gex — dealer gamma exposure report for one option chain snapshot.
//
// usage: gex <chain.csv> [--r 0.04] [--q 0.006] [--max-dte 45] [--expiry YYYY-MM-DD]
//            [--top 12] [--profile out.csv] [--strikes out.csv]
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "gex/gex.hpp"

using namespace gex;

namespace {

void usage() {
    std::cerr << "usage: gex <chain.csv> [--r RATE] [--q DIVYIELD] [--max-dte DAYS]\n"
                 "           [--expiry YYYY-MM-DD] [--top N] [--profile out.csv]\n"
                 "           [--strikes out.csv]\n";
}

std::string billions(double x) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%+.3f bn", x / 1e9);
    return buf;
}

std::string millions(double x) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%+9.1f m", x / 1e6);
    return buf;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 1; }
    std::string path = argv[1];
    GexParams p;
    int top = 12;
    std::string profile_path, strikes_path;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { usage(); std::exit(1); }
            return argv[++i];
        };
        if (a == "--r") p.r = std::stod(next());
        else if (a == "--q") p.q = std::stod(next());
        else if (a == "--max-dte") p.max_t_years = std::stod(next()) / 365.0;
        else if (a == "--expiry") p.only_expiration = next();
        else if (a == "--top") top = std::stoi(next());
        else if (a == "--profile") profile_path = next();
        else if (a == "--strikes") strikes_path = next();
        else { usage(); return 1; }
    }

    Chain chain;
    try {
        chain = load_chain_csv(path);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    const GexReport rep = compute_gex(chain, p);
    const double S = rep.spot;

    std::printf("%s  as of %s   spot %.2f\n", chain.underlying.c_str(), chain.asof.c_str(), S);
    std::printf("rows used %d, skipped %d (no OI / bad IV / filtered), malformed %d\n",
                rep.rows_used, rep.rows_skipped, chain.skipped_lines);
    if (!p.only_expiration.empty()) std::printf("expiry filter: %s\n", p.only_expiration.c_str());
    std::printf("\nTotal GEX: %s per 1%% move  ->  %s gamma regime\n", billions(rep.total).c_str(),
                rep.total >= 0 ? "POSITIVE (dealers dampen moves)"
                               : "NEGATIVE (dealers amplify moves)");
    if (rep.zero_gamma) {
        std::printf("Zero-gamma flip: %.2f  (%+.2f%% from spot; spot is %s it)\n", *rep.zero_gamma,
                    100.0 * (*rep.zero_gamma / S - 1.0), S >= *rep.zero_gamma ? "above" : "below");
    } else {
        std::printf("Zero-gamma flip: none within +/-15%% of spot\n");
    }
    if (rep.call_wall) std::printf("Call wall: %.1f (%+.2f%%)\n", *rep.call_wall, 100.0 * (*rep.call_wall / S - 1.0));
    if (rep.put_wall) std::printf("Put wall:  %.1f (%+.2f%%)\n", *rep.put_wall, 100.0 * (*rep.put_wall / S - 1.0));

    // Strikes nearest to spot.
    std::vector<StrikeGex> near = rep.by_strike;
    std::sort(near.begin(), near.end(), [S](const StrikeGex& a, const StrikeGex& b) {
        return std::fabs(a.strike - S) < std::fabs(b.strike - S);
    });
    if (static_cast<int>(near.size()) > 2 * top) near.resize(2 * top);
    std::sort(near.begin(), near.end(),
              [](const StrikeGex& a, const StrikeGex& b) { return a.strike > b.strike; });
    std::printf("\n%8s %12s %12s %12s %9s %9s\n", "strike", "call GEX", "put GEX", "net", "call OI", "put OI");
    for (const auto& s : near) {
        std::printf("%8.1f %12s %12s %12s %9.0f %9.0f%s\n", s.strike, millions(s.call_gex).c_str(),
                    millions(s.put_gex).c_str(), millions(s.net()).c_str(), s.call_oi, s.put_oi,
                    (s.strike <= S && S < s.strike + 1.0) ? "   <- spot" : "");
    }

    if (!profile_path.empty()) {
        std::ofstream out(profile_path);
        out << "spot,total_gex\n";
        for (const auto& [x, g] : gex_profile(chain, p, 0.90, 1.10, 201)) out << x << "," << g << "\n";
        std::printf("\nwrote GEX profile to %s\n", profile_path.c_str());
    }
    if (!strikes_path.empty()) {
        std::ofstream out(strikes_path);
        out << "strike,call_gex,put_gex,net_gex,call_oi,put_oi\n";
        for (const auto& s : rep.by_strike)
            out << s.strike << "," << s.call_gex << "," << s.put_gex << "," << s.net() << ","
                << s.call_oi << "," << s.put_oi << "\n";
        std::printf("wrote per-strike GEX to %s\n", strikes_path.c_str());
    }
    return 0;
}
