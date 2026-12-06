#pragma once

#include "calendar/calendar.hpp"
#include "calendar/civil_date.hpp"
#include "daycount/daycount.hpp"
#include "decimal/decimal12.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace bond {

enum class StubRule {
    None,
    ShortFront,
    LongFront,
    ShortBack,
    LongBack
};

StubRule parse_stub_rule(std::string_view s);
std::string to_string(StubRule sr);

enum class QuoteType {
    Ytm,
    CleanPrice,
    Curve
};

QuoteType parse_quote_type(std::string_view s);

struct CouponStep {
    CivilDate effective_from;
    Decimal12 annual_rate;
};

struct AmortizationEntry {
    CivilDate date;
    Decimal12 principal_paid;
};

struct CallEntry {
    CivilDate date;
    Decimal12 call_price; // clean price per 100 par
};

struct BondQuote {
    QuoteType type{QuoteType::Ytm};
    Decimal12 value;
    std::string curve_id;
};

struct BondSpec {
    std::string bond_id;
    Decimal12 face_value;
    CivilDate issue_date;
    CivilDate dated_date;
    CivilDate maturity_date;
    int settlement_lag_days{0};
    std::string calendar_name;
    BusinessDayConvention bdc{BusinessDayConvention::ModifiedFollowing};
    DayCountConvention day_count{DayCountConvention::ACT_365F};
    int frequency{2}; // 0, 1, 2, 4, 12
    StubRule stub_rule{StubRule::ShortFront};
    bool eom{false};
    bool adjusted_accrual{false};
    int ex_dividend_days{0};
    std::vector<CouponStep> coupon_schedule;
    std::vector<AmortizationEntry> amortization_schedule;
    std::vector<CallEntry> call_schedule;
    BondQuote quote;
};

struct CashFlow {
    CivilDate accrual_start;
    CivilDate accrual_end;
    CivilDate payment_date;
    CivilDate ref_start;
    CivilDate ref_end;
    bool is_front_stub{true};
    Decimal12 annual_rate;
    Decimal12 coupon;
    Decimal12 principal;
    Decimal12 total;
    Decimal12 remaining_notional;
    bool buyer_receives_coupon{true};
};

struct ScheduleResult {
    CivilDate settlement_date;
    bool in_ex_dividend_window{false};
    Decimal12 accrued_interest;       // scaled to face_value
    Decimal12 accrued_interest_100;   // per 100 par
    std::vector<CashFlow> cash_flows; // all future cash flows from settlement_date
};

void validate_bond_spec(const BondSpec& spec);

ScheduleResult generate_schedule(const BondSpec& spec,
                                 const CivilDate& as_of_date,
                                 const Calendar& cal);

} // namespace bond
