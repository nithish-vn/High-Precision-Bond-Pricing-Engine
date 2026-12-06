#pragma once

#include "elasticity/demand_model.hpp"
#include "pricing/bond_pricer.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bond::io {

std::string read_text_file(const std::string& path);
void write_text_file(const std::string& path, std::string_view content);

MarketData parse_market_json(std::string_view json_text);
std::vector<BondSpec> parse_bonds_json(std::string_view json_text);
DemandSpec parse_demand_json(std::string_view json_text);

struct CombinedBondOutput {
    BondPricingResult pricing;
    std::optional<ElasticityResult> elasticity;
};

std::string serialize_results_json(const std::vector<CombinedBondOutput>& results);

} // namespace bond::io
