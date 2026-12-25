#include "optimizer/EntityAnalysis.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <tuple>

#include <nlohmann/json.hpp>

namespace eo {
namespace {
constexpr double cell_size = 16;
constexpr double world_limit = 32'000'000;
bool valid(EntityPoint point) {
    return std::abs(point.x) <= world_limit && std::abs(point.z) <= world_limit;
}
int cell(double position) { return static_cast<int>(std::floor(position / cell_size)); }
} // namespace

QueryResult research_radius_query(std::span<const EntityPoint> points, EntityPoint centre,
                                  double radius, bool grid) {
    QueryResult result;
    if (!valid(centre) || !std::isfinite(radius) || radius < 0 || radius > 256 || points.size() > 8192)
        return result;
    const auto include = [&](std::size_t i) {
        ++result.candidates;
        const auto &p = points[i];
        const double dx = p.x - centre.x;
        const double dz = p.z - centre.z;
        if (valid(p) && p.dimension == centre.dimension && dx * dx + dz * dz <= radius * radius)
            result.positions.push_back(i);
    };
    if (!grid) {
        for (std::size_t i = 0; i < points.size(); ++i) include(i);
        return result;
    }
    std::unordered_map<std::uint64_t, std::vector<std::size_t>> cells;
    cells.reserve(points.size() / 4 + 1);
    const auto pack_cell = [](int cx, int cz) noexcept {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cx)) << 32) |
               static_cast<std::uint32_t>(cz);
    };
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto &p = points[i];
        if (p.dimension == centre.dimension && valid(p)) cells[pack_cell(cell(p.x), cell(p.z))].push_back(i);
    }
    for (int x = cell(centre.x - radius); x <= cell(centre.x + radius); ++x) {
        for (int z = cell(centre.z - radius); z <= cell(centre.z + radius); ++z) {
            if (const auto found = cells.find(pack_cell(x, z)); found != cells.end())
                for (auto i : found->second) include(i);
        }
    }
    std::sort(result.positions.begin(), result.positions.end());
    return result;
}

bool EntityValidation::compare(std::span<const std::size_t> expected, std::span<const std::size_t> actual) {
    ++attempts;
    if (std::ranges::equal(expected, actual)) {
        ++matched;
        return true;
    }
    faulted = true;
    std::vector<std::size_t> a(expected.begin(), expected.end());
    std::vector<std::size_t> b(actual.begin(), actual.end());
    std::ranges::sort(a);
    std::ranges::sort(b);
    std::vector<std::size_t> difference;
    difference.reserve(std::max(a.size(), b.size()));
    std::ranges::set_difference(a, b, std::back_inserter(difference));
    const auto lost = difference.size();
    difference.clear();
    std::ranges::set_difference(b, a, std::back_inserter(difference));
    missing += lost;
    unexpected += difference.size();
    if (!lost && difference.empty()) ++reordered;
    return false;
}

nlohmann::json EntityValidation::report() const {
    return {{"attempts", attempts}, {"matched", matched}, {"missing", missing},
            {"unexpected", unexpected}, {"reordered", reordered}, {"faulted", faulted}};
}

bool verified_binary(std::string_view sha256, bool windows) {
    return sha256 == (windows
        ? "1dd638ca380b1f30156a814e7bf568932f04f977b504601817961f782609dc4e"
        : "ae606d06f9803b4e56b6af7ae15fdc149736fb27096221a0ec082881e897b067");
}

ActivationBlock check_activation(std::string_view module, bool implementation, bool identity_verified,
                                 bool dependencies_ready, std::string_view verified_target,
                                 std::span<const HookClaim> claims) {
    if (!implementation) return ActivationBlock::NoImplementation;
    if (!identity_verified) return ActivationBlock::UnverifiedBinary;
    if (!dependencies_ready) return ActivationBlock::MissingDependency;
    if (verified_target.empty()) return ActivationBlock::UnverifiedTarget;
    for (const auto &claim : claims) {
        if (claim.target == verified_target && claim.owner != module) return ActivationBlock::Conflict;
    }
    return ActivationBlock::None;
}

std::string_view activation_reason(ActivationBlock block) {
    switch (block) {
    case ActivationBlock::None: return "eligible";
    case ActivationBlock::NoImplementation: return "no verified implementation";
    case ActivationBlock::UnverifiedBinary: return "binary identity could not be verified";
    case ActivationBlock::MissingDependency: return "required capability or dependency unavailable";
    case ActivationBlock::UnverifiedTarget: return "target identity could not be verified";
    case ActivationBlock::Conflict: return "target is owned by another module";
    }
    return "unknown activation status";
}

nlohmann::json module_status(bool entity_enabled, bool shadow, const EntityValidation &validation) {
    return {{"schema_version", 1}, {"active_engine_modules", 0},
        {"native_hook_conflicts", {{"owned_targets", 0}, {"third_party_detection", nullptr}}},
        {"engine_activation_gate", activation_reason(check_activation({}, false, false, false, {}, {}))},
        {"configuration", {{"entity_observation", entity_enabled}, {"shadow_validation", shadow}}},
        {"validation", validation.report()},
        {"modules", nlohmann::json::array({
            {{"id", "entity-observation"}, {"version", "0.3.0"}, {"scope", "diagnostics"},
             {"capability", "Endstone Level::getActors"}, {"state", validation.faulted ? "faulted" :
                 (entity_enabled ? "enabled" : "disabled")}},
            {{"id", "snapshot-grid"}, {"version", "0.3.0"}, {"state", "research_only"},
             {"reason", "Immutable point query; no Bedrock query or lifecycle integration"}},
            {{"id", "entity-query"}, {"state", "unavailable"}, {"reason", "No verified interception or result semantics"}},
            {{"id", "chunk-work"}, {"state", "unavailable"},
             {"reason", "No supported chunk ownership, snapshot and commit interface"}},
            {{"id", "chunk-publishing"}, {"state", "unavailable"},
             {"reason", "No supported per-recipient publish preparation and ordered commit interface"}},
            {{"id", "script-dimension"}, {"state", "unavailable"},
             {"reason", "No verified Script API dimension resolver extension point"}},
            {{"id", "script-result-conversion"}, {"state", "unavailable"},
             {"reason", "No verified Script API wrapper lifetime or conversion contract"}},
            {{"id", "collision"}, {"state", "unavailable"}, {"reason", "No verified collision observation or replacement"}},
            {{"id", "ai"}, {"state", "unavailable"}, {"reason", "No verified native goal hotspot or public replacement API"}},
            {{"id", "pathfinding"}, {"state", "unavailable"}, {"reason", "No verified navigation replacement contract"}}
        })}};
}
} // namespace eo
