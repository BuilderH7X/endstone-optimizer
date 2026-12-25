#pragma once

#include "optimizer/Core.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

namespace eo {

enum class AddonStatus : std::uint8_t {
    Discovered,
    Installed,
    Loaded,
    Enabled,
    FailedToLoad,
    MissingDependency,
    UnsupportedRuntime,
    Unknown,
};
std::string_view name(AddonStatus status);

enum class ProfilingMode : std::uint8_t {
    Off,
    Basic,
    Detailed,
    Adaptive,
};
std::string_view name(ProfilingMode mode);
std::optional<ProfilingMode> parse_profiling_mode(std::string_view text);

enum class AttributionScope : std::uint8_t {
    DirectMeasured,
    ObservedSchedulerPressure,
    ImportedProfileEvidence,
};
std::string_view name(AttributionScope scope);

enum class HotspotSeverity : std::uint8_t {
    Informational,
    Low,
    Moderate,
    High,
    Critical,
};
std::string_view name(HotspotSeverity severity);

enum class PolicyMode : std::uint8_t {
    Disabled,
    MonitoringOnly,
    RecommendationsOnly,
    OptIn,
    Enabled,
};
std::string_view name(PolicyMode mode);
std::optional<PolicyMode> parse_policy_mode(std::string_view text);

// Immutable snapshot copied on the primary Endstone thread (no Endstone pointers retained).
struct PluginSnapshot {
    std::string name;
    std::string version;
    std::string api_version;
    std::string description;
    std::vector<std::string> authors;
    std::string website;
    std::string data_folder;
    bool enabled = false;
    bool loaded = true;
    std::vector<std::string> depend;
    std::vector<std::string> soft_depend;
    std::vector<std::string> provides;
    std::vector<std::string> load_before;
    std::size_t command_count = 0;
    std::size_t permission_count = 0;
};

struct PackDependency {
    std::string uuid;
    std::vector<int> version;
    std::string module_name;
    std::string module_version;
};

struct PackRecord {
    std::string folder;
    std::string pack_type; // "behavior" or "resource"
    std::string name;
    std::string uuid;
    std::vector<int> version;
    bool manifest_valid = false;
    int format_version = 0;
    std::optional<bool> active;
    bool has_script_module = false;
    std::vector<PackDependency> dependencies;
    std::string error;
    std::uint64_t file_size = 0;
    std::int64_t last_write_ns = 0;
};

struct CacheStats {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t invalidations = 0;
    std::uint64_t evictions = 0;
    std::size_t entry_count = 0;
    std::size_t capacity = 0;
    std::uint64_t generation = 0;
};

struct AddonOverride {
    bool profile_enabled = true;
    bool exclude_from_profiling = false;
    std::optional<PolicyMode> policy_mode;
};

struct AddonEngineConfig {
    bool enabled = true;
    ProfilingMode profiling_mode = ProfilingMode::Basic;
    bool metadata_cache = true;
    bool dependency_cache = true;
    bool adaptive_backoff = false;
    int sample_interval_ticks = 40;
    std::size_t max_history_snapshots = 32;
    double overhead_budget_us = 500.0;
    std::map<std::string, AddonOverride, std::less<>> overrides;
};

// Bounded, thread-safe cache for immutable pack manifest metadata and inventory dependency audits.
// Entries are keyed by (canonical_path, file_size, last_write_ns) so edits auto-invalidate.
class MetadataCache {
public:
    explicit MetadataCache(std::size_t max_entries = 512);

    void set_enabled(bool metadata_enabled, bool dependency_enabled);
    bool metadata_enabled() const;
    bool dependency_enabled() const;

    void bump_generation();
    void clear();

    std::vector<PackRecord> scan_packs(const std::filesystem::path &server_root,
                                       const std::filesystem::path &world_dir = {},
                                       std::size_t max_dirs = 4096);

    nlohmann::json audit_cached(const std::vector<PluginSnapshot> &plugins,
                                const std::vector<PackRecord> &packs,
                                std::string_view server_api_version = "0.11",
                                std::string_view expected_script_api = "2.11.0");

    CacheStats metadata_stats() const;
    CacheStats dependency_stats() const;

private:
    struct ManifestEntry {
        std::uint64_t file_size = 0;
        std::int64_t last_write_ns = 0;
        PackRecord record;
    };

    mutable std::mutex mutex_;
    std::size_t max_entries_;
    bool metadata_enabled_ = true;
    bool dependency_enabled_ = true;
    std::uint64_t generation_ = 1;
    std::uint64_t audit_cached_gen_ = 0;
    std::size_t audit_cached_pack_hash_ = 0;
    nlohmann::json audit_cached_result_;
    bool has_cached_audit_ = false;
    std::unordered_map<std::string, ManifestEntry> entries_;
    std::deque<std::string> insertion_order_;
    CacheStats meta_stats_;
    CacheStats dep_stats_;
};

// Pure stateless audit comparing plugins + packs without modifying any third-party files.
nlohmann::json audit_addon_inventory(const std::vector<PluginSnapshot> &plugins,
                                     const std::vector<PackRecord> &packs,
                                     std::string_view server_api_version = "0.11",
                                     std::string_view expected_script_api = "2.11.0");

struct ProfileSummary {
    std::string addon_id;
    std::string category;
    AttributionScope scope = AttributionScope::DirectMeasured;
    std::uint64_t executions = 0;
    std::uint64_t sampled = 0;
    std::uint64_t errors = 0;
    double total_us = 0.0;
    double mean_us = 0.0;
    double median_us = 0.0;
    double p95_us = 0.0;
    double p99_us = 0.0;
    double max_us = 0.0;
    double main_thread_us = 0.0;
    double background_us = 0.0;
    double frequency_hz = 0.0;
    bool percentiles_available = false;
};

struct SchedulerPressureEntry {
    std::string addon_id;
    std::uint64_t sync_pending = 0;
    std::uint64_t async_pending = 0;
};

struct ProfilerSnapshot {
    std::uint64_t session_id = 0;
    ProfilingMode mode = ProfilingMode::Off;
    double duration_s = 0.0;
    std::uint32_t sampling_stride = 1;
    std::uint64_t skipped_by_stride = 0;
    double profiler_self_us = 0.0;
    std::vector<ProfileSummary> summaries;
    std::vector<SchedulerPressureEntry> scheduler_pressure;
};

// Bounded, low-overhead profiler with fixed circular sample buffers (zero steady-state heap allocs).
class AddonProfiler {
public:
    static constexpr std::size_t kMaxAddons = 256;
    static constexpr std::size_t kMaxCategoriesPerAddon = 32;
    static constexpr std::size_t kRingCapacity = 256;

    explicit AddonProfiler(ProfilingMode mode = ProfilingMode::Basic,
                           std::size_t max_history = 32,
                           double overhead_budget_us = 500.0);

    void set_mode(ProfilingMode mode);
    ProfilingMode mode() const { return mode_; }
    void set_adaptive_backoff(bool enabled) { adaptive_backoff_ = enabled; if (!enabled) stride_ = 1; }
    bool adaptive_backoff() const { return adaptive_backoff_; }
    void set_overhead_budget_us(double budget_us) { overhead_budget_us_ = budget_us; }
    void set_max_history(std::size_t max_history);
    void set_exclusions(const std::map<std::string, AddonOverride, std::less<>> &overrides);

    void reset_session(double uptime_s = 0.0);
    // Returns false when skipped (Off mode, excluded, adaptive stride, or bounded cap reached).
    bool record(std::string_view addon_id, std::string_view category,
                double duration_us, bool main_thread = true, bool error = false,
                AttributionScope scope = AttributionScope::DirectMeasured);
    void record_scheduler_pressure(const std::vector<SchedulerPressureEntry> &entries);
    void observe_pressure(double mspt, double slow_mspt_threshold, double profiler_self_us);

    std::uint32_t sampling_stride() const { return stride_; }
    ProfilerSnapshot snapshot(double current_uptime_s = 0.0) const;
    void commit_history(double current_uptime_s = 0.0);
    const std::deque<ProfilerSnapshot> &history() const { return history_; }

private:
    struct Slot {
        std::string addon_id;
        std::string category;
        AttributionScope scope = AttributionScope::DirectMeasured;
        std::uint64_t executions = 0;
        std::uint64_t sampled = 0;
        std::uint64_t errors = 0;
        double total_us = 0.0;
        double max_us = 0.0;
        double main_thread_us = 0.0;
        double background_us = 0.0;
        std::array<double, kRingCapacity> samples{};
        std::size_t next = 0;
        std::size_t count = 0;
    };

    Slot *find_or_create_slot(std::string_view addon_id, std::string_view category, AttributionScope scope);
    bool is_excluded(std::string_view addon_id) const;

    ProfilingMode mode_ = ProfilingMode::Basic;
    bool adaptive_backoff_ = false;
    std::uint32_t stride_ = 1;
    std::uint64_t event_seq_ = 0;
    std::uint64_t skipped_by_stride_ = 0;
    std::uint64_t session_id_ = 1;
    double session_start_s_ = 0.0;
    double overhead_budget_us_ = 500.0;
    double profiler_self_us_ = 0.0;
    unsigned pressure_streak_ = 0;
    unsigned recovery_streak_ = 0;
    std::size_t max_history_ = 32;
    std::vector<Slot> slots_;
    std::unordered_map<std::string, std::size_t> slot_index_;
    std::unordered_map<std::string, std::size_t> addon_cat_counts_;
    std::vector<std::string> excluded_addons_;
    std::vector<SchedulerPressureEntry> scheduler_pressure_;
    std::deque<ProfilerSnapshot> history_;
    mutable std::vector<double> scratch_;
};

nlohmann::json profiler_snapshot_json(const ProfilerSnapshot &snap);
nlohmann::json compare_profile_sessions(const ProfilerSnapshot &before, const ProfilerSnapshot &after);

struct HotspotFinding {
    std::string finding_id;
    std::string addon_id;
    std::string category;
    double measurement_period_s = 0.0;
    nlohmann::json metrics;
    HotspotSeverity severity = HotspotSeverity::Informational;
    std::string confidence;
    AttributionScope attribution_scope = AttributionScope::DirectMeasured;
    std::string explanation;
    std::string reproduction_hint;
    std::string suggested_next_step;
    bool optimizer_can_safely_change = false;
};

std::vector<HotspotFinding> detect_hotspots(const ProfilerSnapshot &snap, std::uint64_t min_samples = 5);
nlohmann::json hotspots_json(const std::vector<HotspotFinding> &findings);

struct CorrelationPoint {
    double uptime_s = 0.0;
    double addon_total_us = 0.0;
    Number mspt;
    Number tps;
    double players = 0.0;
    Number cpu_pct_one_core;
    Number resident_bytes;
};

// Computes synchronized Pearson r correlations; explicitly never claims causation.
nlohmann::json correlate_workloads(const std::vector<CorrelationPoint> &points);

struct OptimizationPolicyEntry {
    std::string id;
    std::string description;
    std::string runtime_requirements;
    std::string safety_level;
    std::string rollback_instructions;
    PolicyMode configured_mode = PolicyMode::Disabled;
    std::string runtime_state = "disabled"; // confirmed runtime state, not just config value
    bool active = false;
    bool validated = true;
};

class OptimizationPolicyEngine {
public:
    OptimizationPolicyEngine();

    void apply_config(const AddonEngineConfig &cfg);
    void register_policy(OptimizationPolicyEntry entry);
    void set_runtime_active(std::string_view id, bool active, std::string_view runtime_state);
    bool set_policy_mode(std::string_view id, PolicyMode mode);
    std::optional<PolicyMode> policy_mode(std::string_view id) const;
    const std::vector<OptimizationPolicyEntry> &entries() const { return entries_; }

    nlohmann::json status_json(const std::vector<PluginSnapshot> &loaded_plugins = {}) const;

private:
    std::vector<OptimizationPolicyEntry> entries_;
    std::map<std::string, AddonOverride, std::less<>> overrides_;
};

// Unified Stage 2 coordinator owned by the plugin / CLI tool (no Endstone pointers retained).
class AddonEngine {
public:
    AddonEngine();

    void apply_config(const AddonEngineConfig &cfg);
    void on_plugin_lifecycle_change();
    void update_plugins(std::vector<PluginSnapshot> plugins);
    void clear_caches();

    MetadataCache &cache() { return cache_; }
    const MetadataCache &cache() const { return cache_; }
    AddonProfiler &profiler() { return profiler_; }
    const AddonProfiler &profiler() const { return profiler_; }
    OptimizationPolicyEngine &policies() { return policies_; }
    const OptimizationPolicyEngine &policies() const { return policies_; }

    void record_correlation_point(const CorrelationPoint &point);
    nlohmann::json summary_json(double current_uptime_s,
                                std::string_view server_api_version = "0.11") const;
    nlohmann::json audit_current(std::string_view server_api_version = "0.11",
                                 const std::filesystem::path &server_root = {},
                                 const std::filesystem::path &world_dir = {});
    void reset();

private:
    mutable std::mutex mutex_;
    AddonEngineConfig config_;
    MetadataCache cache_;
    AddonProfiler profiler_;
    OptimizationPolicyEngine policies_;
    std::vector<PluginSnapshot> plugins_;
    std::vector<PackRecord> last_packs_;
    std::deque<CorrelationPoint> correlation_points_;
    static constexpr std::size_t kMaxCorrelationPoints = 120;
};

} // namespace eo
