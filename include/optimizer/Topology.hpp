#pragma once

#include <nlohmann/json_fwd.hpp>

namespace eo {
// Snapshot of the OS view at plugin startup. Unknown limits are encoded as null.
nlohmann::json cpu_topology();
} // namespace eo
