# Projects & Research

Quantitative research and C++ systems projects. Each folder has its own README with the method,
the results and the commands that reproduce them.

| Project | Summary | Stack |
|---|---|---|
| [GEX — dealer gamma exposure](GEX/) | Estimates options dealers' gamma exposure on QQQ before each open and tests whether it predicts intraday ranges beyond implied volatility, 2016–2025. | C++17, Python, OptionMetrics (WRDS) |

## GEX highlights

- **Result:** sessions that open with negative dealer gamma have intraday ranges about 16% (2023–25) to
  21% (2016–22, out of sample) wider than implied and recent realized volatility predict; moving-block
  bootstrap 95% confidence intervals exclude zero in both periods.
- **Engineering:** Black–Scholes pricing, Greeks and a safeguarded Newton implied-volatility solver; a
  multithreaded batch engine processes 2,428 daily snapshots in 15.6 s on 10 threads; 217 unit tests plus an
  offline test of the data exporter.
- **Research hygiene:** each pre-open snapshot uses only information available before the open; the
  out-of-sample test reran the code unchanged; limitations are stated next to the results.
- **Data:** OptionMetrics is licensed and not included. A synthetic sample chain lets the code run without
  any data.

More projects to come.
