#!/usr/bin/env python3
"""Download a delayed option-chain snapshot from CBOE and save it for the C++ tool.

Writes two files per run:
  data/raw/<SYM>_<YYYYmmdd_HHMM>.json.gz   untouched CBOE response (keep forever)
  data/chains/<SYM>_<YYYYmmdd_HHMM>.csv    normalized chain read by ./build/gex

Standard library only (Python 3.9+). Data is ~15 min delayed and for personal
research only; check CBOE's terms of use before redistributing anything.

Open interest is published once per day (overnight), so ONE run per day is
enough for daily GEX. Best time: after the open, e.g. 9:45 ET / 8:45 CT.

usage: python3 scripts/fetch_cboe_chain.py [SYMBOL] [--out-dir data] [--spot 705.1]
"""
import argparse
import csv
import datetime as dt
import gzip
import json
import os
import re
import sys
import urllib.request
from zoneinfo import ZoneInfo

URL = "https://cdn.cboe.com/api/global/delayed_quotes/options/{sym}.json"
ET = ZoneInfo("America/New_York")
OCC = re.compile(r"^(?P<root>.+?)(?P<date>\d{6})(?P<type>[CP])(?P<strike>\d{8})$")
SECONDS_PER_YEAR = 365.0 * 24 * 3600


def fetch(sym):
    req = urllib.request.Request(URL.format(sym=sym), headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(req, timeout=30) as resp:  # follows the CDN redirect
        return resp.read()


def parse_spot(data):
    for key in ("current_price", "close", "last_trade_price", "prev_day_close"):
        val = data.get(key)
        if isinstance(val, (int, float)) and val > 0:
            return float(val), key
    return None, None


def normalize(payload, now_et, spot_override=None):
    data = payload.get("data", {})
    spot, spot_key = (spot_override, "--spot") if spot_override else parse_spot(data)
    if not spot:
        sys.exit("could not find the underlying price in the response; pass --spot")
    rows, skipped = [], 0
    for opt in data.get("options", []):
        m = OCC.match(opt.get("option", ""))
        if not m:
            skipped += 1
            continue
        exp = dt.datetime.strptime(m["date"], "%y%m%d").date()
        expiry_close = dt.datetime.combine(exp, dt.time(16, 0), tzinfo=ET)
        t_years = (expiry_close - now_et).total_seconds() / SECONDS_PER_YEAR
        if t_years <= 0:
            continue  # already expired
        rows.append({
            "expiration": exp.isoformat(),
            "t_years": f"{t_years:.8f}",
            "strike": int(m["strike"]) / 1000.0,
            "type": m["type"],
            "open_interest": int(opt.get("open_interest") or 0),
            "iv": float(opt.get("iv") or 0.0),
            "volume": int(opt.get("volume") or 0),
        })
    return spot, spot_key, rows, skipped


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("symbol", nargs="?", default="QQQ")
    ap.add_argument("--out-dir", default="data")
    ap.add_argument("--spot", type=float, default=None, help="override underlying price")
    ap.add_argument("--from-file", default=None, help="parse a saved .json/.json.gz instead of downloading")
    args = ap.parse_args()
    sym = args.symbol.upper()

    now_et = dt.datetime.now(ET)
    if args.from_file:
        opener = gzip.open if args.from_file.endswith(".gz") else open
        with opener(args.from_file, "rb") as f:
            raw = f.read()
    else:
        raw = fetch(sym)
    payload = json.loads(raw)
    stamp = now_et.strftime("%Y%m%d_%H%M")

    if not args.from_file:
        raw_dir = os.path.join(args.out_dir, "raw")
        os.makedirs(raw_dir, exist_ok=True)
        with gzip.open(os.path.join(raw_dir, f"{sym}_{stamp}.json.gz"), "wb") as f:
            f.write(raw)

    spot, spot_key, rows, skipped = normalize(payload, now_et, args.spot)
    chain_dir = os.path.join(args.out_dir, "chains")
    os.makedirs(chain_dir, exist_ok=True)
    out = os.path.join(chain_dir, f"{sym}_{stamp}.csv")
    with open(out, "w", newline="") as f:
        f.write(f"# underlying={sym}\n")
        f.write(f"# asof={now_et:%Y-%m-%d %H:%M:%S} ET (cboe timestamp {payload.get('timestamp', '?')})\n")
        f.write(f"# spot={spot}\n")
        f.write(f"# spot_source={spot_key}\n")
        w = csv.DictWriter(f, fieldnames=["expiration", "t_years", "strike", "type",
                                          "open_interest", "iv", "volume"])
        w.writeheader()
        w.writerows(rows)
    print(f"{sym}: spot {spot} ({spot_key}), {len(rows)} contracts, {skipped} unparsed -> {out}")


if __name__ == "__main__":
    main()
