# orderbook-mm

A low-latency **limit order book** in C++17, verified against a simple reference implementation. On top of it is a **market-making simulator** that tests inventory skew and a toxicity filter against informed order flow.

Built by Sriya Gurrawar (MSc Cloud Computing, University of East London) for my Optiver Software Engineer Internship application.

## 1. Order book (`include/ob/order_book.hpp`, `src/order_book.cpp`)

- **Matching:** price-time priority, with limit, market, cancel and reduce-in-place orders. Reducing an order keeps its queue position; increasing one is refused, because that would have to lose priority.
- **Price levels:** a flat array indexed by integer tick, so there is no tree or hashing on the hot path.
- **Orders:** kept in a preallocated pool, with a free list to reuse slots. Nothing is allocated after warm-up.
- **Queues:** each price level is an intrusive doubly linked FIFO, so **cancel is O(1)**.
- **Best bid and ask:** cached, and re-scanned only when the best level empties.

### Correctness

`tests/tests.cpp` runs unit tests, plus a **randomised differential test**. It plays the same **1,000,000 random operations** (5 seeds × 200k, about 500k fills) into both this book and a deliberately simple `std::map` + `std::list` reference book. It then compares, step by step:
- every fill: maker, price and quantity, in order;
- best bid and best ask;
- order count;
- depth at the 5 levels on either side of the touch.

**Result: 0 mismatches. 26/26 checks pass.**

To check the test itself, I planted an off-by-one bug in the fill quantity. The differential test caught it, with **14,237 mismatches** on one seed.

### Performance (`bench/bench.cpp`, `docs/bench.json`)

The benchmark uses 3 million operations of synthetic flow (55% limit, 10% market, 30% cancel, 5% reduce) on a single core of a cloud VM.

| | Fast book | Reference book |
|---|---|---|
| Throughput | **46.7 M ops/s** | 4.1 M ops/s (11.5× slower) |

| Per-op latency (ns) | p50 | p99 | p99.9 |
|---|---|---|---|
| limit | 42 | 265 | 399 |
| market | 57 | 296 | 435 |
| cancel | 64 | 357 | 451 |
| reduce | 66 | 359 | 450 |

The latency figures include about 20 ns of `steady_clock` overhead per sample, so they are upper bounds. A shared cloud VM is noisy, and a pinned core with `rdtsc` timing would give tighter tails.

## 2. Market-making simulator (`src/mm_sim.cpp`, `docs/mm_results.json`)

- **Fair value:** a hidden price follows a random walk.
- **Background traders:** post and cancel limit orders around the fair value.
- **Market orders:** 30% are **informed**. They trade in the direction of the fair value's next 10 moves.
- **Our market maker:** quotes 2 lots on each side, re-quotes every 5 events, and has an inventory limit of ±50.
- **Metrics:**
  - PnL is marked to fair value at the end.
  - Markout is the fair value 50 events after each of our fills, minus the fill price, signed in our direction.

The results below are averaged over 10 seeds, with 200k events per seed, and every strategy sees the same flow:

| Strategy | PnL (mean ± sd) | Inventory RMS | Fills | Markout / fill (ticks) |
|---|---|---|---|---|
| naive: symmetric quotes | 3,435 ± 1,321 | 44.9 | 6,232 | 0.48 |
| inventory skew 0.1 tick/lot | 5,137 ± 986 | 12.5 | 5,789 | 0.69 |
| inventory skew 0.3 tick/lot | 6,880 ± 932 | **5.4** | 5,574 | 0.93 |
| toxicity filter only | 6,249 ± 1,316 | 43.3 | 4,674 | 0.96 |
| **skew 0.3 + toxicity filter** | **8,403 ± 1,367** | 5.2 | 4,533 | **1.31** |

**What it shows:**
- **Naive quoting** gets pushed to its inventory limit and stays there (RMS 44.9 out of a maximum of 50).
- **Inventory skew** cuts inventory risk 8× and roughly doubles PnL.
- **The toxicity filter** widens the spread when recent market orders are one-sided. It trades about 25% less, but each trade is worth about twice as much, because it avoids the informed flow.
- **Together:** the two effects add up. PnL is 2.4× the naive baseline, which is several standard errors apart over 10 seeds.

**Limitations:**
- The flow is synthetic and has a single queue.
- There is no latency, so our quotes are never sniped before we can cancel them.
- There are no fees or rebates, and no queue position modelling for our re-quotes.
- Markout is positive for every strategy, so this setup understates adverse selection.
- The next steps would be adding latency between our cancels and the market, and replaying real L3 data.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
./build/tests      # unit + 1M-op differential test
./build/bench      # throughput and latency JSON
./build/mm_sim     # market-making comparison JSON
```

CI builds and runs the tests on every push.
