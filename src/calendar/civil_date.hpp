#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace bond {

struct CivilDate {
    int32_t year{1970};
    uint8_t month{1};
    uint8_t day{1};

    constexpr CivilDate() noexcept = default;
    constexpr CivilDate(int32_t y, uint8_t m, uint8_t d) noexcept : year(y), month(m), day(d) {}

    static CivilDate parse(std::string_view s);
    static CivilDate from_days(int32_t days_since_epoch) noexcept;

    int32_t to_days() const noexcept;
    int weekday() const noexcept; // 1 = Monday ... 7 = Sunday
    bool is_eom() const noexcept;

    CivilDate add_days(int32_t delta) const noexcept;
    CivilDate add_months(int32_t months, bool preserve_eom) const noexcept;
    std::string to_string() const;

    static constexpr bool is_leap_year(int32_t y) noexcept {
        return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    }
    static uint8_t days_in_month(int32_t y, uint8_t m) noexcept;

    constexpr bool operator==(const CivilDate& rhs) const noexcept {
        return year == rhs.year && month == rhs.month && day == rhs.day;
    }
    constexpr bool operator!=(const CivilDate& rhs) const noexcept { return !(*this == rhs); }
    constexpr bool operator<(const CivilDate& rhs) const noexcept {
        if (year != rhs.year) return year < rhs.year;
        if (month != rhs.month) return month < rhs.month;
        return day < rhs.day;
    }
    constexpr bool operator<=(const CivilDate& rhs) const noexcept { return !(rhs < *this); }
    constexpr bool operator>(const CivilDate& rhs) const noexcept { return rhs < *this; }
    constexpr bool operator>=(const CivilDate& rhs) const noexcept { return !(*this < rhs); }
};

inline int32_t days_between(const CivilDate& a, const CivilDate& b) noexcept {
    return b.to_days() - a.to_days();
}

} // namespace bond
