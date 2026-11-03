"""Offline test of scripts/wrds_export_chains.py with a fake WRDS connection.

No WRDS account needed: synthetic option records with known open interest and IV are
served by FakeDB, and the exported files are checked for look-ahead bias, 0DTE handling,
Saturday expirations, month boundaries and resume behavior.

usage (from the GEX folder): python3 tests/test_wrds_export.py
"""
import os, re, sys, shutil
import numpy as np, pandas as pd
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "scripts"))
import wrds_export_chains as W

OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "build", "test_wrds_out")
shutil.rmtree(OUT, ignore_errors=True)

days = pd.bdate_range("2025-04-01", "2025-08-29")
days = days[~days.isin(pd.to_datetime(["2025-04-18", "2025-05-26", "2025-06-19", "2025-07-04"]))]
rng = np.random.default_rng(1)
spot = 480 + np.cumsum(rng.normal(0, 4, len(days)))

rows = []
for i, d in enumerate(days):
    S = spot[i]
    expiries = list(days[i:i + 6])                       # 0DTE .. 5 sessions ahead
    expiries.append(pd.Timestamp("2025-08-16"))           # Saturday-style monthly
    tilt = 1.8 if (i // 7) % 2 == 0 else 0.5              # alternate call-heavy / put-heavy weeks
    for e in expiries:
        if e < d:
            continue
        for k in np.arange(5 * np.floor((S - 25) / 5), S + 25, 5.0):   # fixed $5 strike grid
            for cp in "CP":
                oid = float(int(e.strftime('%Y%m%d')) * 10000 + int(k) * 2 + (cp == 'C'))
                oi = 1000 + 10 * i + (int(k) // 5) % 7                # depends on record date i
                oi = oi * (tilt if cp == "C" else 1.0)
                iv = np.nan if e == d else 0.20 + 0.001 * i    # no IV on expiry day (like OptionMetrics)
                rows.append((d, e, cp, k * 1000, oi, iv, 50.0, oid, "0"))
    # a non-standard contract that must be dropped
    rows.append((d, days[min(i + 1, len(days) - 1)], "C", 471000, 999, 0.3, 1, 123.0, "1"))
opt = pd.DataFrame(rows, columns=["date", "exdate", "cp_flag", "strike_price", "open_interest",
                                  "impl_volatility", "volume", "optionid", "ss_flag"])
opt["date"] = opt["date"].dt.date; opt["exdate"] = opt["exdate"].dt.date   # like raw_sql (python dates)
hi = spot + rng.uniform(1, 8, len(days)); lo = spot - rng.uniform(1, 8, len(days))
px = pd.DataFrame({"date": days.date, "open": spot + rng.normal(0, 1, len(days)), "high": hi,
                   "low": lo, "close": spot, "volume": 5e7})

class FakeDB:
    calls = []
    def list_tables(self, library):
        return ["opprcd2025", "secprd2025", "secprd"]
    def raw_sql(self, sql, params):
        table = re.search(r"FROM optionm_all\.(\w+)", sql).group(1)
        self.calls.append((table, params["d0"], params["d1"]))
        src = opt if table.startswith("opprcd") else px
        d0, d1 = pd.Timestamp(params["d0"]).date(), pd.Timestamp(params["d1"]).date()
        return src[(src["date"] >= d0) & (src["date"] <= d1)].reset_index(drop=True)

db = FakeDB()
W.run(db, pd.Timestamp("2025-04-01"), pd.Timestamp("2025-08-29"), OUT, log=lambda m: None)
files = sorted(os.listdir(os.path.join(OUT, "chains")))
assert len(files) == len(days) - 1, (len(files), len(days))            # last day has no next session
assert files[0] == f"QQQ_{days[1].date()}.csv" and files[-1] == f"QQQ_{days[-1].date()}.csv"

# Check one session in detail: session s = days[j], data date t = days[j-1]
j = 40
s, t = days[j], days[j - 1]
f = os.path.join(OUT, "chains", f"QQQ_{s.date()}.csv")
meta = dict(l[2:].strip().split("=", 1) for l in open(f) if l.startswith("# "))
assert meta["session_date"] == str(s.date()) and meta["data_date"] == str(t.date())
assert abs(float(meta["spot"]) - spot[j - 1]) < 1e-3                     # spot = close of t
c = pd.read_csv(f, comment="#")
assert (pd.to_datetime(c["expiration"]) >= s).all()                      # nothing already expired
zero = c[c["expiration"] == str(s.date())]
assert len(zero) > 0 and np.allclose(zero["t_years"], 6.5 / 8760, atol=1e-8)   # 0DTE included
assert np.allclose(c["iv"], 0.20 + 0.001 * (j - 1))                     # IV from close of t
calls = c[c["type"] == "P"]
assert (calls["open_interest"] >= 1000 + 10 * j).all() and (calls["open_interest"] < 1000 + 10 * j + 7).all()  # OI from record s
assert (c["strike"] != 471).all()                                        # non-standard dropped

# Saturday expiry 2025-08-16 -> effective Friday 2025-08-15
fri = os.path.join(OUT, "chains", "QQQ_2025-08-15.csv")
cf = pd.read_csv(fri, comment="#")
sat = cf[cf["expiration"] == "2025-08-15"]
assert len(sat) > 0 and np.allclose(sat["t_years"], 6.5 / 8760)
mon = pd.read_csv(os.path.join(OUT, "chains", "QQQ_2025-08-18.csv"), comment="#")
assert not (mon["expiration"] <= "2025-08-15").any()

# Month boundary: session 2025-08-01 built from July data with OI from the Aug 1 record
aug1 = open(os.path.join(OUT, "chains", "QQQ_2025-08-01.csv")).read()
assert "oi_source=optionmetrics record 2025-08-01" in aug1 and "data_date=2025-07-31" in aug1
assert ("opprcd2025", "2025-08-01", "2025-08-01") in db.calls

# Resume: second run writes nothing new
tot = W.run(db, pd.Timestamp("2025-04-01"), pd.Timestamp("2025-08-29"), OUT, log=lambda m: None)
assert tot["written"] == 0 and tot["skipped_existing"] == len(days) - 1
daily = pd.read_csv(os.path.join(OUT, "qqq_daily.csv"))
assert len(daily) == len(days)
print(f"export test OK: {len(files)} session files, e.g. {files[0]} .. {files[-1]}")
