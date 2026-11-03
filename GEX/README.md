# GEX — Dealer Gamma Exposure for QQQ

A C++17 library and CLI that estimates how much **gamma options dealers are carrying** from an option-chain
snapshot, finds the price level where that exposure flips sign, and (next milestones) tests whether the
gamma regime predicts intraday behavior of QQQ.

## 1. Why dealer gamma could matter

Market makers sell options to customers and hedge the direction (delta) with the underlying. What they cannot
hedge with shares is **gamma** — how fast delta changes when the price moves. Re-hedging that gamma forces them
to trade the underlying *as the price moves*:

| Dealer position | Price rises → dealer must | Price falls → dealer must | Effect on the tape |
|---|---|---|---|
| **Long gamma** (GEX > 0) | sell | buy | dampens moves, mean reversion, "pinning" near big strikes |
| **Short gamma** (GEX < 0) | buy | sell | amplifies moves, trend days, air pockets |

So GEX is a statement about **regime** (trend vs. range, how big a move is likely), not about direction.

## 2. The math

Black–Scholes–Merton gamma (dividend yield $q$):

$$\Gamma = \frac{e^{-qT}\,\varphi(d_1)}{S\,\sigma\sqrt{T}}, \qquad d_1 = \frac{\ln(S/K) + (r - q + \tfrac12\sigma^2)T}{\sigma\sqrt{T}}$$

For one contract line with open interest $OI$ and multiplier 100, a 1% move ($\Delta S = 0.01S$) changes the
hedge by $\Gamma \cdot 0.01S \cdot 100 \cdot OI$ shares, i.e. a dollar amount of

$$\text{GEX}_i = s_i \cdot \Gamma_i \cdot OI_i \cdot 100 \cdot S^2 \cdot 0.01, \qquad s_i = \begin{cases}+1 & \text{call}\\ -1 & \text{put}\end{cases}$$

**Sign convention ("naive GEX"):** customers are assumed to *sell calls* (covered calls, overwriting) and *buy
puts* (hedging), so dealers are long call gamma and short put gamma. Total GEX is $\sum_i \text{GEX}_i$.

Derived levels reported by the CLI:

- **Zero-gamma flip** — the spot $S^*$ where $\text{GEX}(S^*) = 0$, recomputing every $\Gamma_i$ at $S^*$ with IV
  held fixed per contract (sticky strike). Found by a grid scan plus bisection; the root closest to spot wins.
  Above the flip dealers are (net) long gamma; below it, short.
- **Call wall / put wall** — strikes with the largest call GEX and the most negative put GEX. Often discussed as
  resistance / support.

0DTE note: $\Gamma \propto 1/\sqrt{T}$, so same-day contracts near the money dominate GEX late in the session.
$T$ is floored at one minute to keep the math finite.

## 3. Limitations (read before trusting any output)

1. **The sign assumption is a guess.** Dealers are not always long calls / short puts; for 0DTE in particular,
   customers both buy and sell heavily. Better: sign by trade direction (needs trade-level data, e.g. OPRA).
2. **Open interest is updated once a day.** Intraday 0DTE flow is not in OI, so intraday GEX from OI lags reality.
3. **Not all OI belongs to dealers**, and dealers hedge with futures / other products, not only QQQ shares.
4. **QQQ is a slice of the Nasdaq-100 complex** (NDX, NQ futures options also exist).
5. **Black–Scholes with fixed IV** is an approximation for the profile (real IV moves with spot).
6. **CBOE delayed data** (~15 min) is for personal research; check their terms before redistributing.

## 4. Research questions (to test, not to assume)

| ID | Hypothesis | Test |
|---|---|---|
| H1 | Days opening in **negative** GEX have larger intraday ranges than positive-GEX days | compare $(\text{high}-\text{low})/\text{open}$ by regime, with bootstrap CIs |
| H2 | In **positive** GEX, the close is pulled toward the largest-OI strike (pinning), strongest on expiration days | distance close→max-OI strike vs. a placebo strike |
| H3 | A trend-day continuation setup (trend → consolidation with shrinking volume → continuation) has higher expectancy in negative GEX | event study on 1-min bars, walk-forward, Deflated Sharpe |
| H4 | Crossing the zero-gamma level intraday is followed by higher realized volatility | realized vol 30 min before vs. after the cross |

Each result will be reported with sample size, confidence interval and the exact command that produced it.

### Result: H1 on QQQ (OptionMetrics pre-open snapshots)

The test was specified on 2023–2025 and then re-run **unchanged** on 2016–2022 (out of sample).
"All controls" = implied 1-day move (front-expiry ATM IV) + implied 30-day vol + realized range of the
previous 5 and 20 sessions + QQQ return over the previous 5 sessions, all known before the open.
Effects are coefficients on a negative-GEX dummy; 95% CIs from a 20-day moving-block bootstrap.

| | 2023-01 – 2025-08 (0DTE era) | 2016-02 – 2022-12 (out of sample) |
|---|---|---|
| sessions: negative / positive GEX | 321 / 346 | 1,095 / 647 |
| mean intraday range $(H-L)/O$: neg / pos | 1.74% / 1.15% | 1.83% / 1.00% |
| mean implied 1-day move: neg / pos | 1.57% / 1.09% | 1.66% / 1.00% |
| mean return, previous 5 sessions: neg / pos | −1.0% / +2.1% | −0.6% / +1.9% |
| range, no controls | +0.59 pp [+0.35, +0.86] | +0.82 pp [+0.63, +1.03] |
| range, controlling for 30-day implied vol | +0.10 pp [−0.11, +0.28] | +0.22 pp [+0.14, +0.31] |
| **log range, all controls** | **+15.6% [+8.5%, +22.1%]** | **+20.7% [+11.2%, +28.5%]** |
| log range, all controls, excl. Mar–May 2025 | +16.7% [+9.6%, +23.8%] | — |
| $\lvert C-O \rvert$, all controls | −0.08 pp [−0.33, +0.23] | +0.12 pp [+0.04, +0.19] |
| trend ratio $\lvert C-O \rvert/(H-L)$, all controls | +0.02 [−0.04, +0.07] | +0.06 [+0.02, +0.09] |

Reading:
- Most of the raw gap is volatility the options market had already priced: negative GEX shows up after
  declines, when implied vol is high (implied 1-day move vs. realized range: correlation 0.63 / 0.76).
- What survives the controls replicates out of sample: sessions that open in negative GEX have intraday
  ranges **≈ 15–21% wider** than implied and recent realized volatility predict.
- Direction is mixed: before 2023 negative-GEX sessions were also more directional (larger
  $\lvert C-O \rvert$, higher trend ratio); in the 0DTE era this is not significant.
- The effect is modest: it is not significant in any single year (~250 sessions) and should not be read as a
  daily signal. The level-range regression with all controls is not significant in either period; log
  ranges suit a multiplicative volatility effect and are less dominated by crash days.
- Caveats: one underlying, naive sign convention (dealers long calls / short puts; 63% of sessions are
  "negative" before 2023 vs. 48% after), several specifications shown.

Reproduce:

```bash
./build/gex_batch data/wrds/chains data/wrds/gex_history.csv
python3 scripts/analyze_h1.py data/wrds/gex_history.csv data/wrds/qqq_daily.csv
python3 scripts/analyze_h1_controls.py --start 2023-01-01
python3 scripts/analyze_h1_controls.py --end 2022-12-31
```

## 5. Roadmap

- [x] **M1** Black–Scholes price / delta / gamma / vega / theta, safeguarded Newton IV solver, unit tests (finite-difference checks, put–call parity, IV round-trips incl. 10-minute 0DTE)
- [x] **M2** Chain loader, GEX by strike, total GEX, zero-gamma flip, call / put walls, profile export, CLI
- [x] **M3** Data collector: daily CBOE snapshot → `data/raw/*.json.gz` + normalized `data/chains/*.csv`
- [x] **M4** Historical pre-open snapshots from OptionMetrics (WRDS) + multithreaded `gex_batch` → daily GEX history; offline test with a fake WRDS connection
- [x] **M4b** H1 on real data, 2023–2025: raw effect mostly explained by implied vol; ≈ +15% wider ranges remain after controls (`scripts/analyze_h1.py`, `scripts/analyze_h1_controls.py`)
- [x] **M4c** Out-of-sample replication on 2016–2022 with the same code: +21% [+11%, +29%]
- [ ] **M4d** GEX by expiry bucket (0DTE vs. rest); VXN / VIX as extra controls
- [ ] **M5** QQQ 1-minute bars loader (TAQ); event-driven backtest engine (fees, slippage, BS-priced 0DTE fills)
- [ ] **M6** Test H2–H4; walk-forward validation; Deflated Sharpe / probability of backtest overfitting
- [ ] **M7** Trade-signed GEX from trade-level data; pybind11 bindings for analysis notebooks

## 6. Build and run

```bash
make            # builds build/gex, build/gex_batch and build/gex_tests
make test       # 217 checks
make sample     # synthetic chain -> report + build/profile.csv + build/strikes.csv

python3 scripts/fetch_cboe_chain.py QQQ                       # real snapshot
./build/gex data/chains/QQQ_20261026_0945.csv                 # all expiries
./build/gex data/chains/QQQ_20261026_0945.csv --max-dte 7     # this week only
./build/gex data/chains/QQQ_20261026_0945.csv --expiry 2026-10-26 \
            --profile build/profile.csv --strikes build/strikes.csv   # 0DTE only
python3 scripts/plot_gex.py build/strikes.csv build/profile.csv --out build/gex.png   # needs matplotlib
```

### Historical GEX from OptionMetrics (WRDS)

```bash
pip3 install wrds                       # once; needs a WRDS account (first run creates ~/.pgpass)
python3 scripts/wrds_export_chains.py --start 2023-01-01 --end 2025-08-29
./build/gex_batch data/wrds/chains data/wrds/gex_history.csv
python3 scripts/analyze_h1.py data/wrds/gex_history.csv data/wrds/qqq_daily.csv --plot build/h1.png
python3 tests/test_wrds_export.py       # offline test of the exporter (no WRDS needed)
```

Each file `data/wrds/chains/QQQ_<session>.csv` is a **pre-open** snapshot for that session, built only
from information available before the open: implied vol from the previous close, open interest as
published by OCC before the open (OptionMetrics reports OI with a one-day lag, so the record dated on the
session is the start-of-day OI), spot = previous close, and time to expiry from 09:30 ET. Contracts that
expire that day (0DTE) are included. In OptionMetrics, options on their expiration date have no IV or
Greeks, which is another reason the IV must come from the previous close.

Observations from the raw data (QQQ, 2025-08-29): 7,804 contract records; the contracts expiring that day
started the session with 328k call / 515k put open interest but traded 1.46M calls / 1.18M puts —
most 0DTE activity never shows up in open interest (limitation 2 above, quantified).

Coverage on WRDS at the time of writing: QQQ (secid 107899) through 2025-08-29; later data comes from the
daily CBOE collector. WRDS data is licensed for academic research — `data/wrds/` is git-ignored; share
code and aggregate results, never the data.

CLI options: `--r` risk-free rate (default 0.04), `--q` dividend yield (default 0), `--max-dte DAYS`,
`--expiry YYYY-MM-DD`, `--top N`, `--profile file.csv`, `--strikes file.csv`.

Chain CSV format (written by the collector):

```
# underlying=QQQ
# asof=2026-10-26 09:45:00 ET
# spot=705.12
expiration,t_years,strike,type,open_interest,iv,volume
2026-10-26,0.000713,700.0,C,15234,0.2154,8812
```

## 7. References

- J. Hull, *Options, Futures, and Other Derivatives* — Black–Scholes and the Greeks.
- SqueezeMetrics, *Gamma Exposure (GEX)* white paper — the practitioner definition used here.
- G. Baltussen, Z. Da, S. Lammers, M. Martens (2021), "Hedging demand and market intraday momentum," *Journal of Financial Economics*.
- S. X. Ni, N. D. Pearson, A. M. Poteshman (2005), "Stock price clustering on option expiration dates," *Journal of Financial Economics*.
- S. X. Ni, N. D. Pearson, A. M. Poteshman, J. White (2021), "Does option trading have a pervasive impact on underlying stock prices?" *Review of Financial Studies*.
- L. Gao, Y. Han, S. Z. Li, G. Zhou (2018), "Market intraday momentum," *Journal of Financial Economics*.
- M. López de Prado, *Advances in Financial Machine Learning* — backtest overfitting, Deflated Sharpe.
