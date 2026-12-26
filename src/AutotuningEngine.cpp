#include "optimizer/AutotuningEngine.hpp"
#include "optimizer/BoundedFile.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <limits>
#include <sstream>

namespace eo {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string classify_workload(const WorkloadContext &wc) {
    if (wc.low_memory_headroom || wc.low_storage_space) return "resource_constrained";
    if (wc.sample_count < 3) return "idle";
    const double mspt = wc.mean_mspt.value_or(0.0);
    const double tps = wc.mean_tps.value_or(20.0);
    if (mspt >= 50.0 || tps < 18.0) return "overloaded";
    if (mspt >= 35.0 || wc.observed_entities >= 500 || wc.players >= 10) return "high";
    if (wc.players >= 1 || wc.observed_entities >= 100 || mspt >= 15.0) return "normal";
    return "low";
}

bool write_atomic(const fs::path &target, const std::string &bytes, std::string &error) {
    const fs::path tmp = target.parent_path() / (target.filename().string() + ".eo.tmp");
    try {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        out.close();
        std::error_code ec;
        fs::rename(tmp, target, ec);
        if (ec) {
            fs::remove(tmp, ec);
            error = "Atomic rename failed: " + ec.message();
            return false;
        }
        return true;
    } catch (const std::exception &ex) {
        std::error_code ec;
        fs::remove(tmp, ec);
        error = ex.what();
        return false;
    }
}

json plan_to_json(const TuningPlan &plan) {
    json changes = json::array();
    for (const auto &c : plan.changes) {
        changes.push_back({
            {"property", c.property},
            {"original", c.original_value},
            {"proposed", c.proposed_value},
            {"workload", c.workload_class},
            {"reason", c.reason},
            {"evidence", c.evidence},
            {"expected_benefit", c.expected_benefit},
            {"tradeoffs", c.tradeoffs},
            {"confidence", c.confidence},
            {"restart_required", c.restart_required},
            {"gameplay_impact", c.gameplay_impact},
            {"requires_approval", c.requires_approval},
            {"rollback", c.rollback_instructions},
        });
    }
    return {
        {"schema_version", 1},
        {"plan_id", plan.plan_id},
        {"created_ms", plan.created_ms},
        {"profile", name(plan.profile)},
        {"workload_class", plan.workload_class},
        {"source_sha256", plan.source_sha256},
        {"hardware", plan.hardware},
        {"runtime", plan.runtime},
        {"current_properties", plan.current_properties},
        {"recommendations", std::move(changes)},
        {"warnings", plan.warnings},
        {"summary", plan.summary},
        {"has_gameplay_changes", plan.has_gameplay_changes},
        {"requires_restart", plan.requires_restart},
        {"validation_state", plan.validation_state},
    };
}

std::string advisor_profile_name(TuningProfile p) {
    switch (p) {
        case TuningProfile::Conservative: return "safe";
        case TuningProfile::Balanced: return "balanced";
        case TuningProfile::PerformanceOriented: return "extreme";
        case TuningProfile::Custom: return "safe";
    }
    return "safe";
}

} // namespace

std::string_view name(PropertyCategory category) {
    switch (category) {
        case PropertyCategory::ReadOnly: return "read_only";
        case PropertyCategory::RecommendationOnly: return "recommendation_only";
        case PropertyCategory::SafeLiveApply: return "safe_live_apply";
        case PropertyCategory::RestartRequired: return "restart_required";
        case PropertyCategory::Unsupported: return "unsupported";
        case PropertyCategory::Experimental: return "experimental";
    }
    return "unsupported";
}

std::string_view name(TuningProfile profile) {
    switch (profile) {
        case TuningProfile::Conservative: return "conservative";
        case TuningProfile::Balanced: return "balanced";
        case TuningProfile::PerformanceOriented: return "performance";
        case TuningProfile::Custom: return "custom";
    }
    return "conservative";
}

std::optional<TuningProfile> parse_tuning_profile(std::string_view text) {
    if (text == "conservative" || text == "safe") return TuningProfile::Conservative;
    if (text == "balanced") return TuningProfile::Balanced;
    if (text == "performance" || text == "performance_oriented" || text == "extreme") return TuningProfile::PerformanceOriented;
    if (text == "custom") return TuningProfile::Custom;
    return std::nullopt;
}

std::string_view name(AutotuningMode mode) {
    switch (mode) {
        case AutotuningMode::Disabled: return "disabled";
        case AutotuningMode::Monitoring: return "monitoring";
        case AutotuningMode::Advisory: return "advisory";
        case AutotuningMode::Assisted: return "assisted";
        case AutotuningMode::Automatic: return "automatic";
    }
    return "advisory";
}

std::optional<AutotuningMode> parse_autotuning_mode(std::string_view text) {
    if (text == "disabled") return AutotuningMode::Disabled;
    if (text == "monitoring") return AutotuningMode::Monitoring;
    if (text == "advisory") return AutotuningMode::Advisory;
    if (text == "assisted") return AutotuningMode::Assisted;
    if (text == "automatic") return AutotuningMode::Automatic;
    return std::nullopt;
}

std::string_view name(ApplyStatus status) {
    switch (status) {
        case ApplyStatus::AppliedPendingRestart: return "applied_pending_restart";
        case ApplyStatus::VerifiedActive: return "verified_active";
        case ApplyStatus::ExternallyModified: return "externally_modified";
        case ApplyStatus::Reverted: return "reverted";
        case ApplyStatus::RejectedNotApproved: return "rejected_not_approved";
        case ApplyStatus::RejectedGameplayGate: return "rejected_gameplay_gate";
        case ApplyStatus::RejectedConcurrentModification: return "rejected_concurrent_modification";
        case ApplyStatus::RejectedNoChanges: return "rejected_no_changes";
        case ApplyStatus::RejectedInvalidPlan: return "rejected_invalid_plan";
        case ApplyStatus::RejectedAutomaticUnavailable: return "rejected_automatic_unavailable";
        case ApplyStatus::FailedIo: return "failed_io";
    }
    return "rejected_invalid_plan";
}

const std::vector<PropertyDescriptor> &tuning_property_registry() {
    static const std::vector<PropertyDescriptor> kRegistry = {
        {"max-threads", "Maximum BDS Worker Threads",
         "Upper limit on worker threads BDS uses (0 lets BDS choose automatically).",
         "server.properties (official BDS documentation)", "BDS 1.26.70.3 / 1.26.71.1",
         0, 1024, 8, PropertyCategory::RestartRequired, true, false, true,
         "Does not expose individual internal engine thread pools.",
         "Observed 6-core Windows reference improved chunk milestone from ~18-20s (cap 1-2) to ~5-6s (0)."},
        {"view-distance", "View Distance (chunks)",
         "Maximum chunk radius sent to clients around each player.",
         "server.properties (official BDS documentation)", "BDS 1.26.70.3 / 1.26.71.1",
         5, 65535, 32, PropertyCategory::RestartRequired, true, true, true,
         "Reduces visible terrain range; requires explicit gameplay-impact approval.",
         "Documented BDS network/chunk-delivery knob; no automatic claim of exact MSPT gain."},
        {"tick-distance", "Simulation / Tick Distance (chunks)",
         "Chunk radius around players receiving simulation ticks.",
         "server.properties (official BDS documentation)", "BDS 1.26.70.3 / 1.26.71.1",
         4, 12, 4, PropertyCategory::RestartRequired, true, true, true,
         "Changes farm, mob, and redstone simulation radius; requires explicit gameplay-impact approval.",
         "Documented BDS simulation knob; always flagged as gameplay-affecting."},
        {"compression-threshold", "Packet Compression Threshold (bytes)",
         "Smallest network payload size compressed before sending to clients.",
         "server.properties (official BDS documentation)", "BDS 1.26.70.3 / 1.26.71.1",
         0, 65535, 1, PropertyCategory::RecommendationOnly, true, false, false,
         "Not auto-modified by Optimizer; evaluate CPU vs bandwidth tradeoffs externally.",
         "Official BDS setting; no paired Optimizer benchmark yet."},
        {"os-cpu-affinity", "OS Process CPU Affinity",
         "Logical processor mask assigned to the BDS process by the OS.",
         "Operating System (GetProcessAffinityMask / sched_getaffinity)", "Windows x64 / Linux x86-64",
         std::nullopt, std::nullopt, std::nullopt, PropertyCategory::ReadOnly, false, false, false,
         "Optimizer inspects startup affinity only; changing it requires external service/OS tooling.",
         "Directly observed in cpu_topology()."},
        {"os-process-priority", "OS Process Priority",
         "Scheduler priority class for the BDS process.",
         "Operating System service manager", "Windows / Linux",
         std::nullopt, std::nullopt, std::nullopt, PropertyCategory::RecommendationOnly, false, false, false,
         "Requires elevated external privileges; plugin will not elevate or alter OS scheduling.",
         "Administrative recommendation only."},
        {"engine-internal-tick-threads", "Internal Engine Tick Threading",
         "Direct multithreading of proprietary BDS main tick loop.",
         "Proprietary BDS engine (unavailable)", "None",
         std::nullopt, std::nullopt, std::nullopt, PropertyCategory::Unsupported, false, true, false,
         "No supported BDS or Endstone 0.11.x interface exists (Gate A open).",
         "Unsupported; Optimizer does not hook or claim control over internal tick threads."},
    };
    return kRegistry;
}

const PropertyDescriptor *find_tuning_property(std::string_view id) {
    for (const auto &p : tuning_property_registry()) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

json property_registry_json(const Properties &current) {
    json list = json::array();
    for (const auto &p : tuning_property_registry()) {
        const auto it = current.find(p.id);
        list.push_back({
            {"id", p.id},
            {"display_name", p.display_name},
            {"description", p.description},
            {"source_of_truth", p.source_of_truth},
            {"runtime_requirements", p.runtime_requirements},
            {"current_value", it != current.end() ? json(it->second) : json(nullptr)},
            {"min_value", p.min_value ? json(*p.min_value) : json(nullptr)},
            {"max_value", p.max_value ? json(*p.max_value) : json(nullptr)},
            {"default_value", p.default_value ? json(*p.default_value) : json(nullptr)},
            {"category", name(p.category)},
            {"restart_required", p.restart_required},
            {"gameplay_impact", p.gameplay_impact},
            {"rollback_supported", p.rollback_supported},
            {"compatibility_notes", p.compatibility_notes},
            {"validation_evidence", p.validation_evidence},
        });
    }
    return list;
}

AutotuningEngine::AutotuningEngine() = default;

void AutotuningEngine::register_policies(OptimizationPolicyEngine &policy_engine) const {
    policy_engine.register_policy({
        "bds-tuning-advisory",
        "Hardware- and workload-aware tuning plan generation with zero automatic edits.",
        "Any supported Windows/Linux Endstone 0.11.x host",
        "safe_read_only",
        "Set autotuning.mode=\"disabled\" to stop plan generation.",
        PolicyMode::RecommendationsOnly, "recommendations_active", true, true});
    policy_engine.register_policy({
        "bds-assisted-config-apply",
        "Backup-protected atomic server.properties updates with SHA-256 race detection and rollback.",
        "Writable server.properties and explicit admin approval",
        "safe_assisted_opt_in",
        "Use /eo tune rollback or restore the timestamped backup.",
        PolicyMode::OptIn, "opt_in_inactive", false, true});
    sync_policies(&policy_engine);
}

void AutotuningEngine::sync_policies(OptimizationPolicyEngine *policy_engine) const {
    if (!policy_engine) return;
    const bool adv = config_.mode != AutotuningMode::Disabled;
    policy_engine->set_policy_mode("bds-tuning-advisory",
                                   adv ? PolicyMode::RecommendationsOnly : PolicyMode::Disabled);
    policy_engine->set_runtime_active("bds-tuning-advisory", adv,
                                      adv ? "recommendations_active" : "disabled");

    const bool assisted = config_.mode == AutotuningMode::Assisted;
    policy_engine->set_policy_mode("bds-assisted-config-apply",
                                   assisted ? PolicyMode::OptIn : PolicyMode::Disabled);
    policy_engine->set_runtime_active("bds-assisted-config-apply", assisted,
                                      assisted ? "assisted_ready" : "disabled");
}

void AutotuningEngine::apply_config(const AutotuningConfig &cfg, OptimizationPolicyEngine *policy_engine) {
    std::lock_guard lock(mutex_);
    config_ = cfg;
    if (config_.mode == AutotuningMode::Automatic) {
        config_.mode = AutotuningMode::Advisory; // Automatic fails closed until safe live-apply knobs exist.
    }
    config_.max_history = std::clamp<std::size_t>(config_.max_history, 4, 64);
    while (history_.size() > config_.max_history) history_.pop_front();
    sync_policies(policy_engine);
}

bool AutotuningEngine::set_profile(TuningProfile profile, OptimizationPolicyEngine *policy_engine) {
    std::lock_guard lock(mutex_);
    config_.profile = profile;
    // Selecting a profile NEVER auto-applies changes.
    sync_policies(policy_engine);
    return true;
}

TuningProfile AutotuningEngine::profile() const {
    std::lock_guard lock(mutex_);
    return config_.profile;
}

bool AutotuningEngine::set_mode(AutotuningMode mode, std::string &out_message, OptimizationPolicyEngine *policy_engine) {
    std::lock_guard lock(mutex_);
    if (mode == AutotuningMode::Automatic) {
        out_message = "automatic_mode_unavailable: no supported live-apply, non-gameplay-affecting BDS properties exist on Endstone 0.11.x.";
        record_history(0, "mode_change", std::string(name(config_.profile)), "rejected_automatic_unavailable", out_message);
        return false;
    }
    config_.mode = mode;
    out_message = std::string("Autotuning mode set to ") + std::string(name(mode)) + " (no settings changed).";
    sync_policies(policy_engine);
    return true;
}

AutotuningMode AutotuningEngine::mode() const {
    std::lock_guard lock(mutex_);
    return config_.mode;
}

void AutotuningEngine::record_history(std::uint64_t plan_id, std::string action, std::string profile,
                                      std::string result, std::string detail) {
    if (history_.size() >= config_.max_history) history_.pop_front();
    history_.push_back({plan_id, now_ms(), std::move(action), std::move(profile), std::move(result), std::move(detail)});
}

TuningPlan AutotuningEngine::generate_plan(std::string_view source_properties_text,
                                           const json &hw_profile,
                                           const RuntimeFingerprint &runtime_fp,
                                           const WorkloadContext &workload) {
    std::lock_guard lock(mutex_);
    TuningPlan plan;
    plan.plan_id = next_plan_id_++;
    plan.created_ms = now_ms();
    plan.profile = config_.profile;
    plan.workload_class = classify_workload(workload);
    plan.source_sha256 = sha256_hex(source_properties_text);
    plan.hardware = hw_profile;
    plan.runtime = {
        {"endstone", runtime_fp.endstone_version},
        {"bedrock", runtime_fp.bedrock_version},
        {"api", runtime_fp.api_version},
        {"pinned_match", runtime_fp.pinned_match},
    };
    plan.current_properties = performance_properties(source_properties_text);

    if (workload.addon_pressure_detected) {
        plan.warnings.push_back("Add-on scheduler pressure or hotspot detected; investigate /eo addons before changing global BDS settings.");
    }
    if (workload.low_memory_headroom) {
        plan.warnings.push_back("Low OS memory headroom detected; avoid increasing chunk distances or concurrency blindly.");
    }
    if (workload.low_storage_space) {
        plan.warnings.push_back("Low free storage space (< 1 GiB) detected; free disk space before increasing world/view distances.");
    }

    const json cpu = hw_profile.is_object() && hw_profile.contains("cpu") ? hw_profile["cpu"] : json::object();
    if (config_.profile == TuningProfile::Custom) {
        for (const auto &[prop_id, desired] : config_.custom_overrides) {
            const auto *desc = find_tuning_property(prop_id);
            if (!desc || desc->category != PropertyCategory::RestartRequired) {
                plan.warnings.push_back("Ignored unsupported or non-editable custom override: " + prop_id);
                continue;
            }
            if ((desc->min_value && desired < *desc->min_value) || (desc->max_value && desired > *desc->max_value)) {
                plan.warnings.push_back("Ignored out-of-range custom override for " + prop_id);
                continue;
            }
            const auto cur = plan.current_properties.find(prop_id);
            if (cur == plan.current_properties.end() || cur->second == desired) continue;
            TuningChange ch;
            ch.property = prop_id;
            ch.original_value = cur->second;
            ch.proposed_value = desired;
            ch.workload_class = plan.workload_class;
            ch.reason = "Explicit custom profile override validated against property registry.";
            ch.evidence = "Administrator custom value.";
            ch.expected_benefit = "Unverified until benchmarked on this host.";
            ch.tradeoffs = desc->gameplay_impact ? "Changes gameplay behavior (simulation or view distance)." : "Verify stability under representative load.";
            ch.confidence = "informational";
            ch.restart_required = desc->restart_required;
            ch.gameplay_impact = desc->gameplay_impact;
            ch.requires_approval = true;
            ch.rollback_instructions = "Restore original value in server.properties and restart, or run /eo tune rollback.";
            plan.has_gameplay_changes = plan.has_gameplay_changes || ch.gameplay_impact;
            plan.requires_restart = plan.requires_restart || ch.restart_required;
            plan.changes.push_back(std::move(ch));
        }
    } else {
        const auto raw_plan = eo::tuning_plan(plan.current_properties, cpu, advisor_profile_name(config_.profile));
        for (const auto &rec : raw_plan.value("recommendations", json::array())) {
            const std::string prop_id = rec.at("property").get<std::string>();
            const auto *desc = find_tuning_property(prop_id);
            if (!desc) continue;
            TuningChange ch;
            ch.property = prop_id;
            ch.original_value = rec.at("original").get<int>();
            ch.proposed_value = rec.at("proposed").get<int>();
            ch.workload_class = plan.workload_class;
            ch.reason = rec.at("reason").get<std::string>();
            ch.evidence = std::string(desc->validation_evidence);
            ch.expected_benefit = prop_id == "max-threads"
                ? "Allows BDS to utilize available logical processors on multi-core hosts (trial comparison required)."
                : "Lowers chunk simulation or network delivery radius at the cost of gameplay range.";
            ch.tradeoffs = rec.at("tradeoff").get<std::string>();
            ch.confidence = workload.sample_count >= 5 ? "trial" : "informational";
            ch.restart_required = desc->restart_required;
            ch.gameplay_impact = desc->gameplay_impact;
            ch.requires_approval = true;
            ch.rollback_instructions = "Restore original value in server.properties and restart, or run /eo tune rollback.";
            plan.has_gameplay_changes = plan.has_gameplay_changes || ch.gameplay_impact;
            plan.requires_restart = plan.requires_restart || ch.restart_required;
            plan.changes.push_back(std::move(ch));
        }
    }

    plan.summary = plan.changes.empty()
        ? "Current supported configuration is already appropriate for this profile and detected hardware."
        : std::to_string(plan.changes.size()) + " restart-required recommendation(s) prepared; review preview before applying.";
    last_plan_ = plan;
    record_history(plan.plan_id, "plan", std::string(name(plan.profile)), "generated", plan.summary);
    return plan;
}

json AutotuningEngine::preview_plan(const TuningPlan &plan) const {
    return plan_to_json(plan);
}

ApplyResult AutotuningEngine::apply_plan(const TuningPlan &plan,
                                         const fs::path &properties_path,
                                         const fs::path &backup_dir,
                                         bool approved,
                                         bool allow_gameplay_changes) {
    std::lock_guard lock(mutex_);
    if (config_.mode == AutotuningMode::Automatic) {
        return {ApplyStatus::RejectedAutomaticUnavailable,
                "Automatic mode is unavailable on Endstone 0.11.x.", {}, {}};
    }
    if (!approved) {
        record_history(plan.plan_id, "apply", std::string(name(plan.profile)), "rejected_not_approved",
                       "Administrator confirmation required.");
        return {ApplyStatus::RejectedNotApproved, "Explicit administrator approval is required before applying changes.", {}, {}};
    }
    if (plan.changes.empty()) {
        return {ApplyStatus::RejectedNoChanges, "Plan contains no configuration changes to apply.", {}, {}};
    }
    if (plan.has_gameplay_changes && !allow_gameplay_changes) {
        record_history(plan.plan_id, "apply", std::string(name(plan.profile)), "rejected_gameplay_gate",
                       "Plan includes gameplay-affecting settings without explicit gameplay approval.");
        return {ApplyStatus::RejectedGameplayGate,
                "Plan includes gameplay-affecting settings (view-distance/tick-distance); explicit gameplay opt-in required.", {}, {}};
    }

    std::string current_bytes;
    try {
        current_bytes = read_bounded(properties_path, 1024 * 1024);
    } catch (const std::exception &ex) {
        return {ApplyStatus::FailedIo, std::string("Cannot read server.properties: ") + ex.what(), {}, {}};
    }
    const std::string current_sha = sha256_hex(current_bytes);
    if (current_sha != plan.source_sha256) {
        record_history(plan.plan_id, "apply", std::string(name(plan.profile)), "rejected_concurrent_modification",
                       "server.properties changed after plan generation.");
        return {ApplyStatus::RejectedConcurrentModification,
                "server.properties was modified externally since this plan was generated; regenerate plan first.", {}, {}};
    }

    std::string updated_bytes;
    try {
        updated_bytes = reviewed_properties(current_bytes, plan_to_json(plan));
    } catch (const std::exception &ex) {
        return {ApplyStatus::RejectedInvalidPlan, std::string("Plan failed validation: ") + ex.what(), {}, {}};
    }

    std::string backup_file_str;
    try {
        if (!backup_dir.empty()) {
            fs::create_directories(backup_dir);
            const auto bpath = backup_dir / ("server.properties.plan-" + std::to_string(plan.plan_id) + ".bak");
            std::ofstream bout(bpath, std::ios::binary | std::ios::trunc);
            bout.exceptions(std::ios::failbit | std::ios::badbit);
            bout.write(current_bytes.data(), static_cast<std::streamsize>(current_bytes.size()));
            bout.close();
            backup_file_str = bpath.string();
        }
    } catch (const std::exception &ex) {
        return {ApplyStatus::FailedIo, std::string("Backup creation failed: ") + ex.what(), {}, {}};
    }

    std::string io_err;
    if (!write_atomic(properties_path, updated_bytes, io_err)) {
        return {ApplyStatus::FailedIo, io_err, {}, backup_file_str};
    }

    // Verify re-read matches expected post-apply SHA-256; attempt immediate restore if mismatch.
    try {
        const std::string verified_bytes = read_bounded(properties_path, 1024 * 1024);
        const std::string post_sha = sha256_hex(verified_bytes);
        if (post_sha != sha256_hex(updated_bytes)) {
            std::string restore_err;
            (void)write_atomic(properties_path, current_bytes, restore_err);
            return {ApplyStatus::FailedIo, "Post-write verification mismatch; restored original content.", {}, backup_file_str};
        }
        last_applied_ = AppliedSnapshot{plan.plan_id, std::string(name(plan.profile)),
                                        current_bytes, current_sha, post_sha, backup_file_str};
        pending_restart_.clear();
        for (const auto &c : plan.changes) {
            if (c.restart_required) {
                pending_restart_.push_back({c.property, c.original_value, c.proposed_value, "pending_restart"});
            }
        }
        record_history(plan.plan_id, "apply", std::string(name(plan.profile)), "applied_pending_restart",
                       "Written atomically with backup; restart BDS externally for changes to take effect.");
        return {ApplyStatus::AppliedPendingRestart,
                "Changes written atomically with backup. Restart BDS externally to activate.",
                post_sha, backup_file_str};
    } catch (const std::exception &ex) {
        return {ApplyStatus::FailedIo, std::string("Post-write check failed: ") + ex.what(), {}, backup_file_str};
    }
}

json AutotuningEngine::verify_pending_after_restart(std::string_view current_properties_text) {
    std::lock_guard lock(mutex_);
    if (pending_restart_.empty()) return json::array();
    Properties cur;
    try {
        cur = performance_properties(current_properties_text);
    } catch (const std::exception &) {
        return json::array();
    }
    json results = json::array();
    for (auto &p : pending_restart_) {
        const auto it = cur.find(p.property);
        if (it == cur.end()) {
            p.state = "externally_modified";
        } else if (it->second == p.applied_value) {
            p.state = "verified_active";
        } else if (it->second == p.original_value) {
            p.state = "reverted";
        } else {
            p.state = "externally_modified";
        }
        results.push_back({{"property", p.property}, {"original", p.original_value},
                           {"applied", p.applied_value}, {"state", p.state}});
    }
    record_history(last_applied_ ? last_applied_->plan_id : 0, "verify_restart",
                   std::string(name(config_.profile)), "checked", "Verified pending restart settings against current server.properties.");
    return results;
}

ApplyResult AutotuningEngine::rollback_last(const fs::path &properties_path) {
    std::lock_guard lock(mutex_);
    if (!last_applied_) {
        return {ApplyStatus::RejectedNoChanges, "No applied tuning change available to roll back.", {}, {}};
    }
    std::string current_bytes;
    try {
        current_bytes = read_bounded(properties_path, 1024 * 1024);
    } catch (const std::exception &ex) {
        return {ApplyStatus::FailedIo, std::string("Cannot read server.properties: ") + ex.what(), {}, {}};
    }
    if (sha256_hex(current_bytes) != last_applied_->post_apply_sha256) {
        record_history(last_applied_->plan_id, "rollback", last_applied_->profile_name,
                       "rejected_concurrent_modification", "External modification detected; refusing to overwrite.");
        return {ApplyStatus::RejectedConcurrentModification,
                "server.properties was modified externally after apply; refusing to overwrite newer edits.", {}, {}};
    }
    std::string io_err;
    if (!write_atomic(properties_path, last_applied_->original_bytes, io_err)) {
        return {ApplyStatus::FailedIo, io_err, {}, last_applied_->backup_path};
    }
    const auto rolled = *last_applied_;
    last_applied_.reset();
    pending_restart_.clear();
    record_history(rolled.plan_id, "rollback", rolled.profile_name, "reverted",
                   "Original server.properties restored atomically; restart BDS externally.");
    return {ApplyStatus::Reverted, "Original server.properties restored atomically. Restart BDS externally.",
            rolled.original_sha256, rolled.backup_path};
}

json AutotuningEngine::status_json() const {
    std::lock_guard lock(mutex_);
    return {
        {"schema_version", 1},
        {"mode", name(config_.mode)},
        {"profile", name(config_.profile)},
        {"allow_gameplay_changes", config_.allow_gameplay_changes},
        {"automatic_mode_available", false},
        {"automatic_mode_reason", "No supported live-apply, non-gameplay-affecting BDS properties exist on Endstone 0.11.x."},
        {"has_pending_restart", !pending_restart_.empty()},
        {"rollback_available", last_applied_.has_value()},
        {"history_entries", history_.size()},
    };
}

json AutotuningEngine::history_json() const {
    std::lock_guard lock(mutex_);
    json arr = json::array();
    for (const auto &h : history_) {
        arr.push_back({
            {"plan_id", h.plan_id},
            {"timestamp_ms", h.timestamp_ms},
            {"action", h.action},
            {"profile", h.profile},
            {"result", h.result},
            {"detail", h.detail},
        });
    }
    return arr;
}

json AutotuningEngine::pending_json() const {
    std::lock_guard lock(mutex_);
    json arr = json::array();
    for (const auto &p : pending_restart_) {
        arr.push_back({
            {"property", p.property},
            {"original", p.original_value},
            {"applied", p.applied_value},
            {"state", p.state},
        });
    }
    return arr;
}

json AutotuningEngine::export_json() const {
    return {
        {"schema_version", 1},
        {"status", status_json()},
        {"properties", property_registry_json(last_plan_ ? last_plan_->current_properties : Properties{})},
        {"pending_restart", pending_json()},
        {"history", history_json()},
    };
}

void AutotuningEngine::reset() {
    std::lock_guard lock(mutex_);
    last_plan_.reset();
    last_applied_.reset();
    pending_restart_.clear();
    history_.clear();
}

} // namespace eo
