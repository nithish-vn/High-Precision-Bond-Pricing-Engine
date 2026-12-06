#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace bond::io {

std::string sha256_hex(std::string_view data);

} // namespace bond::io
