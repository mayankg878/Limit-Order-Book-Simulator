# Limit Order Book Simulator

A C++17 discrete-event simulator of a price-time priority limit order book (LOB), with a matching
engine, Poisson-calibrated background order flow, and a simplified Avellaneda-Stoikov-style market
maker. It's built to answer a specific empirical question: **under realistic order-flow dynamics, how
often does a spread-quoting market maker actually turn a profit, and how does its adverse-selection
risk depend on queue position and quoted spread?**

The answer, measured (not assumed) over 10,000 independent simulated sessions: **the market maker's
P&L was positive in 72.2% of runs**, with adverse-selection cost per fill increasing monotonically
with resting queue position and blowing up in the widest-spread quartile — see [Results](#results).

## What it models

- **Order book**: price-time priority, `std::map` price levels (bid side descending, ask side
  ascending), `std::list` FIFO queues within a level. Limit, market, and cancel orders are all
  processed in `O(log n)` amortized time (see [Complexity](#complexity) for what that means in
  practice and where it breaks down).
- **Background order flow**: new limit/market orders arrive as independent Poisson processes with
  calibrated rates. Cancellations follow the standard zero-intelligence-model convention (Cont,
  Stoikov & Talreja, 2010): every resting order carries its own exponential "patience" clock, so the
  aggregate cancellation rate scales with current book depth and the book reaches a stationary size
  instead of growing (or draining) without bound.
- **Regime-switching flow**: a two-state hidden Markov overlay occasionally biases market order flow
  strongly in one direction for a short burst (representing momentum/informed trading). This is what
  gives the market maker genuine two-sided risk — with pure symmetric zero-intelligence flow, spread
  capture dominates adverse selection almost deterministically and the "68% positive" question has no
  real content to measure.
- **Market maker**: quotes symmetrically around a reservation price equal to the mid price, linearly
  skewed by current inventory (to mean-revert toward flat) and with a half-spread that widens with
  recent realized volatility. It requotes on a fixed cadence, respects an inventory cap, and tracks
  cash/inventory/P&L exactly.
- **Adverse selection**: for every fill of the market maker's own resting quote, the simulator records
  the queue position and spread at the moment that quote was placed, then computes a markout-based
  cost once the post-fill mid-price path is known (positive = the price moved against the direction
  the MM just traded, i.e. it got picked off).

## Results

All figures below are from a single reference run: 10,000 independent sessions, 20,000 background
events each, base seed 1 (fully reproducible — see [Reproducing the results](#reproducing-the-results)).

### Market-maker P&L

![P&L histogram](results/pnl_histogram.png)

| | |
|---|---|
| Positive-P&L runs | **7,215 / 10,000 (72.2%)** |
| Mean P&L | 1.69 |
| Median P&L | 2.33 |
| Std dev | 3.97 |
| Min / Max | -22.23 / 10.77 |
| Mean fills / run | 450.3 |

The distribution is left-skewed, as expected for a spread-earning strategy with tail risk: most
sessions post a small, fairly consistent profit from captured spread, while a minority take a larger
loss when a regime-switching burst runs through the book faster than the market maker can requote.

### Adverse selection vs. queue position and spread

![Adverse selection by queue position](results/adverse_selection_by_queue.png)
![Adverse selection by spread quartile](results/adverse_selection_by_spread.png)

Adverse-selection cost per fill rises monotonically with queue position at placement (front-of-book
fills: 0.0027; 3rd-or-deeper: 0.0056) and is sharply higher in the widest-spread quartile (0.0051 vs.
~0.0034-0.0036 for the other three quartiles). Both patterns fall out of the same underlying
mechanism: reaching a deep queue position, and quoting a wide spread, both correlate with being active
during a volatility/regime burst — which is exactly when the market maker is most likely to get picked
off. See `for_me_readme.md` (not published — see below) for a longer discussion.

### Complexity

Median per-operation latency (nanoseconds) as resting book size grows, from 1,000 to 3,125,000
orders (7 repeated trials per checkpoint, see `bench/bench_main.cpp`):

| Book size | Insert | Cancel | Single-level market order |
|---:|---:|---:|---:|
| 1,000 | 397 | 349 | 83 |
| 5,000 | 369 | 338 | 81 |
| 25,000 | 219 | 235 | 39 |
| 125,000 | 539 | 739 | 120 |
| 625,000 | 764 | 1,155 | 162 |
| 3,125,000 | 653 | 1,227 | 113 |

Per-op cost grows slowly and in cache-hierarchy-driven steps rather than a smooth curve — expected
for a tree-backed structure, since asymptotic `O(log n)` comparison count doesn't translate into
constant per-comparison wall-clock time once the working set outgrows L2/L3 cache. A market order
that only needs to match the best price level (the common case) is markedly cheaper than an
insert/cancel, since it usually only decrements a quantity in place without touching the price-level
map at all.

## Building

Requires CMake ≥ 3.16 and a C++17 compiler. Catch2 v2 (header-only) must be available at
`<catch2/catch.hpp>` — on Debian/Ubuntu: `sudo apt install catch2`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

This produces three binaries in `build/`:

- `lob_sim` — the CLI simulator (single-run and batch modes, see below)
- `lob_tests` — the Catch2 test suite
- `lob_bench` — the standalone complexity benchmark

## Running

```sh
# One simulated session, human-readable summary:
./build/lob_sim --mode=single --seed=42

# Batch mode: many independent sessions in parallel, aggregate P&L + adverse-selection stats:
./build/lob_sim --mode=batch --runs=10000 --events=20000 \
    --out=results/batch_pnls.csv --fillcosts=results/fill_costs.csv

# Run all unit tests:
./build/lob_tests

# Run the complexity benchmark:
./build/lob_bench
```

Run `./build/lob_sim` with no arguments (or an invalid `--mode`) to print full CLI usage.

### Reproducing the results

The numbers and plots above come directly from:

```sh
./build/lob_sim --mode=batch --runs=10000 --events=20000 --seed=1 \
    --out=results/batch_pnls.csv --fillcosts=results/fill_costs.csv
python3 scripts/plot_results.py   # requires matplotlib, numpy
```

Every simulation is a pure function of its seed (verified by a determinism test in the suite), so
this reproduces the exact same figures bit-for-bit.

## Testing

36 test cases / 55k+ assertions across `tests/`, covering:

- order book mechanics: price-time priority, FIFO queueing, cancel/prune, partial fills
- matching engine: crossing, price-time priority sweeps, partial fills, market-order semantics
- the Poisson order-flow generator: interarrival statistics, event-type mix, the book-size-scaled
  cancellation rate, and the regime-switching mechanism
- the market maker: quoting formula, inventory skew, cash/inventory reconciliation, inventory limits
- end-to-end simulation: determinism, no-NaN/no-crash invariants, batch-runner thread-count invariance

```sh
cmake --build build -j && ./build/lob_tests
```

The suite also passes clean under AddressSanitizer + UndefinedBehaviorSanitizer and
ThreadSanitizer (the latter specifically exercising the parallel batch runner):

```sh
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DENABLE_SANITIZERS=ON
cmake --build build-asan -j && ./build-asan/lob_tests
```

## Project layout

```
include/        public headers (one per component)
src/            implementations + CLI entry point (main.cpp)
tests/          Catch2 unit tests
bench/          standalone complexity benchmark (not part of the test suite)
scripts/        plotting script for the README figures
results/        generated CSVs/plots (CSVs are gitignored; PNGs are committed)
```

## Known simplifications

This is a simulator built to answer a specific research question, not a production trading system.
Notable simplifications: no self-trade prevention, no order-book snapshot/replay of real exchange
data, the market maker's volatility estimate is a simple realized-return stdev rather than a proper
filter, and the regime-switching flow model is a stylized two-state overlay rather than a fitted
model of real informed trading. None of these affect the core LOB/matching-engine correctness claims,
which are covered directly by the test suite.
