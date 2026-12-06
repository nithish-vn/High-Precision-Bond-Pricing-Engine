#pragma once

#include "calendar/civil_date.hpp"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace bond {

enum class BusinessDayConvention {
    Following,
    ModifiedFollowing,
    Preceding
};

BusinessDayConvention parse_bdc(std::string_view s);
std::string to_string(BusinessDayConvention bdc);

class Calendar {
public:
    Calendar() = default;
    Calendar(std::vector<int> weekend_days, std::vector<CivilDate> holidays);

    bool is_business_day(const CivilDate& d) const noexcept;
    CivilDate roll(const CivilDate& d, BusinessDayConvention bdc) const noexcept;
    CivilDate add_business_days(const CivilDate& d, int32_t n) const noexcept;

private:
    std::array<bool, 8> is_weekend_{}; // 1..7
    std::vector<int32_t> holiday_days_;
};

} // namespace bond
