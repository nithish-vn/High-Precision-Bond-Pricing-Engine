#include "elasticity/demand_model.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace bond {

DemandModelType parse_demand_model_type(std::string_view s) {
    if (s == "constant_elasticity") return DemandModelType::ConstantElasticity;
    if (s == "logistic") return DemandModelType::Logistic;
    throw std::invalid_argument("Unknown demand model: " + std::string(s));
}

std::string to_string(DemandModelType t) {
    switch (t) {
        case DemandModelType::ConstantElasticity: return "constant_elasticity";
        case DemandModelType::Logistic: return "logistic";
    }
    return "constant_elasticity";
}

DemandModel::DemandModel(const DemandSpec& spec) : type_(spec.model) {
    if (spec.observations.size() < 3) {
        throw std::invalid_argument("Demand model requires at least 3 observations");
    }

    min_p_ = spec.observations[0].clean_price;
    max_p_ = spec.observations[0].clean_price;
    double max_q = spec.observations[0].quantity;
    for (const auto& obs : spec.observations) {
        if (!std::isfinite(obs.clean_price) || obs.clean_price <= 0.0) {
            throw std::invalid_argument("Demand observation clean_price must be positive");
        }
        if (!std::isfinite(obs.quantity) || obs.quantity <= 0.0) {
            throw std::invalid_argument("Demand observation quantity must be positive");
        }
        min_p_ = std::min(min_p_, obs.clean_price);
        max_p_ = std::max(max_p_, obs.clean_price);
        max_q = std::max(max_q, obs.quantity);
    }
    if (max_p_ - min_p_ < 1e-12) {
        throw std::invalid_argument("Demand observations must have distinct clean_price values");
    }

    if (type_ == DemandModelType::ConstantElasticity) {
        double mean_x = 0.0;
        double mean_y = 0.0;
        const double n = static_cast<double>(spec.observations.size());
        for (const auto& obs : spec.observations) {
            mean_x += std::log(obs.clean_price);
            mean_y += std::log(obs.quantity);
        }
        mean_x /= n;
        mean_y /= n;

        double sxx = 0.0;
        double sxy = 0.0;
        for (const auto& obs : spec.observations) {
            double dx = std::log(obs.clean_price) - mean_x;
            double dy = std::log(obs.quantity) - mean_y;
            sxx += dx * dx;
            sxy += dx * dy;
        }
        if (sxx <= 0.0) {
            throw std::invalid_argument("Degenerate price variance in constant_elasticity fit");
        }
        eps_ = sxy / sxx;
        double ln_a = mean_y - eps_ * mean_x;
        A_ = std::exp(ln_a);
    } else {
        // Logistic: Q(P) = q_max / (1 + exp(k * (P - p0))), k > 0
        auto eval_sse = [&](double qm, double kv, double p0v) -> double {
            double sse = 0.0;
            for (const auto& obs : spec.observations) {
                double e = std::exp(std::clamp(kv * (obs.clean_price - p0v), -60.0, 60.0));
                double pred = qm / (1.0 + e);
                double r = obs.quantity - pred;
                sse += r * r;
            }
            return sse;
        };

        double best_sse = std::numeric_limits<double>::infinity();
        double best_qm = max_q * 1.25;
        double best_k = 0.2;
        double best_p0 = 0.5 * (min_p_ + max_p_);

        const double qm_mults[] = {1.05, 1.15, 1.3, 1.6, 2.2, 3.0};
        const double k_vals[] = {0.02, 0.08, 0.2, 0.5, 1.2, 2.5};
        for (double mult : qm_mults) {
            double qm = max_q * mult;
            for (double kv : k_vals) {
                for (int s = 0; s <= 4; ++s) {
                    double p0v = min_p_ + (max_p_ - min_p_) * (static_cast<double>(s) / 4.0);
                    double sse = eval_sse(qm, kv, p0v);
                    if (sse < best_sse) {
                        best_sse = sse;
                        best_qm = qm;
                        best_k = kv;
                        best_p0 = p0v;
                    }
                }
            }
        }

        // Damped Gauss-Newton (Levenberg-Marquardt) on (q_max, k, p0)
        double qm = best_qm;
        double kv = best_k;
        double p0v = best_p0;
        double lambda = 1e-3;
        double cur_sse = best_sse;

        for (int iter = 0; iter < 80; ++iter) {
            double jtj[3][3] = {};
            double jtr[3] = {};

            for (const auto& obs : spec.observations) {
                double z = std::clamp(kv * (obs.clean_price - p0v), -60.0, 60.0);
                double e = std::exp(z);
                double denom = 1.0 + e;
                double pred = qm / denom;
                double r = obs.quantity - pred;

                // Jacobian of pred w.r.t. (q_max, k, p0)
                double j0 = 1.0 / denom;
                double j1 = -qm * e * (obs.clean_price - p0v) / (denom * denom);
                double j2 = qm * e * kv / (denom * denom);
                double j[3] = {j0, j1, j2};

                for (int a = 0; a < 3; ++a) {
                    jtr[a] += j[a] * r;
                    for (int b = 0; b < 3; ++b) {
                        jtj[a][b] += j[a] * j[b];
                    }
                }
            }

            for (int a = 0; a < 3; ++a) {
                jtj[a][a] *= (1.0 + lambda);
                jtj[a][a] += 1e-12;
            }

            // Solve 3x3 linear system via Gaussian elimination with partial pivoting
            double mat[3][4] = {
                {jtj[0][0], jtj[0][1], jtj[0][2], jtr[0]},
                {jtj[1][0], jtj[1][1], jtj[1][2], jtr[1]},
                {jtj[2][0], jtj[2][1], jtj[2][2], jtr[2]}
            };
            bool ok = true;
            for (int col = 0; col < 3; ++col) {
                int piv = col;
                for (int row = col + 1; row < 3; ++row) {
                    if (std::abs(mat[row][col]) > std::abs(mat[piv][col])) piv = row;
                }
                if (std::abs(mat[piv][col]) < 1e-18) {
                    ok = false;
                    break;
                }
                if (piv != col) {
                    for (int c = col; c < 4; ++c) std::swap(mat[col][c], mat[piv][c]);
                }
                for (int row = col + 1; row < 3; ++row) {
                    double factor = mat[row][col] / mat[col][col];
                    for (int c = col; c < 4; ++c) mat[row][c] -= factor * mat[col][c];
                }
            }
            if (!ok) {
                lambda *= 10.0;
                continue;
            }
            double delta[3] = {};
            for (int row = 2; row >= 0; --row) {
                double sum = mat[row][3];
                for (int c = row + 1; c < 3; ++c) sum -= mat[row][c] * delta[c];
                delta[row] = sum / mat[row][row];
            }

            double n_qm = qm + delta[0];
            double n_k = kv + delta[1];
            double n_p0 = p0v + delta[2];
            if (n_qm <= max_q * 1.001 || n_k <= 1e-6) {
                lambda *= 10.0;
                continue;
            }

            double next_sse = eval_sse(n_qm, n_k, n_p0);
            if (next_sse < cur_sse) {
                double rel = std::abs(cur_sse - next_sse) / std::max(1.0, cur_sse);
                qm = n_qm;
                kv = n_k;
                p0v = n_p0;
                cur_sse = next_sse;
                lambda = std::max(1e-9, lambda * 0.3);
                if (rel < 1e-12) break;
            } else {
                lambda *= 10.0;
            }
        }

        q_max_ = qm;
        k_ = kv;
        p0_ = p0v;
    }
}

double DemandModel::predict_q(double clean_price_per_100) const {
    if (clean_price_per_100 <= 0.0) {
        throw std::invalid_argument("clean_price_per_100 must be positive");
    }
    if (type_ == DemandModelType::ConstantElasticity) {
        return A_ * std::pow(clean_price_per_100, eps_);
    }
    double z = std::clamp(k_ * (clean_price_per_100 - p0_), -60.0, 60.0);
    return q_max_ / (1.0 + std::exp(z));
}

double DemandModel::dq_dp(double clean_price_per_100) const {
    double q = predict_q(clean_price_per_100);
    if (type_ == DemandModelType::ConstantElasticity) {
        return eps_ * q / clean_price_per_100;
    }
    return -k_ * q * (1.0 - q / q_max_);
}

double DemandModel::point_elasticity(double clean_price_per_100) const {
    double q = predict_q(clean_price_per_100);
    if (q <= 0.0) return 0.0;
    return (clean_price_per_100 / q) * dq_dp(clean_price_per_100);
}

ElasticityResult DemandModel::evaluate_shocks(double clean_price_per_100,
                                              double dirty_price_per_100,
                                              double mod_duration,
                                              double convexity,
                                              const std::vector<double>& shocks_bps) const {
    ElasticityResult res;
    res.dq_dp = dq_dp(clean_price_per_100);
    res.point_elasticity = point_elasticity(clean_price_per_100);

    const double q0 = predict_q(clean_price_per_100);
    const double proceeds0 = (clean_price_per_100 / 100.0) * q0;

    res.shocks.reserve(shocks_bps.size());
    for (double bps : shocks_bps) {
        double dy = bps * 1e-4;
        double dp = dirty_price_per_100 * (-mod_duration * dy + 0.5 * convexity * dy * dy);
        double p_new = std::max(1e-6, clean_price_per_100 + dp);
        double q_new = predict_q(p_new);
        double dq = q_new - q0;
        double proceeds_new = (p_new / 100.0) * q_new;

        ShockImpact si;
        si.shock_bps = bps;
        si.implied_delta_price = dp;
        si.expected_delta_q = dq;
        si.proceeds_delta = proceeds_new - proceeds0;
        si.extrapolated = (p_new < min_p_ || p_new > max_p_);
        res.shocks.push_back(si);
    }
    return res;
}

} // namespace bond
