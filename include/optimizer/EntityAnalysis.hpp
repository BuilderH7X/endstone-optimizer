#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace eo {

struct EntityPoint {
    std::uint64_t id;
    int dimension;
    double x;
    double z;
};

struct QueryResult {
    std::vector<std::size_t> positions;
    std::size_t candidates{};
};

// The grid owns no actors. Query results refer to the order of the immutable input.
QueryResult research_radius_query(std::span<const EntityPoint> points, EntityPoint centre,
                                  double radius, bool grid);

struct EntityValidation {
    std::uint64_t attempts{}, matched{}, missing{}, unexpected{}, reordered{};
    bool faulted{};
    bool compare(std::span<const std::size_t> expected, std::span<const std::size_t> actual);
    nlohmann::json report() const;
};

nlohmann::json module_status(bool entity_enabled, bool shadow, const EntityValidation &validation);
bool verified_binary(std::string_view sha256, bool windows);

struct HookClaim {
    std::string_view target;
    std::string_view owner;
};
enum class ActivationBlock { None, NoImplementation, UnverifiedBinary, MissingDependency, UnverifiedTarget, Conflict };
ActivationBlock check_activation(std::string_view module, bool implementation, bool identity_verified,
                                 bool dependencies_ready, std::string_view verified_target,
                                 std::span<const HookClaim> claims);
std::string_view activation_reason(ActivationBlock block);

} // namespace eo
