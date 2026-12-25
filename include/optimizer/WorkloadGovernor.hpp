#pragma once

#include "optimizer/AddonEngine.hpp"
#include "optimizer/Core.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace eo {

enum class EntityCategory : std::uint8_t {
    Player,
    Animal,
    Monster,
    Villager,
    MobOther,
    Item,
    Projectile,
    Vehicle,
    Custom,
    Other,
};
std::string_view name(EntityCategory cat);

enum class ClassificationSource : std::uint8_t {
    EndstoneSdk,
    MetadataInferred,
    CustomNamespace,
};
std::string_view name(ClassificationSource src);

struct EntityClassification {
    EntityCategory category = EntityCategory::Other;
    ClassificationSource source = ClassificationSource::MetadataInferred;
};

EntityClassification classify_entity(std::string_view type, bool is_player, bool is_item, bool is_mob);

enum class GovernorMode : std::uint8_t {
    Disabled,
    Monitoring,
    Advisory,
    Adaptive,
};
std::string_view name(GovernorMode mode);
std::optional<GovernorMode> parse_governor_mode(std::string_view text);

enum class IncidentState : std::uint8_t {
    Detected,
    Active,
    Recovering,
    Resolved,
    Dismissed,
};
std::string_view name(IncidentState state);

enum class HotspotState : std::uint8_t {
    Active,
    Resolved,
    Dismissed,
};
std::string_view name(HotspotState state);

// Immutable owned actor sample captured on the primary server thread (zero Endstone pointers retained).
struct ActorSample {
    std::uint64_t runtime_id = 0;
    std::string type;
    std::string dimension;
    double x = 0.0;
    double z = 0.0;
    double speed_sq = 0.0;
    bool is_player = false;
    bool is_item = false;
    bool is_mob = false;
    bool valid = true;
};

struct RegionKey {
    std::string dimension;
    int rx = 0;
    int rz = 0;
    bool operator==(const RegionKey &other) const = default;
};

struct RegionKeyHash {
    std::size_t operator()(const RegionKey &k) const noexcept {
        std::size_t h = std::hash<std::string>{}(k.dimension);
        const std::uint64_t xz = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.rx)) << 32) |
                                 static_cast<std::uint32_t>(k.rz);
        h ^= std::hash<std::uint64_t>{}(xz) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    }
};

struct EntitySnapshot {
    double uptime_s = 0.0;
    std::int64_t timestamp_ms = 0;
    std::size_t total_in_level = 0;
    std::size_t observed_count = 0;
    std::size_t duplicates_skipped = 0;
    std::size_t invalid_skipped = 0;
    std::size_t moving_count = 0;
    std::size_t player_count = 0;
    std::size_t omitted_types = 0;
    std::size_t omitted_regions = 0;
    std::size_t peak_region_density = 0;
    std::int64_t net_delta = 0; // observed_count - previous observed_count (NOT exact spawn rate)
    bool complete = false;
    std::map<std::string, std::size_t> by_type;
    std::map<std::string, std::size_t> by_category;
    std::map<std::string, std::size_t> by_dimension;
    std::unordered_map<RegionKey, std::size_t, RegionKeyHash> regions;
    std::unordered_map<RegionKey, std::map<std::string, std::size_t>, RegionKeyHash> region_categories;
    std::string peak_dimension;
    int peak_region_x = 0;
    int peak_region_z = 0;
};

struct EntityHotspot {
    std::string hotspot_id;
    std::string dimension;
    int region_x = 0;
    int region_z = 0;
    int region_size_chunks = 4;
    std::size_t entity_count = 0;
    double baseline_mean = 0.0;
    std::map<std::string, std::size_t> category_breakdown;
    double first_seen_s = 0.0;
    double last_seen_s = 0.0;
    std::uint64_t windows_observed = 0;
    HotspotSeverity severity = HotspotSeverity::Informational;
    std::string confidence;
    std::string reason;
    std::string performance_context;
    std::string suggested_investigation;
    HotspotState state = HotspotState::Active;
    bool dismissed = false;
    unsigned clean_windows = 0;
};

struct WorkloadWindow {
    double uptime_s = 0.0;
    std::size_t observed_entities = 0;
    std::size_t peak_region_density = 0;
    Number mspt;
    Number tps;
    double players = 0.0;
    Number cpu_pct_one_core;
    Number resident_bytes;
    std::uint64_t addon_pending_tasks = 0;
    std::string top_dimension;
    double top_dimension_share = 0.0;
};

struct WorkloadIncident {
    std::uint64_t incident_id = 0;
    std::string trigger;
    std::string location;
    IncidentState state = IncidentState::Detected;
    HotspotSeverity severity = HotspotSeverity::Low;
    double detected_s = 0.0;
    double updated_s = 0.0;
    unsigned active_streak = 0;
    unsigned recovery_streak = 0;
    std::string explanation;
    std::string recommended_action;
};

struct GovernorDecision {
    double uptime_s = 0.0;
    GovernorMode mode = GovernorMode::Monitoring;
    std::uint32_t old_stride = 1;
    std::uint32_t new_stride = 1;
    std::string reason;
    double trigger_mspt = 0.0;
    std::size_t trigger_entities = 0;
};

struct EntityGovernorConfig {
    GovernorMode mode = GovernorMode::Monitoring;
    std::size_t entity_warning_threshold = 500;
    std::size_t region_density_threshold = 64;
    int region_size_chunks = 4;
    std::size_t max_tracked_regions = 256;
    std::size_t max_history = 60;
    int spatial_interval_seconds = 30;
    double collection_budget_us = 2500.0;
    int recovery_seconds = 30;
    double slow_mspt_threshold = 50.0;
    double tps_warning_threshold = 18.0;
};

// Computes region bucket index with floor division so negative coordinates map accurately.
int region_coord(double block_pos, int region_size_chunks);

class EntityGovernor {
public:
    static constexpr std::size_t kMaxTrackedTypes = 128;
    static constexpr std::size_t kMaxDecisionHistory = 32;
    static constexpr std::size_t kMaxIncidents = 32;
    static constexpr std::size_t kMaxHotspots = 64;

    EntityGovernor();

    void apply_config(const EntityGovernorConfig &cfg, OptimizationPolicyEngine *policy_engine = nullptr);
    void register_policies(OptimizationPolicyEngine &policy_engine) const;

    // Primary-thread safe ingestion of owned immutable ActorSample values.
    // Does not retain references to Endstone objects or modify gameplay/entities.
    EntitySnapshot observe(std::span<const ActorSample> actors,
                           std::size_t total_in_level,
                           const Sample &server_sample,
                           std::uint64_t addon_pending_tasks,
                           double collection_us = 0.0,
                           OptimizationPolicyEngine *policy_engine = nullptr);

    bool set_mode(GovernorMode mode, OptimizationPolicyEngine *policy_engine = nullptr);
    GovernorMode mode() const;
    std::uint32_t sampling_stride() const;
    bool should_sample(double uptime_s, int base_interval_seconds) const;
    bool dismiss_hotspot(std::string_view hotspot_id);
    bool dismiss_incident(std::uint64_t incident_id);

    nlohmann::json assess_workload() const;
    nlohmann::json correlate() const;
    nlohmann::json status_json() const;
    nlohmann::json types_json() const;
    nlohmann::json dimensions_json() const;
    nlohmann::json hotspots_json() const;
    nlohmann::json history_json() const;
    nlohmann::json incidents_json() const;
    nlohmann::json export_json() const;

    void reset();

private:
    void sync_policies(OptimizationPolicyEngine *policy_engine) const;
    void update_hotspots(const EntitySnapshot &snap, const Sample &server_sample);
    void update_adaptive_stride(const Sample &server_sample, std::size_t observed, double collection_us);
    void update_incidents(const EntitySnapshot &snap, const Sample &server_sample);
    void record_decision(double uptime_s, std::uint32_t old_stride, std::uint32_t new_stride,
                         std::string reason, double mspt, std::size_t entities);

    mutable std::mutex mutex_;
    EntityGovernorConfig config_;
    std::uint32_t stride_ = 1;
    double last_sample_s_ = -1.0;
    double last_stride_change_s_ = -1000.0;
    unsigned pressure_streak_ = 0;
    unsigned recovery_streak_ = 0;
    std::uint64_t dropped_observations_ = 0;
    std::uint64_t next_incident_id_ = 1;
    std::size_t prev_observed_ = 0;
    bool has_prev_observed_ = false;
    double last_collection_us_ = 0.0;

    std::deque<EntitySnapshot> history_;
    std::deque<WorkloadWindow> windows_;
    std::map<std::string, EntityHotspot> hotspots_;
    std::deque<WorkloadIncident> incidents_;
    std::deque<GovernorDecision> decisions_;
    std::unordered_map<RegionKey, double, RegionKeyHash> region_baselines_;
};

} // namespace eo
