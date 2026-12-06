#include "calendar/calendar.hpp"

#include <algorithm>
#include <stdexcept>

namespace bond {

BusinessDayConvention parse_bdc(std::string_view s) {
    if (s == "Following") return BusinessDayConvention::Following;
    if (s == "ModifiedFollowing") return BusinessDayConvention::ModifiedFollowing;
    if (s == "Preceding") return BusinessDayConvention::Preceding;
    throw std::invalid_argument("Unknown business_day_convention: " + std::string(s));
}

std::string to_string(BusinessDayConvention bdc) {
    switch (bdc) {
        case BusinessDayConvention::Following: return "Following";
        case BusinessDayConvention::ModifiedFollowing: return "ModifiedFollowing";
        case BusinessDayConvention::Preceding: return "Preceding";
    }
    return "Following";
}

Calendar::Calendar(std::vector<int> weekend_days, std::vector<CivilDate> holidays) {
    for (int wd : weekend_days) {
        if (wd < 1 || wd > 7) {
            throw std::invalid_argument("Weekend day must be in 1..7");
        }
        is_weekend_[static_cast<size_t>(wd)] = true;
    }
    holiday_days_.reserve(holidays.size());
    for (const auto& h : holidays) {
        holiday_days_.push_back(h.to_days());
    }
    std::sort(holiday_days_.begin(), holiday_days_.end());
    holiday_days_.erase(std::unique(holiday_days_.begin(), holiday_days_.end()), holiday_days_.end());
}

bool Calendar::is_business_day(const CivilDate& d) const noexcept {
    if (is_weekend_[static_cast<size_t>(d.weekday())]) {
        return false;
    }
    int32_t days = d.to_days();
    return !std::binary_search(holiday_days_.begin(), holiday_days_.end(), days);
}

CivilDate Calendar::roll(const CivilDate& d, BusinessDayConvention bdc) const noexcept {
    if (is_business_day(d)) {
        return d;
    }
    if (bdc == BusinessDayConvention::Following) {
        CivilDate cur = d;
        while (!is_business_day(cur)) {
            cur = cur.add_days(1);
        }
        return cur;
    }
    if (bdc == BusinessDayConvention::Preceding) {
        CivilDate cur = d;
        while (!is_business_day(cur)) {
            cur = cur.add_days(-1);
        }
        return cur;
    }
    // ModifiedFollowing: move forward unless it crosses into a new month, then move backward
    CivilDate cur = d;
    while (!is_business_day(cur)) {
        cur = cur.add_days(1);
    }
    if (cur.month != d.month) {
        cur = d;
        while (!is_business_day(cur)) {
            cur = cur.add_days(-1);
        }
    }
    return cur;
}

CivilDate Calendar::add_business_days(const CivilDate& d, int32_t n) const noexcept {
    CivilDate cur = d;
    if (n > 0) {
        int32_t rem = n;
        while (rem > 0) {
            cur = cur.add_days(1);
            if (is_business_day(cur)) {
                --rem;
            }
        }
    } else if (n < 0) {
        int32_t rem = -n;
        while (rem > 0) {
            cur = cur.add_days(-1);
            if (is_business_day(cur)) {
                --rem;
            }
        }
    }
    return cur;
}

} // namespace bond
