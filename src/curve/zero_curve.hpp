#pragma once

#include "calendar/civil_date.hpp"

#include <string>
#include <vector>

namespace bond {

struct CurvePoint {
    CivilDate date;
    double discount_factor{1.0};
};

class ZeroCurve {
public:
    ZeroCurve() = default;
    ZeroCurve(std::string id, CivilDate as_of_date, std::vector<CurvePoint> points);

    const std::string& id() const noexcept { return id_; }
    const CivilDate& as_of_date() const noexcept { return as_of_date_; }

    // Discount factor from as_of_date to target_date
    double df(const CivilDate& target_date) const;
    // Discount factor from settlement_date to target_date (normalized by DF(settlement_date))
    double df(const CivilDate& settlement_date, const CivilDate& target_date) const;

    double year_time(const CivilDate& d) const noexcept {
        return static_cast<double>(days_between(as_of_date_, d)) / 365.0;
    }

private:
    std::string id_;
    CivilDate as_of_date_;
    std::vector<double> t_;
    std::vector<double> ln_df_;
};

} // namespace bond
