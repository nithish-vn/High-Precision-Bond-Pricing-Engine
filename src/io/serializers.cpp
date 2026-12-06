#include "io/serializers.hpp"
#include "io/json.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace bond::io {

namespace {

const JsonValue& require_field(const JsonObject& obj, std::string_view key, std::string_view ctx) {
    auto it = obj.find(std::string(key));
    if (it == obj.end()) {
        throw std::invalid_argument("Missing required field '" + std::string(key) + "' in " + std::string(ctx));
    }
    return it->second;
}

std::string format_fixed(double v, int prec) {
    char fmt[16];
    std::snprintf(fmt, sizeof(fmt), "%%.%df", prec);
    char buf[64];
    std::snprintf(buf, sizeof(buf), fmt, v);
    return std::string(buf);
}

Decimal12 parse_decimal_field(const JsonValue& v, const std::string& ctx) {
    if (v.is_string()) {
        return Decimal12::parse(v.as_string());
    }
    if (v.is_number()) {
        return Decimal12::from_double_approx(v.as_double());
    }
    throw std::invalid_argument("Expected decimal string in " + ctx);
}

} // namespace

std::string read_text_file(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        throw std::runtime_error("Cannot open file for reading: " + path);
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void write_text_file(const std::string& path, std::string_view content) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw std::runtime_error("Cannot open file for writing: " + path);
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!ofs) {
        throw std::runtime_error("Failed writing file: " + path);
    }
}

MarketData parse_market_json(std::string_view json_text) {
    JsonValue root = parse_json(json_text);
    const auto& obj = root.as_object();

    MarketData m;
    m.as_of_date = CivilDate::parse(require_field(obj, "as_of_date", "market.json").as_string());

    const auto& cals = require_field(obj, "calendars", "market.json").as_object();
    for (const auto& [name, cal_val] : cals) {
        const auto& cal_obj = cal_val.as_object();
        std::vector<int> weekends;
        for (const auto& w : require_field(cal_obj, "weekend_days", "calendar " + name).as_array()) {
            weekends.push_back(static_cast<int>(w.as_int()));
        }
        std::vector<CivilDate> holidays;
        for (const auto& h : require_field(cal_obj, "holidays", "calendar " + name).as_array()) {
            holidays.push_back(CivilDate::parse(h.as_string()));
        }
        m.calendars.emplace(name, Calendar(std::move(weekends), std::move(holidays)));
    }

    const auto& curves = require_field(obj, "zero_curves", "market.json").as_object();
    for (const auto& [cid, pts_val] : curves) {
        std::vector<CurvePoint> pts;
        for (const auto& p_val : pts_val.as_array()) {
            const auto& p_obj = p_val.as_object();
            CurvePoint cp;
            cp.date = CivilDate::parse(require_field(p_obj, "date", "curve " + cid).as_string());
            cp.discount_factor = require_field(p_obj, "discount_factor", "curve " + cid).as_double();
            pts.push_back(cp);
        }
        m.zero_curves.emplace(cid, ZeroCurve(cid, m.as_of_date, std::move(pts)));
    }

    return m;
}

std::vector<BondSpec> parse_bonds_json(std::string_view json_text) {
    JsonValue root = parse_json(json_text);
    const JsonArray* arr = nullptr;
    if (root.is_array()) {
        arr = &root.as_array();
    } else if (root.is_object()) {
        arr = &require_field(root.as_object(), "bonds", "bonds.json").as_array();
    } else {
        throw std::invalid_argument("bonds.json must be a JSON array or {\"bonds\": [...]}");
    }

    std::vector<BondSpec> out;
    out.reserve(arr->size());

    for (size_t i = 0; i < arr->size(); ++i) {
        const auto& obj = (*arr)[i].as_object();
        std::string ctx = "bonds[" + std::to_string(i) + "]";
        BondSpec b;
        b.bond_id = require_field(obj, "bond_id", ctx).as_string();
        b.face_value = parse_decimal_field(require_field(obj, "face_value", ctx), ctx + ".face_value");
        b.issue_date = CivilDate::parse(require_field(obj, "issue_date", ctx).as_string());
        b.dated_date = CivilDate::parse(require_field(obj, "dated_date", ctx).as_string());
        b.maturity_date = CivilDate::parse(require_field(obj, "maturity_date", ctx).as_string());
        b.settlement_lag_days = static_cast<int>(require_field(obj, "settlement_lag_days", ctx).as_int());
        b.calendar_name = require_field(obj, "calendar", ctx).as_string();
        b.bdc = parse_bdc(require_field(obj, "business_day_convention", ctx).as_string());
        b.day_count = parse_day_count(require_field(obj, "day_count", ctx).as_string());
        b.frequency = static_cast<int>(require_field(obj, "frequency", ctx).as_int());
        b.stub_rule = parse_stub_rule(require_field(obj, "stub_rule", ctx).as_string());
        b.eom = require_field(obj, "eom", ctx).as_bool();
        if (auto it = obj.find("adjusted_accrual"); it != obj.end()) {
            b.adjusted_accrual = it->second.as_bool();
        }
        b.ex_dividend_days = static_cast<int>(require_field(obj, "ex_dividend_days", ctx).as_int());

        for (const auto& cs : require_field(obj, "coupon_schedule", ctx).as_array()) {
            const auto& cso = cs.as_object();
            CouponStep step;
            step.effective_from = CivilDate::parse(require_field(cso, "effective_from", ctx + ".coupon_schedule").as_string());
            step.annual_rate = parse_decimal_field(require_field(cso, "annual_rate", ctx + ".coupon_schedule"), ctx + ".annual_rate");
            b.coupon_schedule.push_back(step);
        }

        if (auto it = obj.find("amortization_schedule"); it != obj.end() && !it->second.is_null()) {
            for (const auto& am : it->second.as_array()) {
                const auto& amo = am.as_object();
                AmortizationEntry ae;
                ae.date = CivilDate::parse(require_field(amo, "date", ctx + ".amortization_schedule").as_string());
                ae.principal_paid = parse_decimal_field(require_field(amo, "principal_paid", ctx + ".amortization_schedule"), ctx + ".principal_paid");
                b.amortization_schedule.push_back(ae);
            }
        }

        if (auto it = obj.find("call_schedule"); it != obj.end() && !it->second.is_null()) {
            for (const auto& ca : it->second.as_array()) {
                const auto& cao = ca.as_object();
                CallEntry ce;
                ce.date = CivilDate::parse(require_field(cao, "date", ctx + ".call_schedule").as_string());
                ce.call_price = parse_decimal_field(require_field(cao, "call_price", ctx + ".call_schedule"), ctx + ".call_price");
                b.call_schedule.push_back(ce);
            }
        }

        const auto& qobj = require_field(obj, "quote", ctx).as_object();
        b.quote.type = parse_quote_type(require_field(qobj, "type", ctx + ".quote").as_string());
        if (auto it = qobj.find("value"); it != qobj.end() && !it->second.is_null()) {
            b.quote.value = parse_decimal_field(it->second, ctx + ".quote.value");
        }
        if (auto it = qobj.find("curve_id"); it != qobj.end() && !it->second.is_null()) {
            b.quote.curve_id = it->second.as_string();
        }

        validate_bond_spec(b);
        out.push_back(std::move(b));
    }
    return out;
}

DemandSpec parse_demand_json(std::string_view json_text) {
    JsonValue root = parse_json(json_text);
    const auto& obj = root.as_object();
    DemandSpec d;
    d.model = parse_demand_model_type(require_field(obj, "model", "demand.json").as_string());
    for (const auto& o : require_field(obj, "observations", "demand.json").as_array()) {
        const auto& oo = o.as_object();
        DemandObservation obs;
        obs.clean_price = require_field(oo, "clean_price", "demand.observations").as_double();
        obs.quantity = require_field(oo, "quantity", "demand.observations").as_double();
        d.observations.push_back(obs);
    }
    for (const auto& s : require_field(obj, "yield_shocks_bps", "demand.json").as_array()) {
        d.yield_shocks_bps.push_back(s.as_double());
    }
    return d;
}

std::string serialize_results_json(const std::vector<CombinedBondOutput>& results) {
    JsonArray arr;
    arr.reserve(results.size());

    for (const auto& item : results) {
        const auto& r = item.pricing;
        JsonObject obj;
        obj["bond_id"] = JsonValue(r.bond_id);
        obj["settlement_date"] = JsonValue(r.settlement_date.to_string());
        obj["in_ex_dividend_window"] = JsonValue(r.in_ex_dividend_window);

        obj["dirty_price"] = JsonValue(r.dirty_price.to_string(6));
        obj["clean_price"] = JsonValue(r.clean_price.to_string(6));
        obj["accrued_interest"] = JsonValue(r.accrued_interest.to_string(6));

        obj["dirty_price_per_100"] = JsonValue(r.dirty_price_per_100.to_string(6));
        obj["clean_price_per_100"] = JsonValue(r.clean_price_per_100.to_string(6));
        obj["accrued_interest_per_100"] = JsonValue(r.accrued_interest_per_100.to_string(6));

        obj["ytm"] = JsonValue(format_fixed(r.ytm, 10));
        obj["yield_to_worst"] = JsonValue(format_fixed(r.yield_to_worst, 10));
        obj["worst_workout_date"] = JsonValue(r.worst_workout_date.to_string());
        if (r.z_spread.has_value()) {
            obj["z_spread"] = JsonValue(format_fixed(*r.z_spread, 10));
        } else {
            obj["z_spread"] = JsonValue(nullptr);
        }

        obj["macaulay_duration"] = JsonValue(format_fixed(r.macaulay_duration, 8));
        obj["modified_duration"] = JsonValue(format_fixed(r.modified_duration, 8));
        obj["convexity"] = JsonValue(format_fixed(r.convexity, 8));
        obj["dv01"] = JsonValue(format_fixed(r.dv01, 8));
        obj["dv01_per_100"] = JsonValue(format_fixed(r.dv01_per_100, 8));

        JsonArray cfs;
        cfs.reserve(r.cash_flows.size());
        for (const auto& cf : r.cash_flows) {
            JsonObject cfo;
            cfo["accrual_start"] = JsonValue(cf.accrual_start.to_string());
            cfo["accrual_end"] = JsonValue(cf.accrual_end.to_string());
            cfo["payment_date"] = JsonValue(cf.payment_date.to_string());
            cfo["coupon"] = JsonValue(cf.coupon.to_string(6));
            cfo["principal"] = JsonValue(cf.principal.to_string(6));
            cfo["total"] = JsonValue(cf.total.to_string(6));
            cfo["remaining_notional"] = JsonValue(cf.remaining_notional.to_string(6));
            cfs.push_back(JsonValue(std::move(cfo)));
        }
        obj["cash_flows"] = JsonValue(std::move(cfs));

        if (item.elasticity.has_value()) {
            const auto& el = *item.elasticity;
            JsonObject elo;
            elo["point_elasticity"] = JsonValue(format_fixed(el.point_elasticity, 8));
            elo["dq_dp"] = JsonValue(format_fixed(el.dq_dp, 6));
            JsonArray shocks;
            shocks.reserve(el.shocks.size());
            for (const auto& sh : el.shocks) {
                JsonObject sho;
                sho["shock_bps"] = JsonValue(sh.shock_bps);
                sho["implied_delta_price"] = JsonValue(format_fixed(sh.implied_delta_price, 6));
                sho["expected_delta_q"] = JsonValue(format_fixed(sh.expected_delta_q, 2));
                sho["proceeds_delta"] = JsonValue(format_fixed(sh.proceeds_delta, 2));
                sho["extrapolated"] = JsonValue(sh.extrapolated);
                shocks.push_back(JsonValue(std::move(sho)));
            }
            elo["shocks"] = JsonValue(std::move(shocks));
            obj["elasticity"] = JsonValue(std::move(elo));
        }

        arr.push_back(JsonValue(std::move(obj)));
    }

    return dump_json(JsonValue(std::move(arr)), 2);
}

} // namespace bond::io
