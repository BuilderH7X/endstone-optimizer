#pragma once

#include "optimizer/Advisor.hpp"

#include <vector>

namespace eo {
nlohmann::json inspect_pack(const std::filesystem::path &pack);
nlohmann::json inspect_pack_dependencies(const std::vector<std::filesystem::path> &packs);
#ifdef _WIN32
nlohmann::json optimize_packs(const std::filesystem::path &bds, const std::filesystem::path &input,
                              const std::filesystem::path &workspace);
#endif
} // namespace eo
