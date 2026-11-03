#include "gex/black_scholes.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace gex {

namespace {

constexpr double kInvSqrt2Pi = 0.39894228040143267794;
constexpr double kInvSqrt2 = 0.70710678118654752440;

struct D12 {
    double d1, d2, sqrtT, T;
};

D12 compute_d(const BSInputs& in) {
    const double T = std::max(in.T, kMinT);
    const double sqrtT = std::sqrt(T);
    const double vol_sqrt_t = in.sigma * sqrtT;
    const double d1 =
        (std::log(in.S / in.K) + (in.r - in.q + 0.5 * in.sigma * in.sigma) * T) / vol_sqrt_t;
    return {d1, d1 - vol_sqrt_t, sqrtT, T};
}

}  // namespace

double norm_pdf(double x) { return kInvSqrt2Pi * std::exp(-0.5 * x * x); }

double norm_cdf(double x) { return 0.5 * std::erfc(-x * kInvSqrt2); }

double bs_price(OptionType type, const BSInputs& in) {
    const D12 d = compute_d(in);
    const double df_r = std::exp(-in.r * d.T);
    const double df_q = std::exp(-in.q * d.T);
    if (type == OptionType::Call) {
        return in.S * df_q * norm_cdf(d.d1) - in.K * df_r * norm_cdf(d.d2);
    }
    return in.K * df_r * norm_cdf(-d.d2) - in.S * df_q * norm_cdf(-d.d1);
}

double bs_delta(OptionType type, const BSInputs& in) {
    const D12 d = compute_d(in);
    const double df_q = std::exp(-in.q * d.T);
    return type == OptionType::Call ? df_q * norm_cdf(d.d1) : -df_q * norm_cdf(-d.d1);
}

double bs_gamma(const BSInputs& in) {
    const D12 d = compute_d(in);
    return std::exp(-in.q * d.T) * norm_pdf(d.d1) / (in.S * in.sigma * d.sqrtT);
}

double bs_vega(const BSInputs& in) {
    const D12 d = compute_d(in);
    return in.S * std::exp(-in.q * d.T) * norm_pdf(d.d1) * d.sqrtT;
}

double bs_theta(OptionType type, const BSInputs& in) {
    const D12 d = compute_d(in);
    const double df_r = std::exp(-in.r * d.T);
    const double df_q = std::exp(-in.q * d.T);
    const double decay = -in.S * df_q * norm_pdf(d.d1) * in.sigma / (2.0 * d.sqrtT);
    if (type == OptionType::Call) {
        return decay - in.r * in.K * df_r * norm_cdf(d.d2) + in.q * in.S * df_q * norm_cdf(d.d1);
    }
    return decay + in.r * in.K * df_r * norm_cdf(-d.d2) - in.q * in.S * df_q * norm_cdf(-d.d1);
}

double implied_vol(OptionType type, double price, double S, double K, double T, double r,
                   double q, double tol, int max_iter) {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    T = std::max(T, kMinT);
    const double df_r = std::exp(-r * T);
    const double df_q = std::exp(-q * T);
    const double lower = type == OptionType::Call ? std::max(S * df_q - K * df_r, 0.0)
                                                  : std::max(K * df_r - S * df_q, 0.0);
    const double upper = type == OptionType::Call ? S * df_q : K * df_r;
    if (!(price > lower && price < upper)) return nan;

    double lo = 1e-6, hi = 10.0;
    BSInputs in{S, K, T, r, q, 0.0};
    in.sigma = hi;
    if (bs_price(type, in) < price) return nan;

    // Brenner–Subrahmanyam style starting guess, clamped into the bracket.
    constexpr double kPi = 3.14159265358979323846;
    double sigma = std::clamp(std::sqrt(2.0 * kPi / T) * price / S, 0.05, 3.0);
    for (int i = 0; i < max_iter; ++i) {
        in.sigma = sigma;
        const double diff = bs_price(type, in) - price;
        if (std::fabs(diff) < tol) return sigma;
        if (diff > 0) hi = sigma; else lo = sigma;
        const double vega = bs_vega(in);
        double next = vega > 1e-12 ? sigma - diff / vega : 0.5 * (lo + hi);
        if (!(next > lo && next < hi)) next = 0.5 * (lo + hi);  // Newton left the bracket
        if (hi - lo < tol) return next;
        sigma = next;
    }
    return sigma;
}

}  // namespace gex
