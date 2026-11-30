# Projects & Research

Quantitative research and C++ systems projects. Each folder has its own README with the method,
the results and the commands that reproduce them.

| Project | Summary | Stack |
|---|---|---|
| [GEX — dealer gamma exposure](GEX/) | Estimates options dealers' gamma exposure on QQQ before each open and tests whether it predicts intraday ranges beyond implied volatility, 2016–2025. | C++17, Python, OptionMetrics (WRDS) |
| [MARKETMaker — order book and market simulator](MARKETMaker/) | A price-time priority limit order book and matching engine, with an event-driven market simulator (noise and informed order flow) for studying market-making strategies. Quoting strategies are in progress. | C++17 |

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

## MARKETMaker highlights

- **Order book:** integer-tick prices, price-time priority matching, O(1) cancel. A 20,000-operation
  randomized test checks that the book never crosses and that volume is conserved.
- **Simulator:** a discrete-event loop drives a hidden fair value (jump diffusion), noise traders who supply
  liquidity around the mid, and informed traders who take stale quotes. Strategies plug in through one
  interface and never see the fair value.
- **First result:** in a simulated hour with no market maker, noise takers pay about one tick per unit
  against fair value while informed takers earn roughly four to eight. That transfer is the adverse
  selection a market maker has to survive.
- **Status:** order book and simulator are done and tested; fixed-spread and Avellaneda–Stoikov quoting
  strategies come next.

More projects to come.
