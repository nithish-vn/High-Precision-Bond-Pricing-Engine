#include "elasticity/demand_model.hpp"
#include "io/csv.hpp"
#include "io/serializers.hpp"
#include "io/sha256.hpp"
#include "pricing/bond_pricer.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace bond;

void print_usage() {
    std::cerr << "Usage:\n"
              << "  bond_engine price --market <path> --bonds <path> [--demand <path>] --out <path> [--threads N]\n"
              << "  bond_engine bench --count <N> --threads <N> --seed <S>\n"
              << "  bond_engine sample --out-dir <dir>\n";
}

std::vector<io::CombinedBondOutput> run_parallel_pricing(
    const MarketData& market,
    const std::vector<BondSpec>& bonds,
    const std::optional<DemandModel>& demand_model,
    const std::vector<double>& shocks_bps,
    unsigned int num_threads,
    std::vector<double>* latencies_us = nullptr) {
    const size_t n = bonds.size();
    std::vector<io::CombinedBondOutput> results(n);
    if (latencies_us) {
        latencies_us->assign(n, 0.0);
    }

    if (n == 0) {
        return results;
    }

    unsigned int threads = std::max(1U, std::min<unsigned int>(num_threads, static_cast<unsigned int>(n)));
    if (threads == 1) {
        for (size_t i = 0; i < n; ++i) {
            auto t0 = std::chrono::steady_clock::now();
            results[i].pricing = price_bond(bonds[i], market);
            if (demand_model.has_value()) {
                results[i].elasticity = demand_model->evaluate_shocks(
                    results[i].pricing.clean_price_per_100.to_double(),
                    results[i].pricing.dirty_price_per_100.to_double(),
                    results[i].pricing.modified_duration,
                    results[i].pricing.convexity,
                    shocks_bps);
            }
            if (latencies_us) {
                auto t1 = std::chrono::steady_clock::now();
                (*latencies_us)[i] = std::chrono::duration<double, std::micro>(t1 - t0).count();
            }
        }
        return results;
    }

    std::atomic<size_t> next_idx{0};
    constexpr size_t kChunk = 64;
    std::vector<std::thread> pool;
    pool.reserve(threads);

    std::vector<std::string> errors(threads);

    for (unsigned int tid = 0; tid < threads; ++tid) {
        pool.emplace_back([&, tid]() {
            try {
                while (true) {
                    size_t start = next_idx.fetch_add(kChunk, std::memory_order_relaxed);
                    if (start >= n) break;
                    size_t end = std::min(n, start + kChunk);
                    for (size_t i = start; i < end; ++i) {
                        auto t0 = std::chrono::steady_clock::now();
                        results[i].pricing = price_bond(bonds[i], market);
                        if (demand_model.has_value()) {
                            results[i].elasticity = demand_model->evaluate_shocks(
                                results[i].pricing.clean_price_per_100.to_double(),
                                results[i].pricing.dirty_price_per_100.to_double(),
                                results[i].pricing.modified_duration,
                                results[i].pricing.convexity,
                                shocks_bps);
                        }
                        if (latencies_us) {
                            auto t1 = std::chrono::steady_clock::now();
                            (*latencies_us)[i] = std::chrono::duration<double, std::micro>(t1 - t0).count();
                        }
                    }
                }
            } catch (const std::exception& ex) {
                errors[tid] = ex.what();
            }
        });
    }

    for (auto& t : pool) {
        t.join();
    }
    for (const auto& err : errors) {
        if (!err.empty()) {
            throw std::runtime_error(err);
        }
    }
    return results;
}

int cmd_price(int argc, char** argv) {
    std::string market_path;
    std::string bonds_path;
    std::string demand_path;
    std::string out_path;
    unsigned int threads = std::max(1U, std::thread::hardware_concurrency());

    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--market" && i + 1 < argc) market_path = argv[++i];
        else if (arg == "--bonds" && i + 1 < argc) bonds_path = argv[++i];
        else if (arg == "--demand" && i + 1 < argc) demand_path = argv[++i];
        else if (arg == "--out" && i + 1 < argc) out_path = argv[++i];
        else if (arg == "--threads" && i + 1 < argc) threads = static_cast<unsigned int>(std::stoul(argv[++i]));
        else {
            std::cerr << "Unknown or incomplete option: " << arg << "\n";
            return 2;
        }
    }

    if (market_path.empty() || bonds_path.empty() || out_path.empty()) {
        print_usage();
        return 2;
    }

    MarketData market = io::parse_market_json(io::read_text_file(market_path));
    std::vector<BondSpec> bonds = io::parse_bonds_json(io::read_text_file(bonds_path));

    std::optional<DemandModel> demand_model;
    std::vector<double> shocks_bps;
    if (!demand_path.empty()) {
        DemandSpec dspec = io::parse_demand_json(io::read_text_file(demand_path));
        shocks_bps = dspec.yield_shocks_bps;
        demand_model.emplace(dspec);
    }

    auto results = run_parallel_pricing(market, bonds, demand_model, shocks_bps, threads);
    std::string json_out = io::serialize_results_json(results);
    io::write_text_file(out_path, json_out);
    return 0;
}

int cmd_bench(int argc, char** argv) {
    size_t count = 100000;
    unsigned int threads = std::max(1U, std::thread::hardware_concurrency());
    uint64_t seed = 42;

    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--count" && i + 1 < argc) count = std::stoull(argv[++i]);
        else if (arg == "--threads" && i + 1 < argc) threads = static_cast<unsigned int>(std::stoul(argv[++i]));
        else if (arg == "--seed" && i + 1 < argc) seed = std::stoull(argv[++i]);
        else {
            std::cerr << "Unknown or incomplete option: " << arg << "\n";
            return 2;
        }
    }

    MarketData market;
    market.as_of_date = CivilDate{2026, 6, 15};
    market.calendars.emplace("IN_MUMBAI", Calendar({6, 7}, {CivilDate{2026, 8, 15}, CivilDate{2026, 10, 2}}));
    market.zero_curves.emplace("INR_GSEC", ZeroCurve("INR_GSEC", market.as_of_date, {
        {CivilDate{2026, 6, 15}, 1.0},
        {CivilDate{2027, 6, 15}, 0.9350},
        {CivilDate{2031, 6, 15}, 0.7150},
        {CivilDate{2036, 6, 15}, 0.5020},
        {CivilDate{2046, 6, 15}, 0.2510}
    }));

    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<int> tenor_dist(2, 15);
    std::uniform_int_distribution<int> coupon_bps_dist(550, 950);
    std::uniform_int_distribution<int> quote_type_dist(0, 2);
    std::uniform_int_distribution<int> freq_choice_dist(0, 2);
    const int freqs[3] = {1, 2, 4};

    std::vector<BondSpec> batch;
    batch.reserve(count);

    for (size_t i = 0; i < count; ++i) {
        BondSpec b;
        b.bond_id = "BENCH_" + std::to_string(i);
        b.face_value = Decimal12::from_int(1000);
        b.issue_date = CivilDate{2024, 1, 15};
        b.dated_date = CivilDate{2024, 1, 15};
        int yrs = tenor_dist(rng);
        b.maturity_date = CivilDate{2024 + yrs, 1, 15};
        b.settlement_lag_days = 1;
        b.calendar_name = "IN_MUMBAI";
        b.bdc = BusinessDayConvention::ModifiedFollowing;
        b.day_count = DayCountConvention::ACT_ACT_ICMA;
        b.frequency = freqs[freq_choice_dist(rng)];
        b.stub_rule = StubRule::ShortFront;
        b.eom = false;
        b.ex_dividend_days = 0;

        int c_bps = coupon_bps_dist(rng);
        b.coupon_schedule.push_back({b.dated_date, Decimal12::from_int(c_bps) / Decimal12::from_int(10000)});

        int qt = quote_type_dist(rng);
        if (qt == 0) {
            b.quote.type = QuoteType::Ytm;
            b.quote.value = Decimal12::from_int(c_bps + 25) / Decimal12::from_int(10000);
            b.quote.curve_id = "INR_GSEC";
        } else if (qt == 1) {
            b.quote.type = QuoteType::CleanPrice;
            b.quote.value = Decimal12::parse("99.25");
            b.quote.curve_id = "INR_GSEC";
        } else {
            b.quote.type = QuoteType::Curve;
            b.quote.curve_id = "INR_GSEC";
        }
        batch.push_back(std::move(b));
    }

    std::vector<double> latencies_us;
    auto t0 = std::chrono::steady_clock::now();
    auto results = run_parallel_pricing(market, batch, std::nullopt, {}, threads, &latencies_us);
    auto t1 = std::chrono::steady_clock::now();

    double elapsed_sec = std::chrono::duration<double>(t1 - t0).count();
    double bonds_per_sec = static_cast<double>(count) / elapsed_sec;

    std::sort(latencies_us.begin(), latencies_us.end());
    auto pct = [&](double p) -> double {
        if (latencies_us.empty()) return 0.0;
        size_t idx = static_cast<size_t>(p * static_cast<double>(latencies_us.size() - 1));
        return latencies_us[idx];
    };

    std::cout << "Benchmark Results (seed=" << seed << ", count=" << count << ", threads=" << threads << "):\n"
              << "  elapsed_sec   : " << elapsed_sec << "\n"
              << "  throughput    : " << static_cast<uint64_t>(bonds_per_sec) << " bonds/sec\n"
              << "  p50_latency_us: " << pct(0.50) << "\n"
              << "  p95_latency_us: " << pct(0.95) << "\n"
              << "  p99_latency_us: " << pct(0.99) << "\n"
              << "  sample_ytm[0] : " << results[0].pricing.ytm << "\n";
    return 0;
}

int cmd_sample(int argc, char** argv) {
    std::string out_dir = "data";
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--out-dir" && i + 1 < argc) out_dir = argv[++i];
        else {
            std::cerr << "Unknown or incomplete option: " << arg << "\n";
            return 2;
        }
    }

    std::filesystem::create_directories(out_dir);

    const std::string market_json = R"({
  "as_of_date": "2026-06-15",
  "calendars": {
    "IN_MUMBAI": {
      "weekend_days": [6, 7],
      "holidays": ["2026-01-26", "2026-08-15", "2026-10-02", "2026-12-25"]
    },
    "US_NYC": {
      "weekend_days": [6, 7],
      "holidays": ["2026-01-01", "2026-07-04", "2026-11-26", "2026-12-25"]
    }
  },
  "zero_curves": {
    "INR_GSEC": [
      { "date": "2026-06-15", "discount_factor": 1.000000000000 },
      { "date": "2026-12-15", "discount_factor": 0.967500000000 },
      { "date": "2027-06-15", "discount_factor": 0.935500000000 },
      { "date": "2029-06-15", "discount_factor": 0.818000000000 },
      { "date": "2031-06-15", "discount_factor": 0.713000000000 },
      { "date": "2036-06-15", "discount_factor": 0.502000000000 }
    ],
    "USD_TREASURY": [
      { "date": "2026-06-15", "discount_factor": 1.000000000000 },
      { "date": "2027-06-15", "discount_factor": 0.956000000000 },
      { "date": "2031-06-15", "discount_factor": 0.798000000000 },
      { "date": "2036-06-15", "discount_factor": 0.631000000000 }
    ]
  }
}
)";

    const std::string bonds_json = R"([
  {
    "bond_id": "IN0020240019_GSEC_726",
    "face_value": "1000.00",
    "issue_date": "2024-01-15",
    "dated_date": "2024-01-15",
    "maturity_date": "2034-01-15",
    "settlement_lag_days": 1,
    "calendar": "IN_MUMBAI",
    "business_day_convention": "ModifiedFollowing",
    "day_count": "ACT/ACT_ICMA",
    "frequency": 2,
    "stub_rule": "ShortFront",
    "eom": false,
    "ex_dividend_days": 0,
    "coupon_schedule": [
      { "effective_from": "2024-01-15", "annual_rate": "0.0726" }
    ],
    "quote": { "type": "ytm", "value": "0.0695", "curve_id": "INR_GSEC" }
  },
  {
    "bond_id": "YUBI_CORP_STEPUP_2031",
    "face_value": "1000.00",
    "issue_date": "2025-03-31",
    "dated_date": "2025-03-31",
    "maturity_date": "2031-03-31",
    "settlement_lag_days": 2,
    "calendar": "IN_MUMBAI",
    "business_day_convention": "ModifiedFollowing",
    "day_count": "30/360_US",
    "frequency": 2,
    "stub_rule": "None",
    "eom": true,
    "ex_dividend_days": 5,
    "coupon_schedule": [
      { "effective_from": "2025-03-31", "annual_rate": "0.0780" },
      { "effective_from": "2028-03-31", "annual_rate": "0.0840" }
    ],
    "call_schedule": [
      { "date": "2029-03-31", "call_price": "101.00" }
    ],
    "quote": { "type": "clean_price", "value": "102.35", "curve_id": "INR_GSEC" }
  },
  {
    "bond_id": "INFRA_AMORT_2030",
    "face_value": "1000.00",
    "issue_date": "2025-06-15",
    "dated_date": "2025-06-15",
    "maturity_date": "2030-06-15",
    "settlement_lag_days": 1,
    "calendar": "IN_MUMBAI",
    "business_day_convention": "Following",
    "day_count": "ACT/365F",
    "frequency": 4,
    "stub_rule": "ShortBack",
    "eom": false,
    "ex_dividend_days": 0,
    "coupon_schedule": [
      { "effective_from": "2025-06-15", "annual_rate": "0.0815" }
    ],
    "amortization_schedule": [
      { "date": "2027-06-15", "principal_paid": "250.00" },
      { "date": "2028-06-15", "principal_paid": "250.00" },
      { "date": "2029-06-15", "principal_paid": "250.00" },
      { "date": "2030-06-15", "principal_paid": "250.00" }
    ],
    "quote": { "type": "curve", "curve_id": "INR_GSEC" }
  },
  {
    "bond_id": "ZERO_COUPON_UST_2030",
    "face_value": "1000.00",
    "issue_date": "2025-06-15",
    "dated_date": "2025-06-15",
    "maturity_date": "2030-06-15",
    "settlement_lag_days": 1,
    "calendar": "US_NYC",
    "business_day_convention": "ModifiedFollowing",
    "day_count": "ACT/ACT_ISDA",
    "frequency": 0,
    "stub_rule": "None",
    "eom": false,
    "ex_dividend_days": 0,
    "coupon_schedule": [],
    "quote": { "type": "clean_price", "value": "82.45", "curve_id": "USD_TREASURY" }
  }
]
)";

    const std::string demand_json = R"({
  "model": "logistic",
  "observations": [
    { "clean_price": 97.50, "quantity": 1820000.0 },
    { "clean_price": 99.50, "quantity": 1480000.0 },
    { "clean_price": 101.00, "quantity": 1150000.0 },
    { "clean_price": 102.50, "quantity": 830000.0 },
    { "clean_price": 104.00, "quantity": 560000.0 }
  ],
  "yield_shocks_bps": [-50, -25, -10, 10, 25, 50]
}
)";

    const std::string csv_snapshot = io::dump_csv({
        {"clean_price", "quantity"},
        {"97.50", "1820000.0"},
        {"99.50", "1480000.0"},
        {"101.00", "1150000.0"},
        {"102.50", "830000.0"},
        {"104.00", "560000.0"}
    });

    io::write_text_file(out_dir + "/market.json", market_json);
    io::write_text_file(out_dir + "/bonds.json", bonds_json);
    io::write_text_file(out_dir + "/demand.json", demand_json);
    io::write_text_file(out_dir + "/quote_volume_snapshot.csv", csv_snapshot);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            print_usage();
            return 2;
        }
        std::string cmd = argv[1];
        if (cmd == "--help" || cmd == "-h") {
            print_usage();
            return 0;
        }
        if (cmd == "price") return cmd_price(argc, argv);
        if (cmd == "bench") return cmd_bench(argc, argv);
        if (cmd == "sample") return cmd_sample(argc, argv);

        std::cerr << "Unknown subcommand: " << cmd << "\n";
        print_usage();
        return 2;
    } catch (const std::exception& ex) {
        std::cerr << "ERROR: " << ex.what() << "\n";
        return 1;
    }
}
