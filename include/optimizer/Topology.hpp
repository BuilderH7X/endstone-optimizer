#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>

namespace eo {
// Snapshot of the OS view at plugin startup. Unknown limits are encoded as null.
nlohmann::json cpu_topology();
nlohmann::json system_memory();
// Read-only storage capacity snapshot (no destructive disk benchmark performed).
nlohmann::json storage_info(const std::filesystem::path &path = {});
// Privacy-conscious hardware profile combining CPU, memory, storage, and capacity tier.
nlohmann::json hardware_profile(const std::filesystem::path &storage_path = {});
} // namespace eo
