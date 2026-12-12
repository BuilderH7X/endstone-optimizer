#pragma once

#include "optimizer/Advisor.hpp"

namespace eo {
nlohmann::json inspect_pack(const std::filesystem::path &pack);
#ifdef _WIN32
nlohmann::json optimize_packs(const std::filesystem::path &bds, const std::filesystem::path &input,
                              const std::filesystem::path &workspace);
#endif
} // namespace eo
