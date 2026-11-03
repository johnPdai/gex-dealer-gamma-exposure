#!/usr/bin/env python3
"""H1: does QQQ move more on days that OPEN in negative dealer gamma?

Inputs
  gex history   from ./build/gex_batch   (session_date, total_gex, zero_gamma, ...)
  daily prices  from wrds_export_chains.py (date, open, high, low, close, volume)

Outcome per session: intraday range  = (high - low) / open        in %
                     open-to-close   = |close / open - 1|          in %
Control           : average range of the previous 5 sessions (only past information),
                    so "negative GEX" is not just "volatile market".

Uncertainty: moving-block bootstrap (blocks of 10 sessions) because daily volatility
is autocorrelated; an ordinary bootstrap would make the intervals too narrow.

usage:
  python3 scripts/analyze_h1.py data/wrds/gex_history.csv data/wrds/qqq_daily.csv
  python3 scripts/analyze_h1.py ... --start 2023-01-01 --plot build/h1.png
"""
import argparse

import numpy as np
import pandas as pd

BLOCK = 10
REPS = 5000


def load(gex_path, px_path):
    gex = pd.read_csv(gex_path, parse_dates=["session_date"])
    px = pd.read_csv(px_path, parse_dates=["date"]).sort_values("date")
    px["range_pct"] = 100 * (px["high"] - px["low"]) / px["open"]
    px["oc_abs_pct"] = 100 * (px["close"] / px["open"] - 1).abs()
    px["prior5_range"] = px["range_pct"].shift(1).rolling(5).mean()
    df = gex.merge(px, left_on="session_date", right_on="date", how="inner")
    df = df.dropna(subset=["range_pct", "prior5_range", "total_gex"]).reset_index(drop=True)
    df["neg"] = (df["total_gex"] < 0).astype(float)
    return df


def block_indices(n, rng):
    starts = rng.integers(0, max(n - BLOCK, 0) + 1, size=int(np.ceil(n / BLOCK)))
    return (starts[:, None] + np.arange(BLOCK)[None, :]).ravel()[:n] % n


def ols_coef(y, X):
    return np.linalg.lstsq(X, y, rcond=None)[0]


def analyze(df, label, outcome="range_pct"):
    n = len(df)
    neg, pos = df[df["neg"] == 1], df[df["neg"] == 0]
    print(f"\n=== {label}: {df['session_date'].min().date()} .. {df['session_date'].max().date()}, "
          f"{n} sessions ({outcome}) ===")
    if len(neg) < 10 or len(pos) < 10:
        print(f"not enough sessions in one regime (negative {len(neg)}, positive {len(pos)})")
        return
    for name, g in [("negative GEX", neg), ("positive GEX", pos)]:
        print(f"{name:13s}  n={len(g):4d}  mean={g[outcome].mean():.3f}%  median={g[outcome].median():.3f}%")

    y = df[outcome].to_numpy()
    X = np.column_stack([np.ones(n), df["neg"].to_numpy(), df["prior5_range"].to_numpy()])
    diff = neg[outcome].mean() - pos[outcome].mean()
    coef = ols_coef(y, X)[1]

    rng = np.random.default_rng(0)
    diffs, coefs = [], []
    isneg = df["neg"].to_numpy() == 1
    for _ in range(REPS):
        idx = block_indices(n, rng)
        m = isneg[idx]
        if m.all() or (~m).all():
            continue
        diffs.append(y[idx][m].mean() - y[idx][~m].mean())
        coefs.append(ols_coef(y[idx], X[idx])[1])
    lo, hi = np.percentile(diffs, [2.5, 97.5])
    clo, chi = np.percentile(coefs, [2.5, 97.5])
    print(f"raw difference (neg - pos):          {diff:+.3f} pp   95% CI [{lo:+.3f}, {hi:+.3f}]")
    print(f"controlling for prior 5-day range:   {coef:+.3f} pp   95% CI [{clo:+.3f}, {chi:+.3f}]")
    verdict = "CI excludes 0" if (clo > 0 or chi < 0) else "CI includes 0 -> no evidence yet"
    print(f"-> {verdict}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("gex_history")
    ap.add_argument("daily_prices")
    ap.add_argument("--start", default=None)
    ap.add_argument("--end", default=None)
    ap.add_argument("--split", default="2023-01-01", help="also report before / after this date (0DTE era)")
    ap.add_argument("--plot", default=None, help="save a figure (needs matplotlib)")
    ap.add_argument("--merged-out", default=None, help="write the merged table to CSV")
    args = ap.parse_args()

    df = load(args.gex_history, args.daily_prices)
    if args.start:
        df = df[df["session_date"] >= args.start]
    if args.end:
        df = df[df["session_date"] <= args.end]
    df = df.reset_index(drop=True)
    if df.empty:
        raise SystemExit("no overlapping sessions between the two files")

    analyze(df, "all sessions")
    analyze(df, "all sessions", outcome="oc_abs_pct")
    split = pd.Timestamp(args.split)
    if df["session_date"].min() < split <= df["session_date"].max():
        analyze(df[df["session_date"] < split].reset_index(drop=True), f"before {split.date()}")
        analyze(df[df["session_date"] >= split].reset_index(drop=True), f"from {split.date()}")

    print("\nnotes: one test of one hypothesis; if you try many variants, expect some false positives."
          "\n       GEX sign uses the naive convention (dealers long calls, short puts).")

    if args.merged_out:
        df.to_csv(args.merged_out, index=False)
        print(f"merged table -> {args.merged_out}")
    if args.plot:
        import matplotlib.pyplot as plt
        fig, (a1, a2) = plt.subplots(2, 1, figsize=(11, 8))
        a1.plot(df["session_date"], df["total_gex"] / 1e9, lw=0.8)
        a1.axhline(0, color="gray", lw=0.8)
        a1.set_ylabel("total GEX ($ bn per 1%)")
        a1.set_title("QQQ dealer gamma at the open (naive sign convention)")
        a2.boxplot([df.loc[df["neg"] == 1, "range_pct"], df.loc[df["neg"] == 0, "range_pct"]],
                   showfliers=False)
        a2.set_xticks([1, 2])
        a2.set_xticklabels(["negative GEX", "positive GEX"])
        a2.set_ylabel("intraday range (high-low)/open, %")
        fig.tight_layout()
        fig.savefig(args.plot, dpi=130)
        print(f"figure -> {args.plot}")


if __name__ == "__main__":
    main()
