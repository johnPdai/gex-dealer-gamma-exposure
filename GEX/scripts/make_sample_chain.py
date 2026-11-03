#!/usr/bin/env python3
"""Write a SYNTHETIC QQQ-like option chain so the C++ tool can be tried without data.

The numbers are made up (put OI piled below spot, call OI above, bumps at round
strikes, a simple volatility skew). Do not draw market conclusions from it.

usage: python3 scripts/make_sample_chain.py data/sample/qqq_sample_synthetic.csv
"""
import math
import os
import random
import sys

SPOT = 705.0
ASOF = "2026-10-23 10:00:00 ET (synthetic)"
# (expiration, days to expiry at 10:00 ET, strike step, OI scale)
EXPIRIES = [
    ("2026-10-23", 6.0 / 24.0, 1, 1.0),    # 0DTE: 6 hours left
    ("2026-10-30", 7.25, 1, 1.6),
    ("2026-11-20", 28.25, 5, 4.0),
    ("2026-12-18", 56.25, 5, 6.0),
]


def iv_for(strike, days):
    m = math.log(strike / SPOT)
    base = 0.20 + 0.02 * math.exp(-days / 10.0)
    return max(0.08, base - 0.35 * m + 1.5 * m * m)


def oi_for(strike, kind, scale, rng):
    dist = (strike - SPOT) / SPOT
    if kind == "C":
        shape = math.exp(-((dist - 0.02) / 0.03) ** 2)
    else:
        shape = math.exp(-((dist + 0.03) / 0.04) ** 2)
    round_bump = 2.5 if strike % 10 == 0 else (1.5 if strike % 5 == 0 else 1.0)
    return int(scale * 4000 * shape * round_bump * rng.uniform(0.7, 1.3))


def main(path):
    rng = random.Random(42)
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "w") as f:
        f.write("# underlying=QQQ\n")
        f.write(f"# asof={ASOF}\n")
        f.write(f"# spot={SPOT}\n")
        f.write("# source=synthetic (scripts/make_sample_chain.py)\n")
        f.write("expiration,t_years,strike,type,open_interest,iv,volume\n")
        for exp, days, step, scale in EXPIRIES:
            t = days / 365.0
            for k in range(640, 771, step):
                for kind in ("C", "P"):
                    oi = oi_for(k, kind, scale, rng)
                    vol = int(oi * rng.uniform(0.1, 0.8) * (3.0 if days < 1 else 1.0))
                    f.write(f"{exp},{t:.8f},{k},{kind},{oi},{iv_for(k, days):.4f},{vol}\n")
    print(f"wrote {path}")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "data/sample/qqq_sample_synthetic.csv")
