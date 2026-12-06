#include "calendar/civil_date.hpp"

#include <cstdio>
#include <stdexcept>

namespace bond {

namespace {

// Howard Hinnant's days_from_civil: days since 1970-01-01
constexpr int32_t hinnant_days_from_civil(int32_t y, uint32_t m, uint32_t d) noexcept {
    y -= (m <= 2) ? 1 : 0;
    const int32_t era = (y >= 0 ? y : y - 399) / 400;
    const uint32_t yoe = static_cast<uint32_t>(y - era * 400);
    const uint32_t doy = (153 * (m + (m > 2 ? static_cast<uint32_t>(-3) : 9)) + 2) / 5 + d - 1;
    const uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int32_t>(doe) - 719468;
}

// Howard Hinnant's civil_from_days
constexpr CivilDate hinnant_civil_from_days(int32_t z) noexcept {
    z += 719468;
    const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    const uint32_t doe = static_cast<uint32_t>(z - era * 146097);
    const uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int32_t y = static_cast<int32_t>(yoe) + era * 400;
    const uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const uint32_t mp = (5 * doy + 2) / 153;
    const uint32_t d = doy - (153 * mp + 2) / 5 + 1;
    const uint32_t m = mp + (mp < 10 ? 3 : static_cast<uint32_t>(-9));
    return CivilDate{y + (m <= 2 ? 1 : 0), static_cast<uint8_t>(m), static_cast<uint8_t>(d)};
}

} // namespace

uint8_t CivilDate::days_in_month(int32_t y, uint8_t m) noexcept {
    static constexpr uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 0;
    if (m == 2 && is_leap_year(y)) return 29;
    return kDays[m - 1];
}

CivilDate CivilDate::parse(std::string_view s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') {
        throw std::invalid_argument("Invalid YYYY-MM-DD date: " + std::string(s));
    }
    auto parse_digits = [&](size_t pos, size_t len) -> int32_t {
        int32_t val = 0;
        for (size_t i = 0; i < len; ++i) {
            char c = s[pos + i];
            if (c < '0' || c > '9') {
                throw std::invalid_argument("Invalid digit in date: " + std::string(s));
            }
            val = val * 10 + (c - '0');
        }
        return val;
    };

    int32_t y = parse_digits(0, 4);
    int32_t m = parse_digits(5, 2);
    int32_t d = parse_digits(8, 2);
    if (m < 1 || m > 12) {
        throw std::invalid_argument("Month out of range in date: " + std::string(s));
    }
    uint8_t dim = days_in_month(y, static_cast<uint8_t>(m));
    if (d < 1 || d > dim) {
        throw std::invalid_argument("Day out of range in date: " + std::string(s));
    }
    return CivilDate{y, static_cast<uint8_t>(m), static_cast<uint8_t>(d)};
}

CivilDate CivilDate::from_days(int32_t days_since_epoch) noexcept {
    return hinnant_civil_from_days(days_since_epoch);
}

int32_t CivilDate::to_days() const noexcept {
    return hinnant_days_from_civil(year, month, day);
}

int CivilDate::weekday() const noexcept {
    // 1970-01-01 (day 0) was Thursday (4). 1=Mon..7=Sun.
    int32_t z = to_days();
    int w = ((z + 3) % 7 + 7) % 7 + 1;
    return w;
}

bool CivilDate::is_eom() const noexcept {
    return day == days_in_month(year, month);
}

CivilDate CivilDate::add_days(int32_t delta) const noexcept {
    return from_days(to_days() + delta);
}

CivilDate CivilDate::add_months(int32_t months, bool preserve_eom) const noexcept {
    bool was_eom = is_eom();
    int32_t total_months = year * 12 + (static_cast<int32_t>(month) - 1) + months;
    int32_t new_year = total_months >= 0 ? (total_months / 12) : ((total_months - 11) / 12);
    int32_t new_month = total_months - new_year * 12 + 1;
    uint8_t dim = days_in_month(new_year, static_cast<uint8_t>(new_month));
    uint8_t new_day = (preserve_eom && was_eom) ? dim : (day > dim ? dim : day);
    return CivilDate{new_year, static_cast<uint8_t>(new_month), new_day};
}

std::string CivilDate::to_string() const {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02u-%02u", year, static_cast<unsigned>(month),
                  static_cast<unsigned>(day));
    return std::string(buf);
}

} // namespace bond
