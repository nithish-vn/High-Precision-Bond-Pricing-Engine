#pragma once

#include "calendar/calendar.hpp"
#include "curve/zero_curve.hpp"
#include "decimal/decimal12.hpp"
#include "schedule/schedule.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace bond {

struct MarketData {
    CivilDate as_of_date;
    std::map<std::string, Calendar> calendars;
    std::map<std::string, ZeroCurve> zero_curves;
};

struct BondPricingResult {
    std::string bond_id;
    CivilDate settlement_date;
    bool in_ex_dividend_window{false};

    Decimal12 dirty_price;
    Decimal12 clean_price;
    Decimal12 accrued_interest;

    Decimal12 dirty_price_per_100;
    Decimal12 clean_price_per_100;
    Decimal12 accrued_interest_per_100;

    double ytm{0.0};
    double yield_to_worst{0.0};
    CivilDate worst_workout_date;
    std::optional<double> z_spread;

    double macaulay_duration{0.0};
    double modified_duration{0.0};
    double convexity{0.0};
    double dv01{0.0};
    double dv01_per_100{0.0};

    std::vector<CashFlow> cash_flows;
};

BondPricingResult price_bond(const BondSpec& spec, const MarketData& market);

// Helper exposed for testing round-trip parity: PV(ytm) given schedule
double pv_from_ytm(const BondSpec& spec,
                   const ScheduleResult& sched,
                   double ytm);

} // namespace bond
