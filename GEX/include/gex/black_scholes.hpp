// Black–Scholes–Merton pricing, Greeks and implied volatility.
// European options on an asset with continuous dividend yield q.
#pragma once

namespace gex {

enum class OptionType { Call, Put };

struct BSInputs {
    double S;      // spot
    double K;      // strike
    double T;      // time to expiry in years
    double r;      // risk-free rate (continuous)
    double q;      // dividend yield (continuous)
    double sigma;  // volatility (annualized)
};

// T is floored at one minute so 0DTE contracts near the close stay finite.
constexpr double kMinT = 1.0 / (365.0 * 24.0 * 60.0);

double norm_pdf(double x);
double norm_cdf(double x);

double bs_price(OptionType type, const BSInputs& in);
double bs_delta(OptionType type, const BSInputs& in);
double bs_gamma(const BSInputs& in);   // same for calls and puts
double bs_vega(const BSInputs& in);    // per 1.00 change in sigma
double bs_theta(OptionType type, const BSInputs& in);  // per year

// Implied volatility by safeguarded Newton (falls back to bisection).
// Returns NaN if the price is outside no-arbitrage bounds.
double implied_vol(OptionType type, double price, double S, double K, double T,
                   double r, double q, double tol = 1e-10, int max_iter = 200);

}  // namespace gex
