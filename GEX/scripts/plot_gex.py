#!/usr/bin/env python3
"""Plot the outputs of `gex ... --strikes strikes.csv --profile profile.csv`.

usage: python3 scripts/plot_gex.py build/strikes.csv build/profile.csv [--spot 705] [--out gex.png]
needs: pip install matplotlib
"""
import argparse
import csv

import matplotlib.pyplot as plt


def read(path):
    with open(path) as f:
        return list(csv.DictReader(f))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("strikes")
    ap.add_argument("profile")
    ap.add_argument("--spot", type=float, default=None)
    ap.add_argument("--window", type=float, default=0.05, help="strike window around spot (fraction)")
    ap.add_argument("--out", default="gex.png")
    args = ap.parse_args()

    prof = read(args.profile)
    xs = [float(r["spot"]) for r in prof]
    gs = [float(r["total_gex"]) / 1e9 for r in prof]
    spot = args.spot or xs[len(xs) // 2]

    rows = [r for r in read(args.strikes) if abs(float(r["strike"]) / spot - 1) <= args.window]
    k = [float(r["strike"]) for r in rows]
    call = [float(r["call_gex"]) / 1e6 for r in rows]
    put = [float(r["put_gex"]) / 1e6 for r in rows]

    fig, (a1, a2) = plt.subplots(2, 1, figsize=(10, 8))
    a1.bar(k, call, width=0.8, label="call GEX (dealers long gamma)")
    a1.bar(k, put, width=0.8, label="put GEX (dealers short gamma)")
    a1.axvline(spot, color="k", ls="--", lw=1, label=f"spot {spot:.2f}")
    a1.set_ylabel("$ m per 1% move")
    a1.set_title("GEX by strike")
    a1.legend()

    a2.plot(xs, gs)
    a2.axhline(0, color="gray", lw=1)
    a2.axvline(spot, color="k", ls="--", lw=1)
    a2.set_xlabel("underlying price")
    a2.set_ylabel("total GEX ($ bn per 1%)")
    a2.set_title("GEX profile: total dealer gamma if price moved here (IV held fixed)")
    fig.tight_layout()
    fig.savefig(args.out, dpi=130)
    print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
