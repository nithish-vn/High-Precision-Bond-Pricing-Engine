# High-Precision Bond Pricing Engine

**Candidate:** Beeram Nithish Reddy  
**Institution:** VIT-AP University, Amaravati  
**Challenge:** Yubi Engineering Campus Challenge — Problem 1  

A zero-dependency C++20 fixed-income pricing, risk, and demand-elasticity engine built for deterministic, IEEE-754–compliant batch valuation.

---

## Architecture

```
  market.json ─┐
  bonds.json  ─┼─► [ src/io (Strict JSON/CSV) ]
  demand.json ─┘               │
                               ▼
                 [ Immutable Batch Context ]
                  ├── MarketData (Calendars, Log-Linear Zero Curves)
                  ├── BondSpec[] (Schedules, Coupons, Amortization, Calls)
                  └── DemandModel (Constant Elasticity / Logistic NLS)
                               │
           ┌───────────────────┼───────────────────┐
           ▼                   ▼                   ▼
     Worker Thread 0     Worker Thread 1  ...  Worker Thread N-1
     (Pre-allocated results[i] slots — zero locks, zero shared mutable state)
           │                   │                   │
           └───────────────────┼───────────────────┘
                               ▼
       ┌───────────────────────────────────────────────┐
       │ Per-Bond Core Pipeline                        │
       │  • src/decimal    (__int128 @ 10^12, HalfEven)│
       │  • src/calendar   (Hinnant civil date & BDC)  │
       │  • src/daycount   (6 exact rational daycounts)│
       │  • src/schedule   (Stubs, EOM, Ex-Dividend)   │
       │  • src/curve      (Log-linear DF interpolation)│
       │  • src/pricing    (YTM, YTW, Z-spread, DV01)  │
       │  • src/elasticity (dq/dp, Ed, yield shocks)   │
       └───────────────────────────────────────────────┘
                               │
                               ▼
                         results.json
```

---

## Toolchain & Build Environment

- **Language:** C++20 (`-O3 -Wall -Wextra -Wpedantic -Werror`, no `-ffast-math`)
- **Compiler:** `g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`
- **Build System:** `cmake version 3.28.3` + Ninja (fallback to Unix Makefiles)
- **Container Base:** `ubuntu:24.04` (pinned release tag in `Dockerfile`)
- **External Dependencies:** None (custom JSON, CSV, and SHA-256 in `src/io/`)

---

## Quick Start

Run the full build, generate sample data in `data/`, and execute batch pricing:

```bash
make run
```

Other targets:
- `make build` — Configure and build `bond_engine` and `bond_tests` in `build/`
- `make test` — Run the `ctest` suite (`bond_engine_tests`)
- `make bench COUNT=100000` — Run single-thread and multi-thread throughput/latency benchmarks
- `make clean` — Remove `build/`

---

## CLI Usage

```text
bond_engine price --market <path> --bonds <path> [--demand <path>] --out <path> [--threads N]
bond_engine bench --count <N> --threads <N> --seed <S>
bond_engine sample --out-dir <dir>
```

---

## Key Assumptions

1. **Z-Spread Compounding:** Defaults to continuous compounding ($\sum_i \text{CF}_i \cdot \text{DF}(t_i) \cdot e^{-z t_i} = P_{\text{dirty}}$).
2. **Accrual vs. Payment Dates:** Accrual period boundaries are unadjusted by default; payment dates are rolled using the bond's `business_day_convention`.
3. **30/360 US:** Applies standard Bond Basis day-31 and February EOM clamping rules when `eom` is enabled.
4. **Ex-Dividend Window:** When `settlement_date` falls in `[ex_div_cutoff, payment_date)`, the upcoming coupon is excluded from buyer cash flows, producing negative `accrued_interest`.
5. **Determinism:** Multi-threaded pricing uses a lock-free chunked work-stealing index over immutable inputs, writing into pre-allocated `results[i]` slots so `--threads 1` and `--threads N` produce byte-identical outputs.
