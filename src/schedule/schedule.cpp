#include "schedule/schedule.hpp"

#include <algorithm>
#include <stdexcept>

namespace bond {

StubRule parse_stub_rule(std::string_view s) {
    if (s == "None") return StubRule::None;
    if (s == "ShortFront") return StubRule::ShortFront;
    if (s == "LongFront") return StubRule::LongFront;
    if (s == "ShortBack") return StubRule::ShortBack;
    if (s == "LongBack") return StubRule::LongBack;
    throw std::invalid_argument("Unknown stub_rule: " + std::string(s));
}

std::string to_string(StubRule sr) {
    switch (sr) {
        case StubRule::None: return "None";
        case StubRule::ShortFront: return "ShortFront";
        case StubRule::LongFront: return "LongFront";
        case StubRule::ShortBack: return "ShortBack";
        case StubRule::LongBack: return "LongBack";
    }
    return "ShortFront";
}

QuoteType parse_quote_type(std::string_view s) {
    if (s == "ytm") return QuoteType::Ytm;
    if (s == "clean_price") return QuoteType::CleanPrice;
    if (s == "curve") return QuoteType::Curve;
    throw std::invalid_argument("Unknown quote.type: " + std::string(s));
}

void validate_bond_spec(const BondSpec& spec) {
    if (spec.bond_id.empty()) {
        throw std::invalid_argument("bond_id must not be empty");
    }
    if (!spec.face_value.is_positive()) {
        throw std::invalid_argument("face_value must be positive for bond " + spec.bond_id);
    }
    if (spec.dated_date >= spec.maturity_date) {
        throw std::invalid_argument("dated_date must be < maturity_date for bond " + spec.bond_id);
    }
    if (spec.settlement_lag_days < 0 || spec.settlement_lag_days > 3) {
        throw std::invalid_argument("settlement_lag_days must be in [0, 3] for bond " + spec.bond_id);
    }
    if (spec.frequency != 0 && spec.frequency != 1 && spec.frequency != 2 &&
        spec.frequency != 4 && spec.frequency != 12) {
        throw std::invalid_argument("frequency must be 0, 1, 2, 4, or 12 for bond " + spec.bond_id);
    }
    if (spec.ex_dividend_days < 0) {
        throw std::invalid_argument("ex_dividend_days must be >= 0 for bond " + spec.bond_id);
    }
    if (spec.frequency > 0 && spec.coupon_schedule.empty()) {
        throw std::invalid_argument("coupon_schedule required for coupon-bearing bond " + spec.bond_id);
    }
    if (!spec.amortization_schedule.empty()) {
        Decimal12 sum;
        for (const auto& a : spec.amortization_schedule) {
            if (a.principal_paid.is_negative()) {
                throw std::invalid_argument("Negative principal_paid in amortization_schedule for " + spec.bond_id);
            }
            if (a.date <= spec.dated_date || a.date > spec.maturity_date) {
                throw std::invalid_argument("Amortization date out of (dated_date, maturity_date] for " + spec.bond_id);
            }
            sum += a.principal_paid;
        }
        if (sum != spec.face_value) {
            throw std::invalid_argument("Sum of amortization_schedule principal_paid (" +
                                        sum.to_string(2) + ") != face_value (" +
                                        spec.face_value.to_string(2) + ") for bond " + spec.bond_id);
        }
    }
    if (spec.quote.type == QuoteType::Curve && spec.quote.curve_id.empty()) {
        throw std::invalid_argument("quote.curve_id required when quote.type == curve for " + spec.bond_id);
    }
}

namespace {

Decimal12 rate_for_date(const std::vector<CouponStep>& sched, const CivilDate& d) {
    if (sched.empty()) {
        return Decimal12();
    }
    Decimal12 rate = sched.front().annual_rate;
    for (const auto& step : sched) {
        if (step.effective_from <= d) {
            rate = step.annual_rate;
        } else {
            break;
        }
    }
    return rate;
}

struct RawPeriod {
    CivilDate start;
    CivilDate end;
    CivilDate ref_start;
    CivilDate ref_end;
    bool is_front_stub{true};
};

std::vector<RawPeriod> build_periods(const BondSpec& spec) {
    std::vector<RawPeriod> periods;
    if (spec.frequency == 0) {
        periods.push_back({spec.dated_date, spec.maturity_date, spec.dated_date, spec.maturity_date, true});
        return periods;
    }

    const int months = 12 / spec.frequency;
    const bool front_anchor = (spec.stub_rule == StubRule::None ||
                               spec.stub_rule == StubRule::ShortFront ||
                               spec.stub_rule == StubRule::LongFront);

    if (front_anchor) {
        bool preserve_eom = spec.eom && spec.maturity_date.is_eom();
        std::vector<CivilDate> dates;
        dates.push_back(spec.maturity_date);
        int k = 1;
        while (dates.back() > spec.dated_date) {
            dates.push_back(spec.maturity_date.add_months(-k * months, preserve_eom));
            ++k;
        }
        std::reverse(dates.begin(), dates.end()); // dates[0] <= dated_date < ... < maturity_date

        if (dates[0] == spec.dated_date) {
            for (size_t i = 0; i + 1 < dates.size(); ++i) {
                periods.push_back({dates[i], dates[i + 1], dates[i], dates[i + 1], true});
            }
            return periods;
        }

        if (spec.stub_rule == StubRule::None) {
            throw std::invalid_argument("Schedule does not align with stub_rule=None for bond " + spec.bond_id);
        }

        if (spec.stub_rule == StubRule::LongFront && dates.size() >= 3) {
            // Merge [dated_date, dates[1]] and [dates[1], dates[2]] into [dated_date, dates[2]]
            periods.push_back({spec.dated_date, dates[2], dates[1], dates[2], true});
            for (size_t i = 2; i + 1 < dates.size(); ++i) {
                periods.push_back({dates[i], dates[i + 1], dates[i], dates[i + 1], true});
            }
        } else {
            // ShortFront
            periods.push_back({spec.dated_date, dates[1], dates[0], dates[1], true});
            for (size_t i = 1; i + 1 < dates.size(); ++i) {
                periods.push_back({dates[i], dates[i + 1], dates[i], dates[i + 1], true});
            }
        }
        return periods;
    } else {
        // Back stub: anchor forwards from dated_date
        bool preserve_eom = spec.eom && spec.dated_date.is_eom();
        std::vector<CivilDate> dates;
        dates.push_back(spec.dated_date);
        int k = 1;
        while (dates.back() < spec.maturity_date) {
            dates.push_back(spec.dated_date.add_months(k * months, preserve_eom));
            ++k;
        }

        if (dates.back() == spec.maturity_date) {
            for (size_t i = 0; i + 1 < dates.size(); ++i) {
                periods.push_back({dates[i], dates[i + 1], dates[i], dates[i + 1], false});
            }
            return periods;
        }

        size_t n = dates.size();
        if (spec.stub_rule == StubRule::LongBack && n >= 3) {
            for (size_t i = 0; i + 3 < n; ++i) {
                periods.push_back({dates[i], dates[i + 1], dates[i], dates[i + 1], false});
            }
            periods.push_back({dates[n - 3], spec.maturity_date, dates[n - 3], dates[n - 2], false});
        } else {
            // ShortBack
            for (size_t i = 0; i + 2 < n; ++i) {
                periods.push_back({dates[i], dates[i + 1], dates[i], dates[i + 1], false});
            }
            periods.push_back({dates[n - 2], spec.maturity_date, dates[n - 2], dates[n - 1], false});
        }
        return periods;
    }
}

} // namespace

ScheduleResult generate_schedule(const BondSpec& spec,
                                 const CivilDate& as_of_date,
                                 const Calendar& cal) {
    validate_bond_spec(spec);

    ScheduleResult res;
    res.settlement_date = cal.add_business_days(as_of_date, spec.settlement_lag_days);
    if (!cal.is_business_day(res.settlement_date)) {
        res.settlement_date = cal.roll(res.settlement_date, spec.bdc);
    }

    auto raw_periods = build_periods(spec);
    std::vector<CouponStep> sorted_coupons = spec.coupon_schedule;
    std::sort(sorted_coupons.begin(), sorted_coupons.end(),
              [](const CouponStep& a, const CouponStep& b) { return a.effective_from < b.effective_from; });

    std::vector<AmortizationEntry> sorted_amort = spec.amortization_schedule;
    std::sort(sorted_amort.begin(), sorted_amort.end(),
              [](const AmortizationEntry& a, const AmortizationEntry& b) { return a.date < b.date; });

    Decimal12 current_notional = spec.face_value;
    size_t amort_idx = 0;

    std::vector<CashFlow> all_flows;
    all_flows.reserve(raw_periods.size());

    for (size_t i = 0; i < raw_periods.size(); ++i) {
        const auto& rp = raw_periods[i];
        CivilDate acc_start = spec.adjusted_accrual ? cal.roll(rp.start, spec.bdc) : rp.start;
        CivilDate acc_end = spec.adjusted_accrual ? cal.roll(rp.end, spec.bdc) : rp.end;
        CivilDate pay_date = cal.roll(rp.end, spec.bdc);

        Decimal12 principal_paid;
        if (sorted_amort.empty()) {
            if (i + 1 == raw_periods.size()) {
                principal_paid = current_notional;
            }
        } else {
            while (amort_idx < sorted_amort.size() && sorted_amort[amort_idx].date <= rp.end) {
                principal_paid += sorted_amort[amort_idx].principal_paid;
                ++amort_idx;
            }
        }

        Decimal12 rate = rate_for_date(sorted_coupons, acc_start);
        Decimal12 coupon_amt;
        if (spec.frequency > 0 && !rate.is_zero()) {
            DayCountContext ctx{rp.ref_start, rp.ref_end, spec.frequency, spec.eom, rp.is_front_stub};
            Decimal12 dcf = year_fraction(spec.day_count, acc_start, acc_end, ctx).to_decimal12();
            coupon_amt = current_notional * rate * dcf;
        }

        Decimal12 next_notional = current_notional - principal_paid;
        CashFlow cf;
        cf.accrual_start = acc_start;
        cf.accrual_end = acc_end;
        cf.payment_date = pay_date;
        cf.ref_start = rp.ref_start;
        cf.ref_end = rp.ref_end;
        cf.is_front_stub = rp.is_front_stub;
        cf.annual_rate = rate;
        cf.coupon = coupon_amt;
        cf.principal = principal_paid;
        cf.total = coupon_amt + principal_paid;
        cf.remaining_notional = next_notional;
        cf.buyer_receives_coupon = true;
        all_flows.push_back(cf);

        current_notional = next_notional;
    }

    // Filter to cash flows on/after settlement_date (if payment_date > settlement_date)
    // and compute accrued interest + ex-dividend window.
    Decimal12 settle_notional = spec.face_value;
    for (const auto& cf : all_flows) {
        if (cf.payment_date <= res.settlement_date) {
            settle_notional = cf.remaining_notional;
            continue;
        }
        res.cash_flows.push_back(cf);
    }

    if (!res.cash_flows.empty() && spec.frequency > 0) {
        CashFlow& next_cf = res.cash_flows.front();
        if (res.settlement_date > next_cf.accrual_start && res.settlement_date < next_cf.accrual_end) {
            // Check ex-dividend window: [ex_div_cutoff, next_cf.payment_date)
            if (spec.ex_dividend_days > 0) {
                CivilDate ex_cutoff = cal.add_business_days(next_cf.payment_date, -spec.ex_dividend_days);
                if (res.settlement_date >= ex_cutoff && res.settlement_date < next_cf.payment_date) {
                    res.in_ex_dividend_window = true;
                    next_cf.buyer_receives_coupon = false;
                    next_cf.coupon = Decimal12();
                    next_cf.total = next_cf.principal;
                }
            }

            DayCountContext ctx{next_cf.ref_start, next_cf.ref_end, spec.frequency, spec.eom, next_cf.is_front_stub};
            if (res.in_ex_dividend_window) {
                // Negative accrued over [settlement_date, accrual_end)
                Decimal12 dcf = year_fraction(spec.day_count, res.settlement_date, next_cf.accrual_end, ctx).to_decimal12();
                res.accrued_interest = -(settle_notional * next_cf.annual_rate * dcf);
            } else {
                Decimal12 dcf = year_fraction(spec.day_count, next_cf.accrual_start, res.settlement_date, ctx).to_decimal12();
                res.accrued_interest = settle_notional * next_cf.annual_rate * dcf;
            }
        }
    }

    Decimal12 hundred = Decimal12::from_int(100);
    res.accrued_interest_100 = (res.accrued_interest * hundred) / spec.face_value;
    return res;
}

} // namespace bond
