#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace bond {

enum class DemandModelType {
    ConstantElasticity,
    Logistic
};

DemandModelType parse_demand_model_type(std::string_view s);
std::string to_string(DemandModelType t);

struct DemandObservation {
    double clean_price{0.0};
    double quantity{0.0};
};

struct DemandSpec {
    DemandModelType model{DemandModelType::ConstantElasticity};
    std::vector<DemandObservation> observations;
    std::vector<double> yield_shocks_bps;
};

struct ShockImpact {
    double shock_bps{0.0};
    double implied_delta_price{0.0};
    double expected_delta_q{0.0};
    double proceeds_delta{0.0};
    bool extrapolated{false};
};

struct ElasticityResult {
    double point_elasticity{0.0};
    double dq_dp{0.0};
    std::vector<ShockImpact> shocks;
};

class DemandModel {
public:
    DemandModel() = default;
    explicit DemandModel(const DemandSpec& spec);

    double predict_q(double clean_price_per_100) const;
    double dq_dp(double clean_price_per_100) const;
    double point_elasticity(double clean_price_per_100) const;

    ElasticityResult evaluate_shocks(double clean_price_per_100,
                                     double dirty_price_per_100,
                                     double mod_duration,
                                     double convexity,
                                     const std::vector<double>& shocks_bps) const;

    double min_observed_price() const noexcept { return min_p_; }
    double max_observed_price() const noexcept { return max_p_; }

private:
    DemandModelType type_{DemandModelType::ConstantElasticity};
    double min_p_{0.0};
    double max_p_{0.0};

    // Constant elasticity: Q = A * P^eps
    double A_{0.0};
    double eps_{0.0};

    // Logistic: Q = q_max / (1 + exp(k * (P - p0)))
    double q_max_{0.0};
    double k_{0.0};
    double p0_{0.0};
};

} // namespace bond
