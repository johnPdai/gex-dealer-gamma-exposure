# MARKETMaker — Order Book, Matching Engine and Market-Making Simulator

A C++17 limit order book with a price-time priority matching engine, growing into a simulator where a
market-making strategy quotes both sides, earns the spread, and manages inventory and (later) option gamma.

## 1. What a market maker does (plain version)

A market maker always shows two prices:

```
          bid 1.50  ×  ask 1.52
  "I will BUY at 1.50"   "I will SELL at 1.52"
```

If one customer sells to them at 1.50 and another buys from them at 1.52, the market maker made
$0.02 \times 100 = \$2$ per contract **without predicting direction**. Multiply by millions of contracts and
that is the business of firms like Optiver, IMC, SIG, Citadel Securities.

When you trade, you usually *pay* this spread: buying at the ask and selling at the bid. On a $1.50 option
with a $0.02 spread, a round trip costs ~1.3% before commissions.

The catch — three risks:

1. **Inventory risk.** Sellers keep hitting your bid, you now own 500 contracts, and the price keeps falling.
2. **Adverse selection.** The traders who hit you are sometimes the ones who *know* the price is about to
   move. You earn 2 cents from the uninformed and lose 20 cents to the informed. The spread exists to pay
   for this (Glosten–Milgrom).
3. **Competition.** Other makers quote tighter; you must be fast and priced right to get filled at all.

For **options** market makers there is a fourth: after hedging delta with shares they still hold
**gamma and vega**. Their re-hedging is exactly what [`../GEX`](../GEX/README.md) tries to measure.

## 2. The machinery

**Limit order book (LOB):** all resting buy orders (bids) and sell orders (asks), grouped by price.

**Matching engine:** when a new order arrives it trades against the best opposite price first
(**price priority**); among orders at the same price, the oldest fills first (**time priority**).
Any unfilled part of a limit order rests in the book; a market order's leftover is cancelled.

```
asks  152 | 5        a buy limit @152 for 7:
      151 | 2   ->   fills 2 @151, then 5 @152 -> fully filled, nothing rests
bids  150 | 10
```

**Avellaneda–Stoikov (2008)** — the classic quoting model. With mid price $s$, inventory $q$, risk aversion
$\gamma$, volatility $\sigma$, horizon $T-t$, and fill intensity $\lambda(\delta) = A e^{-k\delta}$ at distance $\delta$:

$$r = s - q\,\gamma\,\sigma^2 (T-t) \qquad \text{(reservation price: skew quotes away from inventory)}$$

$$\delta^{a} + \delta^{b} = \gamma\,\sigma^2 (T-t) + \frac{2}{\gamma}\ln\!\left(1 + \frac{\gamma}{k}\right) \qquad \text{(optimal total spread)}$$

Long inventory → $r$ drops below mid → you sell more eagerly and buy less eagerly until flat.

**Option market maker P&L** (delta-hedged, per unit time):

$$d\Pi \approx \tfrac12\,\Gamma\,S^2\left(\sigma_{\text{realized}}^2 - \sigma_{\text{implied}}^2\right)dt$$

Short gamma (sold options) earns theta when the market is quiet and loses when realized volatility exceeds
what was priced in.

## 3. Roadmap

- [x] **M1** Order book + matching engine: limit / market / cancel / reduce, price-time priority, O(1) cancel,
  tests incl. a 20,000-operation randomized invariant check (book never crossed, volume conserved), benchmark
- [x] **M2** Simulator: event loop, fair-value process (diffusion + jumps), Poisson order flow from noise
  traders and informed traders, a strategy interface, tests for determinism, arrival rates, fair-value
  variance, price discovery and strategy accounting
- [ ] **M3** Naive fixed-spread maker; P&L split into spread capture, inventory P&L and adverse selection;
  show it losing to informed flow when the spread is too tight
- [ ] **M4** Avellaneda–Stoikov quoting with inventory limits; compare inventory variance, P&L, Sharpe vs. M3
- [ ] **M5** Option market maker: quote a 0DTE QQQ option at Black–Scholes fair value (reusing
  `../GEX/include/gex/black_scholes.hpp`), delta-hedge in the underlying, decompose P&L into theta vs. gamma
- [ ] **M6** Performance pass: flat price arrays, intrusive lists, object pool; benchmark v1 vs. v0
- [ ] **M7** (optional) Replay a Nasdaq TotalView-ITCH sample file through the book

## 4. Build and run

```bash
make test     # order book tests + simulator tests
make bench    # 1,000,000 random operations
make sim      # one simulated hour, summary + build/sim_samples.csv, build/sim_trades.csv
make sim SEED=7 HORIZON=23400
```

v0 benchmark (std::map + std::list, `-O2`, dev container — rerun `make bench` on your machine):

| ops | mean | p50 | p99 | p99.9 | throughput |
|---|---|---|---|---|---|
| 1,000,000 | 244 ns | 182 ns | 727 ns | 2.4 µs | ~4.1 M ops/s |

Prices are integer ticks (`int64_t`), so matching never compares floating-point numbers.

## 5. The simulator (M2)

| file | what it is |
|---|---|
| `include/mm/event_queue.hpp` | min-heap of timed events: the simulator's clock |
| `include/mm/strategy.hpp` | what a strategy sees (`MarketView`, `Account`) and returns (`Quotes`) |
| `include/mm/simulator.hpp`, `src/simulator.cpp` | the market: fair value, noise traders, informed traders |
| `apps/sim_main.cpp` | runs it with no market maker and prints a summary |

The hidden fair value $V$ follows a jump diffusion,
$V_{t+\Delta t} = V_t + \sigma\sqrt{\Delta t}\,Z + J$, where a jump $J \sim N(0, \sigma_J^2)$ happens with
probability $1 - e^{-\lambda_J \Delta t}$ per step. Every order stream is Poisson: the wait until the next
arrival is $\text{Exp}(\lambda)$.

- **Noise traders** do not know $V$. They post limit orders a geometric number of ticks from the visible mid,
  cancel them after an exponential lifetime, and send market orders in a random direction.
- **Informed traders** know $V$. When the ask is at or below $V - \text{edge}$ (or the bid at or above
  $V + \text{edge}$) they take every stale quote up to that limit and leave nothing resting.

One simulated hour, default parameters, seeds 1 to 3 (no market maker in the book). A run is fully
determined by its seed on a given standard library; these figures are from GCC and Clang with libstdc++.
The `<random>` distributions are implementation-defined, so another standard library (libc++ on macOS)
draws different numbers from the same seed and the figures will differ.

| seed | mean spread | mean \|mid − V\| | noise takers' edge | informed takers' edge |
|---|---|---|---|---|
| 1 | 2.31 ticks | 3.16 ticks | −1.20 ticks/unit | +3.97 ticks/unit |
| 2 | 2.48 | 6.92 | −1.00 | +7.62 |
| 3 | 2.26 | 3.72 | −1.08 | +4.47 |

"Edge" is how much better than fair value the taker traded. Noise takers pay about half the spread; informed
takers collect several ticks from whoever was resting. That transfer is adverse selection, and it is what M3
has to measure once a market maker is the one resting.

## 6. References

- M. Avellaneda, S. Stoikov (2008), "High-frequency trading in a limit order book," *Quantitative Finance*.
- L. Glosten, P. Milgrom (1985), "Bid, ask and transaction prices in a specialist market with heterogeneously informed traders," *Journal of Financial Economics*.
- A. Kyle (1985), "Continuous auctions and insider trading," *Econometrica*.
- O. Guéant, C.-A. Lehalle, J. Fernandez-Tapia (2013), "Dealing with the inventory risk," *Mathematics and Financial Economics*.
- Á. Cartea, S. Jaimungal, J. Penalva, *Algorithmic and High-Frequency Trading* (2015).
- L. Harris, *Trading and Exchanges* (2003).
