#include "calendar/calendar.hpp"
#include "calendar/civil_date.hpp"
#include "curve/zero_curve.hpp"
#include "daycount/daycount.hpp"
#include "decimal/decimal12.hpp"
#include "elasticity/demand_model.hpp"
#include "io/serializers.hpp"
#include "io/sha256.hpp"
#include "pricing/bond_pricer.hpp"
#include "schedule/schedule.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace bond;

namespace {

int g_failures = 0;

#define CHECK(...)                                                                                 \
    do {                                                                                           \
        if (!(__VA_ARGS__)) {                                                                      \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: " << #__VA_ARGS__ << "\n"; \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (false)

#define CHECK_NEAR(a, b, tol)                                                                      \
    do {                                                                                           \
        double _a = (a);                                                                           \
        double _b = (b);                                                                           \
        if (std::abs(_a - _b) > (tol)) {                                                           \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: " << #a << " (" << _a      \
                      << ") != " << #b << " (" << _b << "), diff=" << std::abs(_a - _b) << "\n";   \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (false)

#define CHECK_THROWS(expr)                                                                         \
    do {                                                                                           \
        bool threw = false;                                                                        \
        try {                                                                                      \
            expr;                                                                                  \
        } catch (const std::exception&) {                                                          \
            threw = true;                                                                          \
        }                                                                                          \
        if (!threw) {                                                                              \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: expected throw: " #expr "\n"; \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (false)

MarketData make_test_market(CivilDate as_of) {
    MarketData m;
    m.as_of_date = as_of;
    m.calendars.emplace("TARGET", Calendar({6, 7}, {}));
    m.zero_curves.emplace("TEST_CURVE", ZeroCurve("TEST_CURVE", as_of, {
        {as_of, 1.0},
        {as_of.add_months(12, false), 0.94},
        {as_of.add_months(60, false), 0.74},
        {as_of.add_months(120, false), 0.55}
    }));
    return m;
}

BondSpec make_base_bond(DayCountConvention dc, QuoteType qt, const std::string& qval) {
    BondSpec b;
    b.bond_id = "TEST_BOND";
    b.face_value = Decimal12::from_int(1000);
    b.issue_date = CivilDate{2024, 1, 15};
    b.dated_date = CivilDate{2024, 1, 15};
    b.maturity_date = CivilDate{2029, 1, 15};
    b.settlement_lag_days = 1;
    b.calendar_name = "TARGET";
    b.bdc = BusinessDayConvention::ModifiedFollowing;
    b.day_count = dc;
    b.frequency = 2;
    b.stub_rule = StubRule::ShortFront;
    b.eom = false;
    b.ex_dividend_days = 0;
    b.coupon_schedule.push_back({b.dated_date, Decimal12::parse("0.0750")});
    b.quote.type = qt;
    b.quote.value = Decimal12::parse(qval);
    b.quote.curve_id = "TEST_CURVE";
    return b;
}

void test_decimal12() {
    Decimal12 a = Decimal12::parse("1234567890.123456789012");
    Decimal12 b = Decimal12::parse("2.500000000000");
    Decimal12 prod = a * b;
    CHECK(prod == Decimal12::parse("3086419725.308641972530"));

    // Banker's rounding (HalfEven)
    CHECK(Decimal12::parse("1.005").round(2) == Decimal12::parse("1.00"));
    CHECK(Decimal12::parse("1.015").round(2) == Decimal12::parse("1.02"));
    CHECK(Decimal12::parse("1.025").round(2) == Decimal12::parse("1.02"));
    CHECK(Decimal12::parse("1.035").round(2) == Decimal12::parse("1.04"));

    // Large division without overflow
    Decimal12 big = Decimal12::parse("100000000000000000.0"); // 10^17
    Decimal12 div = big / Decimal12::parse("4.0");
    CHECK(div == Decimal12::parse("25000000000000000.0"));
}

// 1. Accounting identity across all 6 day-count conventions
void test_accounting_identity() {
    MarketData m = make_test_market(CivilDate{2026, 4, 10});
    const DayCountConvention dcs[6] = {
        DayCountConvention::ACT_360,
        DayCountConvention::ACT_365F,
        DayCountConvention::ACT_ACT_ISDA,
        DayCountConvention::ACT_ACT_ICMA,
        DayCountConvention::THIRTY_360_US,
        DayCountConvention::THIRTY_E_360
    };
    for (auto dc : dcs) {
        for (auto qt : {QuoteType::CleanPrice, QuoteType::Ytm, QuoteType::Curve}) {
            std::string qv = (qt == QuoteType::CleanPrice) ? "98.75" : "0.0725";
            BondSpec b = make_base_bond(dc, qt, qv);
            auto res = price_bond(b, m);
            CHECK(res.dirty_price == res.clean_price + res.accrued_interest);
            CHECK(res.dirty_price_per_100 == res.clean_price_per_100 + res.accrued_interest_per_100);
        }
    }
}

// 2. Round-trip parity: price(ytm(P)) matches P within 1e-9
void test_round_trip_parity() {
    MarketData m = make_test_market(CivilDate{2026, 4, 10});
    const char* prices[] = {"75.25", "100.00", "118.40"};
    for (const char* p : prices) {
        BondSpec b = make_base_bond(DayCountConvention::ACT_ACT_ICMA, QuoteType::CleanPrice, p);
        auto res = price_bond(b, m);
        auto sched = generate_schedule(b, m.as_of_date, m.calendars.at("TARGET"));
        double pv_back = pv_from_ytm(b, sched, res.ytm);
        CHECK_NEAR(pv_back, res.dirty_price.to_double(), 1e-9);
    }

    // Zero-coupon round-trip
    BondSpec zc = make_base_bond(DayCountConvention::ACT_ACT_ISDA, QuoteType::CleanPrice, "78.50");
    zc.frequency = 0;
    zc.coupon_schedule.clear();
    zc.stub_rule = StubRule::None;
    auto zres = price_bond(zc, m);
    auto zsched = generate_schedule(zc, m.as_of_date, m.calendars.at("TARGET"));
    CHECK_NEAR(pv_from_ytm(zc, zsched, zres.ytm), zres.dirty_price.to_double(), 1e-9);

    // Step-up coupon round-trip
    BondSpec su = make_base_bond(DayCountConvention::ACT_365F, QuoteType::CleanPrice, "101.20");
    su.coupon_schedule.push_back({CivilDate{2027, 1, 15}, Decimal12::parse("0.0900")});
    auto sres = price_bond(su, m);
    auto ssched = generate_schedule(su, m.as_of_date, m.calendars.at("TARGET"));
    CHECK_NEAR(pv_from_ytm(su, ssched, sres.ytm), sres.dirty_price.to_double(), 1e-9);
}

// 3. Calendar & leap-year torture cases
void test_calendar_leap_and_isda() {
    CHECK(CivilDate::is_leap_year(2024));
    CHECK(CivilDate::is_leap_year(2028));
    CHECK(CivilDate::is_leap_year(2000));
    CHECK(!CivilDate::is_leap_year(2100));

    CivilDate d2024 = CivilDate::parse("2024-02-29");
    CivilDate d2028 = CivilDate::parse("2028-02-29");
    CivilDate d2000 = CivilDate::parse("2000-02-29");
    CivilDate d2100 = CivilDate::parse("2100-02-28");
    CHECK(d2024.is_eom());
    CHECK(d2028.is_eom());
    CHECK(d2000.is_eom());
    CHECK(d2100.is_eom());
    CHECK_THROWS(CivilDate::parse("2100-02-29"));

    // Civil round-trip
    for (int32_t d = -20000; d <= 50000; d += 137) {
        CivilDate cd = CivilDate::from_days(d);
        CHECK(cd.to_days() == d);
    }

    // Year-straddling ACT/ACT_ISDA: 2024-07-01 (leap: 366) to 2025-07-01 (non-leap: 365)
    auto res = year_fraction(DayCountConvention::ACT_ACT_ISDA,
                             CivilDate{2024, 7, 1}, CivilDate{2025, 7, 1});
    CHECK(res.segments.size() == 2);
    CHECK(res.segments[0].num == 184 && res.segments[0].den == 366);
    CHECK(res.segments[1].num == 181 && res.segments[1].den == 365);
}

// 4. EOM & roll rules: Jan 31 -> Feb 28/29 -> Mar 31
void test_eom_and_roll_rules() {
    CivilDate jan31{2024, 1, 31};
    CivilDate feb29 = jan31.add_months(1, true);
    CivilDate mar31 = feb29.add_months(1, true);
    CHECK(feb29 == CivilDate{2024, 2, 29});
    CHECK(mar31 == CivilDate{2024, 3, 31});

    CivilDate jan31_25{2025, 1, 31};
    CivilDate feb28_25 = jan31_25.add_months(1, true);
    CivilDate mar31_25 = feb28_25.add_months(1, true);
    CHECK(feb28_25 == CivilDate{2025, 2, 28});
    CHECK(mar31_25 == CivilDate{2025, 3, 31});

    Calendar cal({6, 7}, {});
    // 2026-01-31 is Saturday -> Following: 2026-02-02, ModifiedFollowing: 2026-01-30, Preceding: 2026-01-30
    CivilDate sat_eom{2026, 1, 31};
    CHECK(cal.roll(sat_eom, BusinessDayConvention::Following) == CivilDate{2026, 2, 2});
    CHECK(cal.roll(sat_eom, BusinessDayConvention::ModifiedFollowing) == CivilDate{2026, 1, 30});
    CHECK(cal.roll(sat_eom, BusinessDayConvention::Preceding) == CivilDate{2026, 1, 30});
}

// 5. Settlement boundaries: on coupon date, T-1, T+1, and inside ex_dividend_days
void test_settlement_boundaries() {
    Calendar cal({6, 7}, {});
    BondSpec b = make_base_bond(DayCountConvention::ACT_365F, QuoteType::CleanPrice, "100.00");
    b.settlement_lag_days = 0;
    b.ex_dividend_days = 5;
    // Coupon dates: 2026-07-15 (Wed), 2027-01-15 (Fri)
    // On coupon date 2026-07-15: accrued == 0
    auto s_on = generate_schedule(b, CivilDate{2026, 7, 15}, cal);
    CHECK(!s_on.in_ex_dividend_window);
    CHECK(s_on.accrued_interest.is_zero());

    // T-1 before 2026-07-15 -> 2026-07-14 (inside ex_dividend_days=5) -> negative accrued
    auto s_tm1 = generate_schedule(b, CivilDate{2026, 7, 14}, cal);
    CHECK(s_tm1.in_ex_dividend_window);
    CHECK(s_tm1.accrued_interest.is_negative());
    CHECK(s_tm1.cash_flows.front().coupon.is_zero());

    // T+1 after 2026-07-15 -> 2026-07-16 -> positive 1-day accrued
    auto s_tp1 = generate_schedule(b, CivilDate{2026, 7, 16}, cal);
    CHECK(!s_tp1.in_ex_dividend_window);
    CHECK(s_tp1.accrued_interest.is_positive());
}

// 6. Adversarial bonds
void test_adversarial_bonds() {
    MarketData m = make_test_market(CivilDate{2026, 1, 15});

    // Negative yield (-0.5%)
    BondSpec neg_y = make_base_bond(DayCountConvention::ACT_ACT_ICMA, QuoteType::Ytm, "-0.0050");
    auto ny_res = price_bond(neg_y, m);
    CHECK(ny_res.clean_price_per_100.to_double() > 100.0);
    CHECK_NEAR(ny_res.ytm, -0.0050, 1e-9);

    // 5-day short front stub
    BondSpec short_stub = make_base_bond(DayCountConvention::ACT_365F, QuoteType::CleanPrice, "100.00");
    short_stub.dated_date = CivilDate{2026, 1, 10};
    short_stub.maturity_date = CivilDate{2027, 1, 15};
    short_stub.stub_rule = StubRule::ShortFront;
    auto ss_sched = generate_schedule(short_stub, CivilDate{2026, 1, 10}, m.calendars.at("TARGET"));
    CHECK(ss_sched.cash_flows.size() == 3); // [Jan 10..Jan 15], [Jan 15..Jul 15], [Jul 15..Jan 15]
    CHECK(days_between(ss_sched.cash_flows[0].accrual_start, ss_sched.cash_flows[0].accrual_end) == 5);

    // 8-month long front stub
    BondSpec long_stub = make_base_bond(DayCountConvention::ACT_ACT_ICMA, QuoteType::CleanPrice, "100.00");
    long_stub.dated_date = CivilDate{2025, 11, 15};
    long_stub.maturity_date = CivilDate{2027, 7, 15};
    long_stub.stub_rule = StubRule::LongFront;
    auto ls_sched = generate_schedule(long_stub, CivilDate{2025, 11, 15}, m.calendars.at("TARGET"));
    // Regular semi-annual backwards from 2027-07-15: 2027-01-15, 2026-07-15, 2026-01-15 -> merged [2025-11-15, 2026-07-15] (8 months)
    CHECK(ls_sched.cash_flows.size() == 3);
    CHECK(ls_sched.cash_flows[0].accrual_start == CivilDate{2025, 11, 15});
    CHECK(ls_sched.cash_flows[0].accrual_end == CivilDate{2026, 7, 15});

    // Amortizing schedule sum != face_value must reject cleanly
    BondSpec bad_amort = make_base_bond(DayCountConvention::ACT_365F, QuoteType::CleanPrice, "100.00");
    bad_amort.amortization_schedule = {
        {CivilDate{2027, 1, 15}, Decimal12::parse("300.00")},
        {CivilDate{2029, 1, 15}, Decimal12::parse("300.00")}
    };
    CHECK_THROWS(validate_bond_spec(bad_amort));

    // Callable bond switching worst_workout_date as price crosses par
    BondSpec callable = make_base_bond(DayCountConvention::ACT_365F, QuoteType::CleanPrice, "92.00");
    callable.call_schedule = {{CivilDate{2027, 1, 15}, Decimal12::parse("100.00")}};
    auto low_p = price_bond(callable, m);
    CHECK(low_p.worst_workout_date == callable.maturity_date);

    callable.quote.value = Decimal12::parse("106.00");
    auto high_p = price_bond(callable, m);
    CHECK(high_p.worst_workout_date == CivilDate{2027, 1, 15});
    CHECK(high_p.yield_to_worst < high_p.ytm);

    // Invalid non-monotonic curve must reject cleanly
    CHECK_THROWS(ZeroCurve("BAD", CivilDate{2026, 1, 15}, {
        {CivilDate{2026, 1, 15}, 1.0},
        {CivilDate{2027, 1, 15}, 0.95},
        {CivilDate{2028, 1, 15}, 0.96} // DF increases!
    }));
}

// 7. Elasticity checks & analytic vs finite-difference verification
void test_elasticity_and_risk_fd() {
    DemandSpec ds;
    ds.model = DemandModelType::Logistic;
    ds.observations = {
        {96.0, 1900000.0},
        {98.0, 1550000.0},
        {100.0, 1180000.0},
        {102.0, 820000.0},
        {104.0, 510000.0}
    };
    ds.yield_shocks_bps = {-500.0, -10.0, 10.0, 500.0};
    DemandModel dm(ds);

    double p = 100.0;
    double ed = dm.point_elasticity(p);
    CHECK(ed < 0.0);

    double h = 1e-4;
    double fd = (dm.predict_q(p + h) - dm.predict_q(p - h)) / (2.0 * h);
    CHECK_NEAR(fd, dm.dq_dp(p), 1e-6 * std::max(1.0, std::abs(dm.dq_dp(p))));

    auto shock_res = dm.evaluate_shocks(100.0, 101.0, 4.5, 25.0, ds.yield_shocks_bps);
    CHECK(shock_res.shocks[0].extrapolated);
    CHECK(!shock_res.shocks[1].extrapolated);
    CHECK(!shock_res.shocks[2].extrapolated);
    CHECK(shock_res.shocks[3].extrapolated);

    // Also verify analytic modified duration & convexity against central finite differences
    MarketData m = make_test_market(CivilDate{2026, 4, 10});
    BondSpec b = make_base_bond(DayCountConvention::ACT_ACT_ICMA, QuoteType::Ytm, "0.0700");
    auto res = price_bond(b, m);
    auto sched = generate_schedule(b, m.as_of_date, m.calendars.at("TARGET"));
    double dy = 1e-5;
    double p0 = pv_from_ytm(b, sched, res.ytm);
    double pp = pv_from_ytm(b, sched, res.ytm + dy);
    double pm = pv_from_ytm(b, sched, res.ytm - dy);
    double fd_mod_dur = -(pp - pm) / (2.0 * dy * p0);
    double fd_conv = (pp - 2.0 * p0 + pm) / (dy * dy * p0);
    CHECK_NEAR(res.modified_duration, fd_mod_dur, 1e-6);
    CHECK_NEAR(res.convexity, fd_conv, 1e-4);
}

// 8. Determinism across 1 thread and multi-thread via SHA-256
void test_determinism_sha256() {
    MarketData m = make_test_market(CivilDate{2026, 6, 15});
    std::vector<BondSpec> batch;
    for (int i = 0; i < 200; ++i) {
        BondSpec b = make_base_bond(DayCountConvention::ACT_ACT_ICMA, QuoteType::Ytm, "0.0700");
        b.bond_id = "DET_" + std::to_string(i);
        b.maturity_date = CivilDate{2028 + (i % 10), 1, 15};
        batch.push_back(std::move(b));
    }

    auto run_with_threads = [&](unsigned int nthreads) -> std::string {
        std::vector<io::CombinedBondOutput> out(batch.size());
        std::vector<std::thread> pool;
        for (unsigned int t = 0; t < nthreads; ++t) {
            pool.emplace_back([&, t]() {
                for (size_t i = t; i < batch.size(); i += nthreads) {
                    out[i].pricing = price_bond(batch[i], m);
                }
            });
        }
        for (auto& th : pool) th.join();
        return io::sha256_hex(io::serialize_results_json(out));
    };

    std::string h1 = run_with_threads(1);
    std::string h8 = run_with_threads(8);
    CHECK(h1 == h8);
}

} // namespace

int main() {
    test_decimal12();
    test_accounting_identity();
    test_round_trip_parity();
    test_calendar_leap_and_isda();
    test_eom_and_roll_rules();
    test_settlement_boundaries();
    test_adversarial_bonds();
    test_elasticity_and_risk_fd();
    test_determinism_sha256();

    if (g_failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cerr << g_failures << " TEST(S) FAILED\n";
    return 1;
}
