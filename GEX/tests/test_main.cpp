// Minimal self-contained test runner (no external dependencies).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>

#include "gex/black_scholes.hpp"
#include "gex/chain.hpp"
#include "gex/gex.hpp"

using namespace gex;

static int g_failed = 0, g_checks = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(cond)) {                                                         \
            ++g_failed;                                                        \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                      \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                  \
    do {                                                                       \
        ++g_checks;                                                            \
        const double _a = (a), _b = (b);                                       \
        if (!(std::fabs(_a - _b) <= (tol))) {                                  \
            ++g_failed;                                                        \
            std::printf("FAIL %s:%d  %s = %.10g, expected %.10g (tol %g)\n",   \
                        __FILE__, __LINE__, #a, _a, _b, (double)(tol));        \
        }                                                                      \
    } while (0)

static void test_normal() {
    CHECK_NEAR(norm_cdf(0.0), 0.5, 1e-15);
    CHECK_NEAR(norm_cdf(1.96), 0.9750021048517795, 1e-12);
    CHECK_NEAR(norm_cdf(-1.0) + norm_cdf(1.0), 1.0, 1e-15);
    CHECK_NEAR(norm_pdf(0.0), 0.3989422804014327, 1e-15);
}

static void test_known_prices() {
    // Hull textbook-style benchmark: S=K=100, T=1, r=5%, sigma=20%.
    const BSInputs in{100, 100, 1.0, 0.05, 0.0, 0.20};
    CHECK_NEAR(bs_price(OptionType::Call, in), 10.450583572185565, 1e-9);
    CHECK_NEAR(bs_price(OptionType::Put, in), 5.573526022256971, 1e-9);
}

static void test_put_call_parity() {
    const BSInputs in{705, 710, 7.0 / 365, 0.04, 0.006, 0.23};
    const double c = bs_price(OptionType::Call, in), p = bs_price(OptionType::Put, in);
    const double rhs = in.S * std::exp(-in.q * in.T) - in.K * std::exp(-in.r * in.T);
    CHECK_NEAR(c - p, rhs, 1e-9);
}

static void test_greeks_vs_finite_difference() {
    for (double T : {6.0 / (24 * 365), 1.0 / 365, 30.0 / 365, 1.0}) {
        for (auto type : {OptionType::Call, OptionType::Put}) {
            BSInputs in{705, 708, T, 0.04, 0.006, 0.25};
            const double h = 0.01;
            BSInputs up = in, dn = in;
            up.S += h; dn.S -= h;
            const double fd_delta = (bs_price(type, up) - bs_price(type, dn)) / (2 * h);
            const double fd_gamma = (bs_delta(type, up) - bs_delta(type, dn)) / (2 * h);
            CHECK_NEAR(bs_delta(type, in), fd_delta, 1e-6);
            CHECK_NEAR(bs_gamma(in), fd_gamma, 1e-4 * std::max(1.0, bs_gamma(in)));

            BSInputs vu = in, vd = in;
            vu.sigma += 1e-5; vd.sigma -= 1e-5;
            const double fd_vega = (bs_price(type, vu) - bs_price(type, vd)) / 2e-5;
            CHECK_NEAR(bs_vega(in), fd_vega, 1e-4);

            const double dt = std::min(1e-6, T / 10);
            BSInputs tu = in, td = in;
            tu.T += dt; td.T -= dt;
            const double fd_theta = -(bs_price(type, tu) - bs_price(type, td)) / (2 * dt);
            CHECK_NEAR(bs_theta(type, in), fd_theta, 1e-3 * std::max(1.0, std::fabs(fd_theta)));
        }
    }
}

static void test_implied_vol_roundtrip() {
    int n = 0;
    for (double T : {10.0 / (60 * 24 * 365), 3.0 / (24 * 365), 1.0 / 365, 30.0 / 365, 1.0}) {
        for (double K : {650.0, 700.0, 705.0, 710.0, 760.0}) {
            for (double sigma : {0.08, 0.2, 0.45, 1.2}) {
                for (auto type : {OptionType::Call, OptionType::Put}) {
                    const BSInputs in{705, K, T, 0.04, 0.0, sigma};
                    const double px = bs_price(type, in);
                    // Discounted no-arbitrage lower bound (q = 0).
                    const double df = std::exp(-0.04 * T);
                    const double lower = type == OptionType::Call ? std::max(705 - K * df, 0.0)
                                                                   : std::max(K * df - 705, 0.0);
                    if (px - lower < 1e-6) continue;  // no time value left: IV not identifiable
                    const double iv = implied_vol(type, px, 705, K, T, 0.04, 0.0);
                    CHECK_NEAR(bs_price(type, {705, K, T, 0.04, 0.0, iv}), px, 1e-7);
                    ++n;
                }
            }
        }
    }
    CHECK(n > 100);
    CHECK(std::isnan(implied_vol(OptionType::Call, 0.0, 705, 700, 0.1, 0.04, 0.0)));
    CHECK(std::isnan(implied_vol(OptionType::Call, 800.0, 705, 700, 0.1, 0.04, 0.0)));
}

static Chain toy_chain() {
    // Call OI concentrated above spot, put OI below: classic dealer setup.
    Chain c;
    c.underlying = "TOY";
    c.spot = 100.0;
    const double T = 7.0 / 365;
    c.rows.push_back({"2026-11-01", T, 110.0, OptionType::Call, 10000, 0.25, 0});
    c.rows.push_back({"2026-11-01", T, 90.0, OptionType::Put, 10000, 0.25, 0});
    return c;
}

static void test_gex_sign_and_magnitude() {
    GexParams p;
    p.r = 0.0;
    Chain c;
    c.spot = 100;
    c.rows.push_back({"x", 30.0 / 365, 100, OptionType::Call, 1000, 0.2, 0});
    const double g = bs_gamma({100, 100, 30.0 / 365, 0.0, 0.0, 0.2});
    CHECK_NEAR(total_gex_at(c, 100, p), g * 1000 * 100 * 100 * 100 * 0.01, 1e-6);
    CHECK(total_gex_at(c, 100, p) > 0);
    c.rows[0].type = OptionType::Put;
    CHECK(total_gex_at(c, 100, p) < 0);

    // Filters.
    c.rows[0].open_interest = 0;
    CHECK_NEAR(total_gex_at(c, 100, p), 0.0, 0.0);
}

static void test_zero_gamma_and_walls() {
    GexParams p;
    const Chain c = toy_chain();
    const auto z = find_zero_gamma(c, p);
    CHECK(z.has_value());
    if (z) {
        CHECK(*z > 90.0 && *z < 110.0);
        CHECK_NEAR(total_gex_at(c, *z, p), 0.0, 1.0);  // $1 on a ~$1e7 scale
        // Symmetric setup -> flip near the midpoint (slightly off because of S^2 and drift).
        CHECK_NEAR(*z, 100.0, 1.0);
    }
    const GexReport rep = compute_gex(c, p);
    CHECK(rep.call_wall && *rep.call_wall == 110.0);
    CHECK(rep.put_wall && *rep.put_wall == 90.0);
    CHECK(rep.rows_used == 2);

    // All calls -> GEX positive everywhere -> no flip.
    Chain calls = c;
    calls.rows[1].type = OptionType::Call;
    CHECK(!find_zero_gamma(calls, p).has_value());
}

static void test_expiry_filter() {
    Chain c = toy_chain();
    c.rows.push_back({"2026-12-18", 60.0 / 365, 100.0, OptionType::Call, 50000, 0.2, 0});
    GexParams all, front;
    front.only_expiration = "2026-11-01";
    CHECK(compute_gex(c, all).rows_used == 3);
    CHECK(compute_gex(c, front).rows_used == 2);
    GexParams short_dated;
    short_dated.max_t_years = 30.0 / 365;
    CHECK(compute_gex(c, short_dated).rows_used == 2);
}

static void test_csv_loader() {
    const std::string path = "test_chain_tmp.csv";
    {
        std::ofstream f(path);
        f << "# underlying=QQQ\n# asof=2026-10-23 10:00:00 ET\n# spot=705.5\n"
             "# session_date=2026-10-23\n"
             "expiration,t_years,strike,type,open_interest,iv,volume\n"
             "2026-10-23,0.000685,700,C,1500,0.21,800\n"
             "2026-10-23,0.000685,700,P,2500,0.24,900\n"
             "garbage,line\n"
             "2026-10-23,0.000685,705,X,1,0.2,1\n";
    }
    const Chain c = load_chain_csv(path);
    std::remove(path.c_str());
    CHECK(c.underlying == "QQQ");
    CHECK_NEAR(c.spot, 705.5, 1e-12);
    CHECK(c.rows.size() == 2);
    CHECK(c.skipped_lines == 2);
    CHECK(c.rows[1].type == OptionType::Put);
    CHECK_NEAR(c.rows[1].open_interest, 2500, 0);
    CHECK(c.meta_or("session_date", "") == "2026-10-23");
    CHECK(c.meta_or("missing_key", "fallback") == "fallback");
}

int main() {
    test_normal();
    test_known_prices();
    test_put_call_parity();
    test_greeks_vs_finite_difference();
    test_implied_vol_roundtrip();
    test_gex_sign_and_magnitude();
    test_zero_gamma_and_walls();
    test_expiry_filter();
    test_csv_loader();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
