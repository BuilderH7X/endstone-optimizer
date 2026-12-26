#pragma once

#include <cstdint>
#include <string_view>

#include <nlohmann/json.hpp>

namespace eo {
nlohmann::json chunk_plan(std::int64_t block_x, std::int64_t block_z, std::string_view mode,
                          int limit, std::string_view shape);
} // namespace eo
