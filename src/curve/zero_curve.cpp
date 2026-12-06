#include "curve/zero_curve.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace bond {

ZeroCurve::ZeroCurve(std::string id, CivilDate as_of_date, std::vector<CurvePoint> points)
    : id_(std::move(id)), as_of_date_(as_of_date) {
    if (points.empty()) {
        throw std::invalid_argument("ZeroCurve '" + id_ + "' must not be empty");
    }

    t_.reserve(points.size());
    ln_df_.reserve(points.size());

    if (points[0].date != as_of_date_) {
        throw std::invalid_argument("ZeroCurve '" + id_ + "' must start at as_of_date (t0 = 0), got " +
                                    points[0].date.to_string());
    }
    if (std::abs(points[0].discount_factor - 1.0) > 1e-12) {
        throw std::invalid_argument("ZeroCurve '" + id_ + "' must have DF(0) = 1.0");
    }

    for (size_t i = 0; i < points.size(); ++i) {
        double ti = static_cast<double>(days_between(as_of_date_, points[i].date)) / 365.0;
        double dfi = points[i].discount_factor;
        if (!std::isfinite(dfi) || dfi <= 0.0) {
            throw std::invalid_argument("ZeroCurve '" + id_ + "' has non-positive or non-finite DF at " +
                                        points[i].date.to_string());
        }
        if (i > 0) {
            if (ti <= t_.back()) {
                throw std::invalid_argument("ZeroCurve '" + id_ + "' dates must be strictly increasing at " +
                                            points[i].date.to_string());
            }
            if (dfi > points[i - 1].discount_factor) {
                throw std::invalid_argument("ZeroCurve '" + id_ + "' discount factors must be non-increasing at " +
                                            points[i].date.to_string());
            }
        }
        t_.push_back(ti);
        ln_df_.push_back(std::log(dfi));
    }
}

double ZeroCurve::df(const CivilDate& target_date) const {
    if (t_.empty()) {
        throw std::logic_error("Empty ZeroCurve");
    }
    double t = year_time(target_date);
    if (t <= t_.front()) {
        return 1.0;
    }
    if (t >= t_.back()) {
        if (t_.size() == 1) {
            return std::exp(ln_df_.back());
        }
        size_t n = t_.size();
        double slope = (ln_df_[n - 1] - ln_df_[n - 2]) / (t_[n - 1] - t_[n - 2]);
        return std::exp(ln_df_[n - 1] + slope * (t - t_[n - 1]));
    }

    auto it = std::upper_bound(t_.begin(), t_.end(), t);
    size_t idx = static_cast<size_t>(it - t_.begin()) - 1;
    double w = (t - t_[idx]) / (t_[idx + 1] - t_[idx]);
    double ln_val = ln_df_[idx] + w * (ln_df_[idx + 1] - ln_df_[idx]);
    return std::exp(ln_val);
}

double ZeroCurve::df(const CivilDate& settlement_date, const CivilDate& target_date) const {
    if (target_date <= settlement_date) {
        return 1.0;
    }
    double df_settle = df(settlement_date);
    double df_target = df(target_date);
    return df_target / df_settle;
}

} // namespace bond
