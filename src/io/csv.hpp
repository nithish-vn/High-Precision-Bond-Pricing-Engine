#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace bond::io {

std::vector<std::vector<std::string>> parse_csv(std::string_view input);
std::string dump_csv(const std::vector<std::vector<std::string>>& rows);

} // namespace bond::io
