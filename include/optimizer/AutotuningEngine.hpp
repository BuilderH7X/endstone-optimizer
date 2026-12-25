#pragma once

#include "optimizer/AddonEngine.hpp"
#include "optimizer/Advisor.hpp"
#include "optimizer/CapabilityLayer.hpp"
#include "optimizer/Core.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace eo {

enum class PropertyCategory : std::uint8_t {
    ReadOnly,
    RecommendationOnly,
    SafeLiveApply,
    RestartRequired,
    Unsupported,
    Experimental,
};
std::string_view name(PropertyCategory category);

enum class TuningProfile : std::uint8_t {
    Conservative,
    Balanced,
    PerformanceOriented,
    Custom,
};
std::string_view name(TuningProfile profile);
std::optional<TuningProfile> parse_tuning_profile(std::string_view text);

enum class AutotuningMode : std::uint8_t {
    Disabled,
    Monitoring,
    Advisory,
    Assisted,
    Automatic,
};
std::string_view name(AutotuningMode mode);
std::optional<AutotuningMode> parse_autotuning_mode(std::string_view text);

enum class ApplyStatus : std::uint8_t {
    AppliedPendingRestart,
    VerifiedActive,
    ExternallyModified,
    Reverted,
    RejectedNotApproved,
    RejectedGameplayGate,
    RejectedConcurrentModification,
    RejectedNoChanges,
    RejectedInvalidPlan,
    RejectedAutomaticUnavailable,
    FailedIo,
};
std::string_view name(ApplyStatus status);

struct PropertyDescriptor {
    std::string_view id;
    std::string_view display_name;
    std::string_view description;
    std::string_view source_of_truth;
    std::string_view runtime_requirements;
    std::optional<int> min_value;
    std::optional<int> max_value;
    std::optional<int> default_value;
    PropertyCategory category = PropertyCategory::Unsupported;
    bool restart_required = false;
    bool gameplay_impact = false;
    bool rollback_supported = false;
    std::string_view compatibility_notes;
    std::string_view validation_evidence;
};

// Single authoritative registry of tuning properties (never advertises undocumented BDS keys).
const std::vector<PropertyDescriptor> &tuning_property_registry();
const PropertyDescriptor *find_tuning_property(std::string_view id);
nlohmann::json property_registry_json(const Properties &current = {});

struct WorkloadContext {
    double sample_period_s = 0.0;
    std::size_t sample_count = 0;
    Number mean_mspt;
    Number mean_tps;
    double players = 0.0;
    std::size_t observed_entities = 0;
    std::string entity_assessment = "insufficient_evidence";
    bool addon_pressure_detected = false;
    std::uint64_t addon_pending_tasks = 0;
    bool low_memory_headroom = false;
    bool low_storage_space = false;
};

struct TuningChange {
    std::string property;
    int original_value = 0;
    int proposed_value = 0;
    std::string workload_class;
    std::string reason;
    std::string evidence;
    std::string expected_benefit;
    std::string tradeoffs;
    std::string confidence; // "evidence_backed", "trial", "informational"
    bool restart_required = true;
    bool gameplay_impact = false;
    bool requires_approval = true;
    std::string rollback_instructions;
};

struct TuningPlan {
    std::uint64_t plan_id = 0;
    std::int64_t created_ms = 0;
    TuningProfile profile = TuningProfile::Conservative;
    std::string workload_class = "idle";
    std::string source_sha256;
    nlohmann::json hardware;
    nlohmann::json runtime;
    Properties current_properties;
    std::vector<TuningChange> changes;
    std::vector<std::string> warnings;
    std::string summary;
    bool has_gameplay_changes = false;
    bool requires_restart = false;
    std::string validation_state = "planned";
};

struct PendingRestartChange {
    std::string property;
    int original_value = 0;
    int applied_value = 0;
    std::string state = "pending_restart"; // "pending_restart", "verified_active", "externally_modified", "reverted"
};

struct TuningHistoryEntry {
    std::uint64_t plan_id = 0;
    std::int64_t timestamp_ms = 0;
    std::string action; // "plan", "apply", "rollback", "verify_restart", "reject"
    std::string profile;
    std::string result;
    std::string detail;
};

struct AutotuningConfig {
    AutotuningMode mode = AutotuningMode::Advisory;
    TuningProfile profile = TuningProfile::Conservative;
    bool allow_gameplay_changes = false;
    std::size_t max_history = 32;
    std::map<std::string, int, std::less<>> custom_overrides;
};

struct ApplyResult {
    ApplyStatus status = ApplyStatus::RejectedInvalidPlan;
    std::string message;
    std::string post_apply_sha256;
    std::string backup_path;
};

class AutotuningEngine {
public:
    AutotuningEngine();

    void apply_config(const AutotuningConfig &cfg, OptimizationPolicyEngine *policy_engine = nullptr);
    void register_policies(OptimizationPolicyEngine &policy_engine) const;

    bool set_profile(TuningProfile profile, OptimizationPolicyEngine *policy_engine = nullptr);
    TuningProfile profile() const;
    bool set_mode(AutotuningMode mode, std::string &out_message, OptimizationPolicyEngine *policy_engine = nullptr);
    AutotuningMode mode() const;

    TuningPlan generate_plan(std::string_view source_properties_text,
                             const nlohmann::json &hw_profile,
                             const RuntimeFingerprint &runtime_fp,
                             const WorkloadContext &workload);
    nlohmann::json preview_plan(const TuningPlan &plan) const;

    // Safely applies an approved plan to properties_path with backup, atomic rename, and SHA-256 race check.
    ApplyResult apply_plan(const TuningPlan &plan,
                           const std::filesystem::path &properties_path,
                           const std::filesystem::path &backup_dir,
                           bool approved,
                           bool allow_gameplay_changes);

    // Checks whether previously applied restart-required changes are now present after server restart.
    nlohmann::json verify_pending_after_restart(std::string_view current_properties_text);

    // Rolls back the last applied change only if file SHA-256 matches expected post-apply digest.
    ApplyResult rollback_last(const std::filesystem::path &properties_path);

    const std::optional<TuningPlan> &last_plan() const { return last_plan_; }
    nlohmann::json status_json() const;
    nlohmann::json history_json() const;
    nlohmann::json pending_json() const;
    nlohmann::json export_json() const;

    void reset();

private:
    struct AppliedSnapshot {
        std::uint64_t plan_id = 0;
        std::string profile_name;
        std::string original_bytes;
        std::string original_sha256;
        std::string post_apply_sha256;
        std::string backup_path;
    };

    void sync_policies(OptimizationPolicyEngine *policy_engine) const;
    void record_history(std::uint64_t plan_id, std::string action, std::string profile,
                        std::string result, std::string detail);

    mutable std::mutex mutex_;
    AutotuningConfig config_;
    std::uint64_t next_plan_id_ = 1;
    std::optional<TuningPlan> last_plan_;
    std::optional<AppliedSnapshot> last_applied_;
    std::vector<PendingRestartChange> pending_restart_;
    std::deque<TuningHistoryEntry> history_;
};

} // namespace eo
