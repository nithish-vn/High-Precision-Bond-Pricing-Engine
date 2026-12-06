#include "daycount/daycount.hpp"

#include <algorithm>
#include <stdexcept>

namespace bond {

DayCountConvention parse_day_count(std::string_view s) {
    if (s == "ACT/360") return DayCountConvention::ACT_360;
    if (s == "ACT/365F") return DayCountConvention::ACT_365F;
    if (s == "ACT/ACT_ISDA") return DayCountConvention::ACT_ACT_ISDA;
    if (s == "ACT/ACT_ICMA") return DayCountConvention::ACT_ACT_ICMA;
    if (s == "30/360_US") return DayCountConvention::THIRTY_360_US;
    if (s == "30E/360") return DayCountConvention::THIRTY_E_360;
    throw std::invalid_argument("Unknown day_count convention: " + std::string(s));
}

std::string to_string(DayCountConvention dc) {
    switch (dc) {
        case DayCountConvention::ACT_360: return "ACT/360";
        case DayCountConvention::ACT_365F: return "ACT/365F";
        case DayCountConvention::ACT_ACT_ISDA: return "ACT/ACT_ISDA";
        case DayCountConvention::ACT_ACT_ICMA: return "ACT/ACT_ICMA";
        case DayCountConvention::THIRTY_360_US: return "30/360_US";
        case DayCountConvention::THIRTY_E_360: return "30E/360";
    }
    return "ACT/365F";
}

namespace {

bool is_feb_eom(const CivilDate& d) noexcept {
    return d.month == 2 && d.day == CivilDate::days_in_month(d.year, 2);
}

DayCountResult act_act_isda(const CivilDate& d1, const CivilDate& d2) {
    DayCountResult res;
    if (d1 == d2) {
        res.segments.push_back({0, 365});
        return res;
    }
    if (d1.year == d2.year) {
        int64_t den = CivilDate::is_leap_year(d1.year) ? 366 : 365;
        res.segments.push_back({days_between(d1, d2), den});
        return res;
    }

    // First partial year: [d1, (y1+1)-01-01)
    CivilDate next_jan1{d1.year + 1, 1, 1};
    res.segments.push_back({days_between(d1, next_jan1), CivilDate::is_leap_year(d1.year) ? 366 : 365});

    // Full intermediate years
    for (int32_t y = d1.year + 1; y < d2.year; ++y) {
        int64_t days_y = CivilDate::is_leap_year(y) ? 366 : 365;
        res.segments.push_back({days_y, days_y});
    }

    // Final partial year: [y2-01-01, d2)
    CivilDate y2_jan1{d2.year, 1, 1};
    int64_t rem = days_between(y2_jan1, d2);
    if (rem > 0) {
        res.segments.push_back({rem, CivilDate::is_leap_year(d2.year) ? 366 : 365});
    }
    return res;
}

DayCountResult act_act_icma(const CivilDate& d1, const CivilDate& d2, const DayCountContext& ctx) {
    DayCountResult res;
    if (d1 == d2) {
        res.segments.push_back({0, 1});
        return res;
    }
    int freq = ctx.frequency > 0 ? ctx.frequency : 1;
    int months_per_period = 12 / freq;

    CivilDate r1 = ctx.ref_start;
    CivilDate r2 = ctx.ref_end;
    if (r1.year == 1970 && r2.year == 1970) {
        r1 = d1;
        r2 = d2;
    }

    int64_t ref_days = days_between(r1, r2);
    if (ref_days <= 0) {
        throw std::invalid_argument("ACT/ACT_ICMA requires ref_start < ref_end");
    }

    // Regular period or sub-period inside [r1, r2]
    if (d1 >= r1 && d2 <= r2) {
        res.segments.push_back({days_between(d1, d2), static_cast<int64_t>(freq) * ref_days});
        return res;
    }

    // Long stub or multi-period span: split into notional quasi-coupon periods
    // Anchor backwards from r2 if front stub, else forwards from r1
    std::vector<std::pair<CivilDate, CivilDate>> quasi;
    if (ctx.is_front_stub) {
        CivilDate cur_end = r2;
        while (cur_end > d1) {
            CivilDate cur_start = cur_end.add_months(-months_per_period, ctx.eom);
            quasi.emplace_back(cur_start, cur_end);
            cur_end = cur_start;
        }
        std::reverse(quasi.begin(), quasi.end());
    } else {
        CivilDate cur_start = r1;
        while (cur_start < d2) {
            CivilDate cur_end = cur_start.add_months(months_per_period, ctx.eom);
            quasi.emplace_back(cur_start, cur_end);
            cur_start = cur_end;
        }
    }

    for (const auto& [qs, qe] : quasi) {
        CivilDate seg_start = std::max(d1, qs);
        CivilDate seg_end = std::min(d2, qe);
        if (seg_end > seg_start) {
            int64_t q_len = days_between(qs, qe);
            res.segments.push_back({days_between(seg_start, seg_end), static_cast<int64_t>(freq) * q_len});
        }
    }
    return res;
}

} // namespace

DayCountResult year_fraction(DayCountConvention conv,
                             const CivilDate& d1,
                             const CivilDate& d2,
                             const DayCountContext& ctx) {
    if (d2 < d1) {
        auto neg = year_fraction(conv, d2, d1, ctx);
        for (auto& seg : neg.segments) {
            seg.num = -seg.num;
        }
        return neg;
    }

    DayCountResult res;
    switch (conv) {
        case DayCountConvention::ACT_360:
            res.segments.push_back({days_between(d1, d2), 360});
            return res;

        case DayCountConvention::ACT_365F:
            res.segments.push_back({days_between(d1, d2), 365});
            return res;

        case DayCountConvention::ACT_ACT_ISDA:
            return act_act_isda(d1, d2);

        case DayCountConvention::ACT_ACT_ICMA:
            return act_act_icma(d1, d2, ctx);

        case DayCountConvention::THIRTY_360_US: {
            int32_t d1_day = d1.day;
            int32_t d2_day = d2.day;
            if (ctx.eom) {
                if (is_feb_eom(d1) && is_feb_eom(d2)) {
                    d2_day = 30;
                }
                if (is_feb_eom(d1)) {
                    d1_day = 30;
                }
            }
            if (d2_day == 31 && (d1_day == 30 || d1_day == 31)) {
                d2_day = 30;
            }
            if (d1_day == 31) {
                d1_day = 30;
            }
            int64_t num = 360LL * (d2.year - d1.year) + 30LL * (static_cast<int32_t>(d2.month) - static_cast<int32_t>(d1.month)) + (d2_day - d1_day);
            res.segments.push_back({num, 360});
            return res;
        }

        case DayCountConvention::THIRTY_E_360: {
            int32_t d1_day = std::min<int32_t>(d1.day, 30);
            int32_t d2_day = std::min<int32_t>(d2.day, 30);
            int64_t num = 360LL * (d2.year - d1.year) + 30LL * (static_cast<int32_t>(d2.month) - static_cast<int32_t>(d1.month)) + (d2_day - d1_day);
            res.segments.push_back({num, 360});
            return res;
        }
    }
    return res;
}

} // namespace bond
