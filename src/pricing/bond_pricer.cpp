#include "pricing/bond_pricer.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace bond {

namespace {

struct CfTime {
    double amount{0.0};
    double t_years{0.0};
    CivilDate payment_date;
};

std::vector<CfTime> build_cf_times(const BondSpec& spec,
                                   const CivilDate& settlement_date,
                                   const std::vector<CashFlow>& flows) {
    std::vector<CfTime> out;
    out.reserve(flows.size());
    double cum_t = 0.0;
    for (size_t i = 0; i < flows.size(); ++i) {
        const auto& cf = flows[i];
        DayCountContext ctx{cf.ref_start, cf.ref_end, spec.frequency > 0 ? spec.frequency : 2,
                            spec.eom, cf.is_front_stub};
        if (i == 0) {
            if (settlement_date < cf.accrual_end) {
                cum_t = year_fraction(spec.day_count, settlement_date, cf.accrual_end, ctx).to_double();
            } else {
                cum_t = 0.0;
            }
        } else {
            cum_t += year_fraction(spec.day_count, cf.accrual_start, cf.accrual_end, ctx).to_double();
        }
        out.push_back({cf.total.to_double(), cum_t, cf.payment_date});
    }
    return out;
}

struct PvDerivs {
    double pv{0.0};
    double dpv_dy{0.0};
    double d2pv_dy2{0.0};
    double mac_num{0.0};
};

PvDerivs eval_pv_derivs(const std::vector<CfTime>& cfs, int comp_freq, double y) {
    PvDerivs res;
    const double f = static_cast<double>(comp_freq);
    const double base = 1.0 + y / f;
    if (base <= 0.0) {
        res.pv = std::numeric_limits<double>::infinity();
        return res;
    }
    for (const auto& cf : cfs) {
        if (cf.amount == 0.0) continue;
        double df = std::pow(base, -f * cf.t_years);
        double pv_i = cf.amount * df;
        res.pv += pv_i;
        res.mac_num += cf.t_years * pv_i;
        res.dpv_dy += -cf.t_years * pv_i / base;
        res.d2pv_dy2 += cf.t_years * (cf.t_years + 1.0 / f) * pv_i / (base * base);
    }
    return res;
}

double solve_ytm_from_cfs(const std::vector<CfTime>& cfs, int comp_freq, double target_dirty, double face_val) {
    if (cfs.empty()) {
        return 0.0;
    }
    const double f = static_cast<double>(comp_freq);
    const double tol_f = 1e-10 * std::max(1.0, face_val / 100.0);
    const double tol_y = 1e-12;

    double lo = -0.95 * f;
    double hi = 2.0;

    auto f_val = [&](double y) -> double {
        return eval_pv_derivs(cfs, comp_freq, y).pv - target_dirty;
    };

    double f_lo = f_val(lo);
    while (f_lo < 0.0 && lo > -0.9999 * f) {
        lo = 0.5 * (lo - f);
        f_lo = f_val(lo);
    }
    double f_hi = f_val(hi);
    int expand = 0;
    while (f_hi > 0.0 && expand < 20) {
        hi *= 2.0;
        f_hi = f_val(hi);
        ++expand;
    }

    if (f_lo < 0.0 || f_hi > 0.0) {
        throw std::runtime_error("Failed to bracket YTM root");
    }

    double y = 0.05;
    if (y <= lo || y >= hi) {
        y = 0.5 * (lo + hi);
    }

    for (int iter = 0; iter < 120; ++iter) {
        PvDerivs d = eval_pv_derivs(cfs, comp_freq, y);
        double fv = d.pv - target_dirty;
        if (std::abs(fv) < tol_f && (hi - lo) < 1e-8) {
            return y;
        }
        if (fv > 0.0) {
            lo = y;
        } else {
            hi = y;
        }

        double next_y = 0.5 * (lo + hi);
        if (std::abs(d.dpv_dy) > 1e-18) {
            double newton_y = y - fv / d.dpv_dy;
            if (newton_y > lo && newton_y < hi) {
                double f_new = f_val(newton_y);
                if (std::abs(f_new) <= 0.5 * std::abs(fv)) {
                    next_y = newton_y;
                }
            }
        }

        if (std::abs(next_y - y) < tol_y && std::abs(f_val(next_y)) < tol_f) {
            return next_y;
        }
        y = next_y;
    }
    return y;
}

double solve_z_spread(const std::vector<CashFlow>& flows,
                      const CivilDate& settlement_date,
                      const ZeroCurve& curve,
                      double target_dirty,
                      double face_val) {
    struct ZCf {
        double discounted_cf;
        double t;
    };
    std::vector<ZCf> zcfs;
    zcfs.reserve(flows.size());
    for (const auto& cf : flows) {
        double t = static_cast<double>(days_between(settlement_date, cf.payment_date)) / 365.0;
        double df = curve.df(settlement_date, cf.payment_date);
        zcfs.push_back({cf.total.to_double() * df, t});
    }

    auto eval_z = [&](double z) -> std::pair<double, double> {
        double pv = 0.0;
        double dpv = 0.0;
        for (const auto& item : zcfs) {
            double e = std::exp(-z * item.t);
            double p = item.discounted_cf * e;
            pv += p;
            dpv += -item.t * p;
        }
        return {pv - target_dirty, dpv};
    };

    const double tol_f = 1e-10 * std::max(1.0, face_val / 100.0);
    const double tol_z = 1e-12;
    double lo = -0.50;
    double hi = 2.0;

    while (eval_z(lo).first < 0.0 && lo > -5.0) lo *= 2.0;
    while (eval_z(hi).first > 0.0 && hi < 20.0) hi *= 2.0;

    double z = 0.0;
    if (z <= lo || z >= hi) z = 0.5 * (lo + hi);

    for (int iter = 0; iter < 120; ++iter) {
        auto [fv, dfv] = eval_z(z);
        if (std::abs(fv) < tol_f && (hi - lo) < 1e-8) {
            return z;
        }
        if (fv > 0.0) {
            lo = z;
        } else {
            hi = z;
        }
        double next_z = 0.5 * (lo + hi);
        if (std::abs(dfv) > 1e-18) {
            double nz = z - fv / dfv;
            if (nz > lo && nz < hi) {
                double f_new = eval_z(nz).first;
                if (std::abs(f_new) <= 0.5 * std::abs(fv)) {
                    next_z = nz;
                }
            }
        }
        if (std::abs(next_z - z) < tol_z && std::abs(eval_z(next_z).first) < tol_f) {
            return next_z;
        }
        z = next_z;
    }
    return z;
}

} // namespace

double pv_from_ytm(const BondSpec& spec,
                   const ScheduleResult& sched,
                   double ytm) {
    int comp_freq = spec.frequency > 0 ? spec.frequency : 2;
    auto cfs = build_cf_times(spec, sched.settlement_date, sched.cash_flows);
    return eval_pv_derivs(cfs, comp_freq, ytm).pv;
}

BondPricingResult price_bond(const BondSpec& spec, const MarketData& market) {
    auto cal_it = market.calendars.find(spec.calendar_name);
    if (cal_it == market.calendars.end()) {
        throw std::invalid_argument("Calendar '" + spec.calendar_name + "' not found in market.json for bond " + spec.bond_id);
    }
    const Calendar& cal = cal_it->second;
    ScheduleResult sched = generate_schedule(spec, market.as_of_date, cal);

    const ZeroCurve* curve = nullptr;
    if (!spec.quote.curve_id.empty()) {
        auto c_it = market.zero_curves.find(spec.quote.curve_id);
        if (c_it == market.zero_curves.end()) {
            throw std::invalid_argument("Curve '" + spec.quote.curve_id + "' not found in market.json for bond " + spec.bond_id);
        }
        curve = &c_it->second;
    }

    int comp_freq = spec.frequency > 0 ? spec.frequency : 2;
    auto cf_times = build_cf_times(spec, sched.settlement_date, sched.cash_flows);
    double face_d = spec.face_value.to_double();
    Decimal12 hundred = Decimal12::from_int(100);

    BondPricingResult out;
    out.bond_id = spec.bond_id;
    out.settlement_date = sched.settlement_date;
    out.in_ex_dividend_window = sched.in_ex_dividend_window;
    out.accrued_interest = sched.accrued_interest;
    out.accrued_interest_per_100 = sched.accrued_interest_100;
    out.cash_flows = sched.cash_flows;

    if (spec.quote.type == QuoteType::CleanPrice) {
        out.clean_price_per_100 = spec.quote.value;
        out.clean_price = (out.clean_price_per_100 * spec.face_value) / hundred;
        out.dirty_price = out.clean_price + out.accrued_interest;
        out.dirty_price_per_100 = (out.dirty_price * hundred) / spec.face_value;
        out.ytm = solve_ytm_from_cfs(cf_times, comp_freq, out.dirty_price.to_double(), face_d);
    } else if (spec.quote.type == QuoteType::Ytm) {
        out.ytm = spec.quote.value.to_double();
        double dirty_d = eval_pv_derivs(cf_times, comp_freq, out.ytm).pv;
        out.dirty_price = Decimal12::from_double_approx(dirty_d);
        out.clean_price = out.dirty_price - out.accrued_interest;
        out.dirty_price_per_100 = (out.dirty_price * hundred) / spec.face_value;
        out.clean_price_per_100 = out.dirty_price_per_100 - out.accrued_interest_per_100;
    } else {
        // QuoteType::Curve
        if (!curve) {
            throw std::invalid_argument("curve_id required for curve quote on bond " + spec.bond_id);
        }
        double dirty_d = 0.0;
        for (const auto& cf : sched.cash_flows) {
            dirty_d += cf.total.to_double() * curve->df(sched.settlement_date, cf.payment_date);
        }
        out.dirty_price = Decimal12::from_double_approx(dirty_d);
        out.clean_price = out.dirty_price - out.accrued_interest;
        out.dirty_price_per_100 = (out.dirty_price * hundred) / spec.face_value;
        out.clean_price_per_100 = out.dirty_price_per_100 - out.accrued_interest_per_100;
        out.ytm = solve_ytm_from_cfs(cf_times, comp_freq, out.dirty_price.to_double(), face_d);
    }

    // Z-spread when curve_id is supplied
    if (curve != nullptr) {
        if (spec.quote.type == QuoteType::Curve) {
            out.z_spread = 0.0;
        } else {
            out.z_spread = solve_z_spread(sched.cash_flows, sched.settlement_date, *curve,
                                          out.dirty_price.to_double(), face_d);
        }
    }

    // Risk metrics at YTM
    PvDerivs derivs = eval_pv_derivs(cf_times, comp_freq, out.ytm);
    double pv = derivs.pv;
    if (pv > 0.0) {
        out.macaulay_duration = derivs.mac_num / pv;
        out.modified_duration = -derivs.dpv_dy / pv;
        out.convexity = derivs.d2pv_dy2 / pv;
        out.dv01 = -derivs.dpv_dy * 1e-4;
        out.dv01_per_100 = out.dv01 * (100.0 / face_d);
    }

    // Yield-to-worst
    out.yield_to_worst = out.ytm;
    out.worst_workout_date = spec.maturity_date;

    for (const auto& call : spec.call_schedule) {
        if (call.date <= sched.settlement_date || call.date >= spec.maturity_date) {
            continue;
        }
        std::vector<CashFlow> call_flows;
        Decimal12 call_notional = spec.face_value;
        // Find remaining notional at settlement
        if (!sched.cash_flows.empty()) {
            call_notional = sched.cash_flows.front().remaining_notional + sched.cash_flows.front().principal;
        }
        bool added_redemption = false;
        for (const auto& cf : sched.cash_flows) {
            if (cf.accrual_end <= call.date) {
                call_flows.push_back(cf);
                call_notional = cf.remaining_notional;
                if (cf.accrual_end == call.date) {
                    Decimal12 redemption = (call.call_price * call_notional) / hundred;
                    call_flows.back().principal = cf.principal + redemption;
                    call_flows.back().total = call_flows.back().coupon + call_flows.back().principal;
                    added_redemption = true;
                    break;
                }
            } else {
                // Call date falls inside this coupon period
                CashFlow stub_cf = cf;
                stub_cf.accrual_end = call.date;
                stub_cf.payment_date = cal.roll(call.date, spec.bdc);
                if (spec.frequency > 0 && cf.buyer_receives_coupon && !cf.annual_rate.is_zero()) {
                    DayCountContext ctx{cf.ref_start, cf.ref_end, spec.frequency, spec.eom, cf.is_front_stub};
                    Decimal12 dcf = year_fraction(spec.day_count, cf.accrual_start, call.date, ctx).to_decimal12();
                    stub_cf.coupon = call_notional * cf.annual_rate * dcf;
                } else {
                    stub_cf.coupon = Decimal12();
                }
                Decimal12 redemption = (call.call_price * call_notional) / hundred;
                stub_cf.principal = redemption;
                stub_cf.total = stub_cf.coupon + redemption;
                call_flows.push_back(stub_cf);
                added_redemption = true;
                break;
            }
        }
        if (!added_redemption && !call_flows.empty()) {
            Decimal12 redemption = (call.call_price * call_notional) / hundred;
            call_flows.back().principal += redemption;
            call_flows.back().total += redemption;
        }
        auto call_cf_times = build_cf_times(spec, sched.settlement_date, call_flows);
        double ytc = solve_ytm_from_cfs(call_cf_times, comp_freq, out.dirty_price.to_double(), face_d);
        if (ytc < out.yield_to_worst) {
            out.yield_to_worst = ytc;
            out.worst_workout_date = call.date;
        }
    }

    return out;
}

} // namespace bond
