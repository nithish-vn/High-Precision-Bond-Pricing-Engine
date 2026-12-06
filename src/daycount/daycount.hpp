#pragma once

#include "calendar/civil_date.hpp"
#include "decimal/decimal12.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bond {

enum class DayCountConvention {
    ACT_360,
    ACT_365F,
    ACT_ACT_ISDA,
    ACT_ACT_ICMA,
    THIRTY_360_US,
    THIRTY_E_360
};

DayCountConvention parse_day_count(std::string_view s);
std::string to_string(DayCountConvention dc);

struct RationalSegment {
    int64_t num{0};
    int64_t den{1};

    double to_double() const noexcept {
        return static_cast<double>(num) / static_cast<double>(den);
    }
};

struct DayCountResult {
    std::vector<RationalSegment> segments;

    double to_double() const noexcept {
        double sum = 0.0;
        for (const auto& s : segments) {
            sum += s.to_double();
        }
        return sum;
    }

    Decimal12 to_decimal12() const {
        Decimal12 sum;
        for (const auto& s : segments) {
            Decimal12 n = Decimal12::from_int(s.num);
            Decimal12 d = Decimal12::from_int(s.den);
            sum += (n / d);
        }
        return sum;
    }
};

struct DayCountContext {
    CivilDate ref_start{};
    CivilDate ref_end{};
    int frequency{2};
    bool eom{false};
    bool is_front_stub{true};
};

DayCountResult year_fraction(DayCountConvention conv,
                             const CivilDate& d1,
                             const CivilDate& d2,
                             const DayCountContext& ctx = {});

} // namespace bond
