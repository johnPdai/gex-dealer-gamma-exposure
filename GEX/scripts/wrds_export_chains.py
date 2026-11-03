#!/usr/bin/env python3
"""Export QQQ option chains from OptionMetrics (WRDS) as *pre-open* GEX snapshots.

For every trading day t in [--start, --end], let s be the next trading day. The file
for session s contains only what a trader could know BEFORE THE OPEN of s:

  contracts      alive at the open of s (expiring on or after s, incl. that day's 0DTE)
  implied vol    from the close of t                  (OptionMetrics record dated t)
  open interest  from the OptionMetrics record dated s (OptionMetrics reports OCC open
                 interest with a one-day lag, so record s = open interest at the start of s;
                 visible in the data: expiring contracts still carry OI on their expiry date)
  spot           QQQ close on t
  t_years        from s 09:30 ET to expiry 16:00 ET

Outputs (default --out data/wrds):
  chains/QQQ_<s>.csv   one file per session; read by ./build/gex and ./build/gex_batch
  qqq_daily.csv        QQQ daily open / high / low / close / volume (for the regime tests)

WRDS data is licensed for academic research: keep data/wrds/ out of git, do not share it.

usage (run from the GEX folder in a shell, not inside an interactive python3 session):
  python3 scripts/wrds_export_chains.py --start 2025-08-01 --end 2025-08-29     # quick test
  python3 scripts/wrds_export_chains.py --start 2023-01-01 --end 2025-08-29     # 0DTE era
"""
import argparse
import datetime as dt
import os
import sys
import time

import numpy as np
import pandas as pd

LIB = "optionm_all"
QQQ_SECID = 107899
TRADING_HOURS = 6.5
HOURS_PER_YEAR = 365.0 * 24.0


# ---------------------------------------------------------------- data access

def ds(x):
    return pd.Timestamp(x).strftime("%Y-%m-%d")


def fetch_chain(db, year, secid, d0, d1):
    """All QQQ option records with d0 <= date <= d1 from opprcd<year>."""
    sql = f"""
        SELECT date, exdate, cp_flag, strike_price, open_interest,
               impl_volatility, volume, optionid, ss_flag
        FROM {LIB}.opprcd{year}
        WHERE secid = %(secid)s AND date BETWEEN %(d0)s AND %(d1)s
    """
    return clean_chain(db.raw_sql(sql, params={"secid": secid, "d0": ds(d0), "d1": ds(d1)}))


def fetch_prices(db, year, secid, d0, d1):
    sql = f"""
        SELECT date, open, high, low, close, volume
        FROM {LIB}.secprd{year}
        WHERE secid = %(secid)s AND date BETWEEN %(d0)s AND %(d1)s
    """
    return clean_prices(db.raw_sql(sql, params={"secid": secid, "d0": ds(d0), "d1": ds(d1)}))


# ---------------------------------------------------------------- cleaning

def to_float(series):
    return pd.to_numeric(series, errors="coerce").to_numpy(dtype="float64", na_value=np.nan)


def clean_chain(df):
    df = df.copy()
    df["date"] = pd.to_datetime(df["date"]).dt.normalize()
    df["exdate"] = pd.to_datetime(df["exdate"]).dt.normalize()
    for c in ["strike_price", "open_interest", "impl_volatility", "volume", "optionid"]:
        df[c] = to_float(df[c])
    df["cp_flag"] = df["cp_flag"].astype(str).str.strip().str.upper()
    df["ss_flag"] = df["ss_flag"].astype(str).str.strip()
    keep = df["cp_flag"].isin(["C", "P"]) & df["ss_flag"].eq("0") & df["optionid"].notna()
    df = df.loc[keep].copy()
    df["strike"] = df["strike_price"] / 1000.0
    # Before 2015 standard monthlies carry a Saturday expiration date; trading ended Friday.
    sat = df["exdate"].dt.weekday == 5
    df["eff_exp"] = df["exdate"] - pd.to_timedelta(sat.astype(int), unit="D")
    return df


def clean_prices(df):
    df = df.copy()
    df["date"] = pd.to_datetime(df["date"]).dt.normalize()
    for c in ["open", "high", "low", "close", "volume"]:
        df[c] = to_float(df[c])
    # OptionMetrics stores bid/ask with a negative sign when there was no trade; 0 open = missing.
    df["close"] = df["close"].abs()
    for c in ["open", "high", "low"]:
        df.loc[~(df[c] > 0), c] = np.nan
    return df.dropna(subset=["close"]).sort_values("date").drop_duplicates("date")


# ---------------------------------------------------------------- snapshot builder

def build_session(rows_t, oi_rows_s, t, s, spot):
    """Return (dataframe in gex CSV layout, stats dict) for session s built from close of t."""
    alive = rows_t[(rows_t["eff_exp"] >= s)]
    alive = alive[(alive["impl_volatility"] > 0) & (alive["impl_volatility"] < 5)]
    stats = {"records_t": len(rows_t), "alive_with_iv": len(alive)}

    if oi_rows_s is not None:
        oi = oi_rows_s[["optionid", "open_interest"]].drop_duplicates("optionid")
        merged = alive.drop(columns=["open_interest"]).merge(oi, on="optionid", how="inner")
        stats["oi_source"] = f"optionmetrics record {s.date()} (open interest at the start of the session)"
        stats["new_listings_without_iv"] = int(
            (~oi_rows_s["optionid"].isin(rows_t["optionid"]) & (oi_rows_s["open_interest"] > 0)).sum())
    else:
        merged = alive.copy()
        stats["oi_source"] = f"optionmetrics record {t.date()} (STALE by one day: next record not available)"
        stats["new_listings_without_iv"] = 0
    merged = merged[merged["open_interest"] > 0]

    hours = (merged["eff_exp"] - s).dt.days * 24.0 + TRADING_HOURS
    out = pd.DataFrame({
        "expiration": merged["eff_exp"].dt.strftime("%Y-%m-%d"),
        "t_years": (hours / HOURS_PER_YEAR).round(8),
        "strike": merged["strike"].round(3),
        "type": merged["cp_flag"],
        "open_interest": merged["open_interest"].astype("int64"),
        "iv": merged["impl_volatility"].round(6),
        "volume": merged["volume"].fillna(0).astype("int64"),
    }).sort_values(["expiration", "strike", "type"])
    stats["written"] = len(out)
    stats["oi_total"] = int(out["open_interest"].sum())
    return out, stats


def write_session(path, out, stats, t, s, spot, secid):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        f.write("# underlying=QQQ\n")
        f.write(f"# asof={s.date()} 09:30 ET (pre-open estimate)\n")
        f.write(f"# spot={spot:.4f}\n")
        f.write(f"# session_date={s.date()}\n")
        f.write(f"# data_date={t.date()}\n")
        f.write(f"# iv_source=optionmetrics close of {t.date()}\n")
        f.write(f"# oi_source={stats['oi_source']}\n")
        f.write(f"# source=OptionMetrics IvyDB US via WRDS, secid {secid} - licensed data, do not share\n")
        out.to_csv(f, index=False)
    os.replace(tmp, path)


# ---------------------------------------------------------------- main loop

def run(db, start, end, out_dir, secid=QQQ_SECID, overwrite=False, log=print):
    tables = set(db.list_tables(library=LIB))
    years = range(start.year, end.year + 2)

    prices = []
    for y in years:
        if f"secprd{y}" in tables:
            prices.append(fetch_prices(db, y, secid, start, end + pd.Timedelta(days=10)))
    prices = pd.concat(prices, ignore_index=True) if prices else pd.DataFrame()
    if prices.empty:
        sys.exit("no QQQ prices found for that date range")
    prices = prices.sort_values("date").drop_duplicates("date")
    os.makedirs(out_dir, exist_ok=True)
    daily_path = os.path.join(out_dir, "qqq_daily.csv")
    if os.path.exists(daily_path) and not overwrite:
        old = pd.read_csv(daily_path, parse_dates=["date"])
        prices = pd.concat([old, prices]).sort_values("date").drop_duplicates("date", keep="last")
    prices.to_csv(daily_path, index=False, date_format="%Y-%m-%d")

    trading_days = list(prices["date"])
    next_day = {trading_days[i]: trading_days[i + 1] for i in range(len(trading_days) - 1)}
    close = dict(zip(prices["date"], prices["close"]))
    days = [d for d in trading_days if start <= d <= end]
    log(f"{len(days)} trading days with QQQ prices in {start.date()} .. {end.date()}")

    chain_dir = os.path.join(out_dir, "chains")
    totals = {"written": 0, "skipped_existing": 0, "stale_oi": 0, "empty": 0, "no_next_session": 0}
    months = pd.Series(days).groupby(pd.Series(days).dt.to_period("M"))
    for period, block in months:
        block = list(block)
        t_start = time.time()
        sessions = {t: next_day[t] for t in block if t in next_day}
        if len(sessions) < len(block):
            totals["no_next_session"] += len(block) - len(sessions)
            log(f"{period}: last data day has no next session in the data yet, skipped")
        todo = [t for t in sessions
                if overwrite or not os.path.exists(os.path.join(chain_dir, f"QQQ_{sessions[t].date()}.csv"))]
        totals["skipped_existing"] += len(sessions) - len(todo)
        if not todo:
            continue
        if f"opprcd{period.year}" not in tables:
            log(f"{period}: table opprcd{period.year} not available, skipped")
            continue

        d0, d1 = block[0], block[-1]
        chain = fetch_chain(db, period.year, secid, d0, d1)
        oi_rows = chain
        for s in sorted({sessions[t] for t in todo if sessions[t] > d1}):
            if f"opprcd{s.year}" in tables:
                oi_rows = pd.concat([oi_rows, fetch_chain(db, s.year, secid, s, s)], ignore_index=True)

        by_date = {d: g for d, g in oi_rows.groupby("date")}
        n_rows = 0
        for t in todo:
            s = sessions[t]
            rows_t = by_date.get(t)
            if rows_t is None or rows_t.empty:
                totals["empty"] += 1
                continue
            out, stats = build_session(rows_t, by_date.get(s), t, s, close[t])
            if out.empty:
                totals["empty"] += 1
                continue
            write_session(os.path.join(chain_dir, f"QQQ_{s.date()}.csv"), out, stats, t, s, close[t], secid)
            totals["written"] += 1
            totals["stale_oi"] += "STALE" in stats["oi_source"]
            n_rows += len(out)
        log(f"{period}: {len(todo)} sessions, {len(chain):,} records fetched, "
            f"{n_rows:,} rows written, {time.time() - t_start:.1f} s")

    log(f"done: {totals['written']} files written to {chain_dir}, "
        f"{totals['skipped_existing']} already existed, {totals['empty']} empty, "
        f"{totals['stale_oi']} with stale OI, {totals['no_next_session']} without a next session")
    log(f"daily prices: {daily_path}")
    return totals


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--start", required=True, help="first data date t (YYYY-MM-DD)")
    ap.add_argument("--end", required=True, help="last data date t (YYYY-MM-DD)")
    ap.add_argument("--out", default="data/wrds")
    ap.add_argument("--secid", type=int, default=QQQ_SECID)
    ap.add_argument("--username", default=None, help="WRDS username (default: from ~/.pgpass)")
    ap.add_argument("--overwrite", action="store_true")
    args = ap.parse_args()
    start, end = pd.Timestamp(args.start).normalize(), pd.Timestamp(args.end).normalize()
    if end < start:
        sys.exit("--end is before --start")

    import wrds  # imported here so the rest of the module can be tested without WRDS
    db = wrds.Connection(wrds_username=args.username) if args.username else wrds.Connection()
    try:
        run(db, start, end, args.out, secid=args.secid, overwrite=args.overwrite)
    finally:
        db.close()


if __name__ == "__main__":
    main()
