#include "optimizer/ChunkPlan.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace eo {
namespace {
constexpr int max_chunk = 1000000;

int chunk_index(std::int64_t block) {
    constexpr std::int64_t edge = 16LL * max_chunk;
    if (block < -edge || block > edge + 15) throw std::runtime_error("Center is outside the supported block range");
    return static_cast<int>(block / 16 - (block % 16 < 0 ? 1 : 0));
}

struct Offset {
    int distance, x, z;
    auto key() const { return std::tie(distance, x, z); }
};
} // namespace

nlohmann::json chunk_plan(std::int64_t block_x, std::int64_t block_z, std::string_view mode,
                          int limit, std::string_view shape) {
    const bool exact = mode == "exact";
    const bool circle = shape == "circle";
    if ((!exact && mode != "radius") || (!circle && shape != "square") ||
        limit < (exact ? 1 : 0) || limit > (exact ? 5000 : 64))
        throw std::runtime_error("Use exact count 1-5000 or radius 0-64 with circle or square");
    const int center_x = chunk_index(block_x);
    const int center_z = chunk_index(block_z);
    int extent = limit;
    if (exact) {
        extent = 0;
        while (extent * extent < limit) ++extent;
    }
    std::vector<Offset> candidates;
    candidates.reserve(static_cast<std::size_t>((2 * extent + 1) * (2 * extent + 1)));
    for (int x = -extent; x <= extent; ++x) {
        for (int z = -extent; z <= extent; ++z) {
            const int distance = circle ? x * x + z * z : std::max(std::abs(x), std::abs(z));
            if (!circle || distance <= extent * extent) candidates.push_back({distance, x, z});
        }
    }
    std::ranges::sort(candidates, [](const auto &a, const auto &b) { return a.key() < b.key(); });
    if (exact) candidates.resize(static_cast<std::size_t>(limit));
    auto coordinates = nlohmann::json::array();
    for (const auto &offset : candidates) {
        const auto x = center_x + offset.x, z = center_z + offset.z;
        if (std::abs(x) > max_chunk || std::abs(z) > max_chunk)
            throw std::runtime_error("Plan extends beyond the supported chunk range");
        coordinates.push_back({x, z});
    }
    return {{"schema_version", 1}, {"mode", mode}, {"shape", shape},
            {"center_chunk", {center_x, center_z}}, {"includes_center", true},
            {"requested_count", candidates.size()}, {"coordinates", std::move(coordinates)}};
}
} // namespace eo
