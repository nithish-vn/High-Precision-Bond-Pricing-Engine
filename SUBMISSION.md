# Submission — Problem 1: High-Precision Bond Pricing Engine

- **Candidate Name:** Beeram Nithish Reddy
- **Institution & Roll Identifier:** VIT-AP University, Amaravati | Roll No: `[INSERT_ROLL_NUMBER]`
- **Target Commit Hash:** `[INSERT_COMMIT_HASH]`
- **Toolchain:** `g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`, `cmake version 3.28.3`, Ninja, `ubuntu:24.04`
- **Compiler Flags:** `-std=c++20 -O3 -Wall -Wextra -Wpedantic -Werror` (no `-ffast-math`)

---

## 1. Problem Definition
Build a deterministic, zero-dependency C++20 bond pricing, risk analytics, and demand-elasticity engine capable of valuing fixed, step-up, zero-coupon, amortizing, and callable bonds across six day-count conventions, business-day calendars, ex-dividend windows, log-linear zero curves, and yield-shock demand models.

## 2. Architecture & Design
The codebase separates domain math from I/O under `src/`:
- `decimal/`: `Decimal12` fixed-point arithmetic (`__int128` at $10^{12}$ scale) with overflow-checked operations, `HalfEven` rounding, and exact string parsing/formatting.
- `calendar/`: Howard Hinnant's `days_from_civil` / `civil_from_days` algorithms, leap-year/EOM clamping, and `add_business_days`.
- `daycount/`: Pure rational day-count calculations for `ACT/360`, `ACT/365F`, `ACT/ACT_ISDA`, `ACT/ACT_ICMA` (including long-stub quasi-coupon splitting), `30/360_US`, and `30E/360`.
- `schedule/`: Backward/forward stub generation (`ShortFront`, `LongFront`, `ShortBack`, `LongBack`), unadjusted accrual periods, rolled payment dates, amortization validation, and ex-dividend cutoffs.
- `curve/` & `pricing/`: Log-linear discount-factor interpolation re-anchored to `settlement_date`, safeguarded Newton-Raphson + bisection for YTM/Z-spread, yield-to-worst across call dates, and analytic Macaulay/modified duration, convexity, and `DV01`.
- `elasticity/`: OLS log-log fit for `constant_elasticity` and damped Gauss-Newton fit for `logistic`, propagating yield shocks with extrapolation flags.
- `io/`: Custom strict JSON/CSV parsers, serializers, and SHA-256 hashing with zero external dependencies.

## 3. Mathematical & Numerical Rigor
Monetary quantities (`face_value`, coupons, remaining notional, accrued interest, clean/dirty prices) remain in `Decimal12` so `dirty == clean + accrued` holds exactly. `Decimal12::operator/` splits 256-bit products into 64-bit limbs and executes binary long division to avoid `__int128` overflow. Root-finding terminates only when $|\Delta y| < 10^{-12}$ and $|f(y)| < 10^{-10}$, falling back to bisection whenever Newton leaves the bracket or fails to halve $|f|$.

## 4. Determinism & Concurrency
`run_parallel_pricing` partitions bonds across a fixed `std::thread` pool using an atomic chunk index (`kChunk = 64`) over immutable `MarketData`, `BondSpec`, and `DemandModel` inputs. Each worker writes exclusively to pre-allocated `results[i]` slots with no locks or shared mutable state, guaranteeing identical output bytes and SHA-256 digests across `--threads 1` and `--threads 8`.

## 5. Verification & Test Coverage
`ctest` runs `bond_engine_tests` (`tests/test_main.cpp`) covering:
1. `Decimal12` accounting identity across all 6 day-count conventions.
2. YTM round-trip parity within $10^{-9}$ for low, par, high, zero, and step-up coupons.
3. Leap-year and year-straddling `ACT/ACT_ISDA` edge cases (`2024-02-29`, `2100-02-28`).
4. EOM and business-day roll rules (`Following`, `ModifiedFollowing`, `Preceding`).
5. Settlement boundary and negative accrued interest inside `ex_dividend_days`.
6. Adversarial bonds: negative yield (`-0.5%`), 5-day short stub, 8-month long stub, invalid amortization rejection, and callable bond `worst_workout_date` switching.
7. Elasticity sign ($E_d < 0$), finite-difference `dq_dp` parity, and extrapolation flagging.
8. SHA-256 determinism across 1-thread and multi-thread runs.

## 6. Performance & Benchmark Results
Measured on `Intel(R) Core(TM) i5-8350U CPU @ 1.70GHz` (8 logical cores) via `make bench COUNT=100000`:
- **1 thread (`seed=42`):** `2.27489 s`, `43,958 bonds/sec`, `p50 = 12.69 us`, `p95 = 76.242 us`, `p99 = 132.803 us`.
- **8 threads (`seed=42`):** `0.762775 s`, `131,100 bonds/sec`, `p50 = 29.846 us`, `p95 = 148.327 us`, `p99 = 283.935 us`.

## 7. Assumptions & Limitations
- Z-spread defaults to continuous compounding.
- Accrual dates are unadjusted while payment dates follow `business_day_convention`.
- `call_schedule` prices are interpreted as clean price per 100 par.

## 8. AI Assistance Audit Log
AI assistance was used for build verification, compiler-warning remediation, and documentation formatting. During verification under GCC 13.3.0 with `-Wpedantic -Werror`, we caught and fixed:
1. `__int128` pedantic errors in `decimal12.hpp`/`decimal12.cpp` (resolved via `__extension__` aliases) and a dead `carry` variable in `Decimal12::operator/`.
2. `-Werror=dangling-reference` in `serializers.cpp` on `require_field` (resolved by accepting `std::string_view` parameters).
3. Preprocessor comma-splitting in `tests/test_main.cpp` `CHECK(...)` macro for `CivilDate{...}` literals, and an absolute `1e-6` tolerance on `dq_dp` at $Q \approx 1.18 \times 10^6$ (`diff = 7.98612e-06` due to IEEE-754 cancellation), updated to relative tolerance `1e-6 * max(1.0, |dq_dp|)`.
