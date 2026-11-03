#!/usr/bin/env python3
"""H1 robustness: does negative dealer gamma predict bigger QQQ ranges BEYOND implied volatility?

The raw H1 comparison (analyze_h1.py) mixes two things: negative-GEX days tend to come after
declines, when volatility is already high. This script controls for what was known before the
open:
  imp_front  implied 1-day move from the ATM IV of the front (usually 0DTE) expiry, prior close
  imp_30     implied 1-day move from the ATM IV of the expiry closest to 30 days
  prior5/20  average realized range of the previous 5 / 20 sessions
  ret5       QQQ return over the previous 5 sessions

and reports the coefficient on the negative-GEX dummy with moving-block bootstrap CIs,
plus robustness cuts (tariff-crash window removed, by year, log outcome, directional moves).

usage (from the GEX folder):
  python3 scripts/analyze_h1_controls.py                          # all sessions in data/wrds/
  python3 scripts/analyze_h1_controls.py --start 2023-01-01        # 0DTE era only
  python3 scripts/analyze_h1_controls.py --end 2022-12-31          # out-of-sample check
"""
import argparse
import glob
import os

import numpy as np
import pandas as pd

CONTROLS = ["imp_front", "imp_30", "prior5", "prior20", "ret5"]
CRASH = ("2025-03-01", "2025-05-31")


def implied_vol_series(chain_dir, cache_path):
    """ATM IV of the front expiry and of the ~30-day expiry for every pre-open snapshot."""
    files = sorted(glob.glob(os.path.join(chain_dir, "QQQ_*.csv")))
    if os.path.exists(cache_path):
        cached = pd.read_csv(cache_path, parse_dates=["session_date"])
        if len(cached) == len(files):
            return cached
    rows = []
    for f in files:
        meta = {}
        with open(f) as fh:
            for line in fh:
                if not line.startswith("#"):
                    break
                k, _, v = line[2:].strip().partition("=")
                meta[k] = v
        c = pd.read_csv(f, comment="#")
        if c.empty:
            continue
        spot = float(meta["spot"])
        c["days"] = c["t_years"] * 365

        def atm(sub):
            ks = sub.loc[(sub["strike"] - spot).abs().sort_values().index, "strike"].unique()[:2]
            return sub.loc[sub["strike"].isin(ks), "iv"].mean()

        front = c[c["expiration"] == c["expiration"].min()]
        days = c.groupby("expiration")["days"].first()
        e30 = (days - 30).abs().idxmin()
        rows.append({"session_date": pd.Timestamp(meta["session_date"]), "iv_front": atm(front),
                     "front_days": front["days"].iloc[0], "iv_30": atm(c[c["expiration"] == e30])})
    out = pd.DataFrame(rows)
    out.to_csv(cache_path, index=False, date_format="%Y-%m-%d")
    return out


def build_table(wrds_dir):
    g = pd.read_csv(os.path.join(wrds_dir, "gex_history.csv"), parse_dates=["session_date"])
    px = pd.read_csv(os.path.join(wrds_dir, "qqq_daily.csv"), parse_dates=["date"])
    px = px.sort_values("date").reset_index(drop=True)
    px["range_pct"] = 100 * (px["high"] - px["low"]) / px["open"]
    px["oc_abs"] = 100 * (px["close"] / px["open"] - 1).abs()
    px["prior5"] = px["range_pct"].shift(1).rolling(5).mean()
    px["prior20"] = px["range_pct"].shift(1).rolling(20).mean()
    px["ret5"] = 100 * (px["close"].shift(1) / px["close"].shift(6) - 1)
    iv = implied_vol_series(os.path.join(wrds_dir, "chains"), os.path.join(wrds_dir, "implied_vol.csv"))
    df = g.merge(px, left_on="session_date", right_on="date").merge(iv, on="session_date")
    df = df.dropna(subset=["range_pct", "prior5", "prior20", "ret5", "iv_front", "iv_30"])
    df = df.reset_index(drop=True)
    df["neg"] = (df["total_gex"] < 0).astype(float)
    df["imp_front"] = 100 * df["iv_front"] / np.sqrt(252)
    df["imp_30"] = 100 * df["iv_30"] / np.sqrt(252)
    df["log_range"] = np.log(df["range_pct"])
    df["trend_ratio"] = df["oc_abs"] / df["range_pct"]
    return df


def coef_neg(d, y, xs, block, reps, seed=0):
    """OLS coefficient on 'neg' (first regressor) with a moving-block bootstrap 95% CI."""
    Y = d[y].to_numpy()
    X = np.column_stack([np.ones(len(d))] + [d[x].to_numpy() for x in xs])
    b = np.linalg.lstsq(X, Y, rcond=None)[0]
    r2 = 1 - ((Y - X @ b) ** 2).sum() / ((Y - Y.mean()) ** 2).sum()
    rng = np.random.default_rng(seed)
    n = len(d)
    draws = []
    for _ in range(reps):
        st = rng.integers(0, n - block + 1, size=int(np.ceil(n / block)))
        idx = (st[:, None] + np.arange(block)).ravel()[:n]
        draws.append(np.linalg.lstsq(X[idx], Y[idx], rcond=None)[0][1])
    lo, hi = np.percentile(draws, [2.5, 97.5])
    return b[1], lo, hi, r2


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--wrds-dir", default="data/wrds")
    ap.add_argument("--block", type=int, default=20)
    ap.add_argument("--reps", type=int, default=2000)
    ap.add_argument("--start", default=None, help="first session to include (YYYY-MM-DD)")
    ap.add_argument("--end", default=None, help="last session to include (YYYY-MM-DD)")
    args = ap.parse_args()
    df = build_table(args.wrds_dir)
    if args.start:
        df = df[df["session_date"] >= args.start]
    if args.end:
        df = df[df["session_date"] <= args.end]
    df = df.reset_index(drop=True)
    if len(df) < 100:
        raise SystemExit(f"only {len(df)} sessions in the selected window")
    B, R = args.block, args.reps
    full = ["neg"] + CONTROLS
    no_crash = df[~df["session_date"].between(*CRASH)].reset_index(drop=True)

    print(f"sessions: {len(df)} ({df['session_date'].min().date()} .. {df['session_date'].max().date()}), "
          f"front expiry is 0DTE on {100 * (df['front_days'] < 1).mean():.0f}% of them")
    print("\nmeans by regime (neg = 1 means GEX < 0 at the open):")
    cols = ["range_pct", "oc_abs", "trend_ratio", "imp_front", "imp_30", "prior5", "ret5"]
    print(df.groupby("neg")[cols].mean().round(3).to_string())
    print(f"\ncorr(range, implied 1-day move) = {df['range_pct'].corr(df['imp_front']):.2f}, "
          f"corr(neg, implied 30-day) = {df['neg'].corr(df['imp_30']):.2f}")

    print(f"\ncoefficient on negative GEX, 95% CI from {B}-day block bootstrap ({R} reps):")
    specs = [
        ("range ~ neg", df, "range_pct", ["neg"]),
        ("range ~ neg + prior5", df, "range_pct", ["neg", "prior5"]),
        ("range ~ neg + implied 30d", df, "range_pct", ["neg", "imp_30"]),
        ("range ~ neg + implied 1d", df, "range_pct", ["neg", "imp_front"]),
        ("range ~ neg + all controls", df, "range_pct", full),
        ("range ~ all controls, excl. Mar-May 2025", no_crash, "range_pct", full),
        ("log(range) ~ all controls", df, "log_range", full),
        ("log(range) ~ all controls, excl. Mar-May 2025", no_crash, "log_range", full),
        ("|open-close| ~ all controls", df, "oc_abs", full),
        ("|open-close| ~ all controls, excl. Mar-May 2025", no_crash, "oc_abs", full),
        ("trend ratio |o-c|/(h-l) ~ all controls", df, "trend_ratio", full),
    ]
    for name, d, y, xs in specs:
        b, lo, hi, r2 = coef_neg(d, y, xs, B, R)
        extra = ""
        if y == "log_range":
            extra = f"   = {100 * (np.exp(b) - 1):+.1f}% [{100 * (np.exp(lo) - 1):+.1f}%, {100 * (np.exp(hi) - 1):+.1f}%]"
        sig = "*" if (lo > 0 or hi < 0) else " "
        print(f" {sig} {name:48s} n={len(d):4d}  {b:+.3f} [{lo:+.3f}, {hi:+.3f}]  R2={r2:.2f}{extra}")

    print("\nby year (range ~ all controls):")
    for year in sorted(df["session_date"].dt.year.unique()):
        d = df[df["session_date"].dt.year == year].reset_index(drop=True)
        if len(d) < 60:
            continue
        b, lo, hi, _ = coef_neg(d, "range_pct", full, B, R)
        print(f"   {year}  n={len(d):4d}  {b:+.3f} [{lo:+.3f}, {hi:+.3f}]")
    print("\n* = CI excludes 0. Many specifications are shown; treat single stars with caution.")


if __name__ == "__main__":
    main()
