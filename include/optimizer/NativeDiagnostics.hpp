#pragma once

#include "optimizer/AddonEngine.hpp"
#include "optimizer/Core.hpp"
#include "optimizer/WorkerPool.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace eo {

struct ProcessDiagnosticsSnapshot {
    double uptime_s = 0.0;
    std::int64_t timestamp_ms = 0;
    std::optional<std::uint32_t> thread_count;
    std::optional<double> cpu_time_s;
    std::optional<std::uint64_t> rss_bytes;
    std::optional<std::uint64_t> virtual_bytes;
    std::optional<std::uint64_t> os_available_memory_bytes;
    std::optional<std::uint64_t> os_total_memory_bytes;
    double collection_us = 0.0;
    std::string thread_source = "unavailable";
    std::string memory_source = "unavailable";
    std::string cpu_source = "unavailable";
};

struct DiagnosticIncident {
    std::string id; // e.g. "memory_pressure", "worker_queue_saturation"
    std::string severity; // "low", "moderate", "high"
    std::string state; // "detected", "active", "resolved"
    double first_seen_s = 0.0;
    double last_seen_s = 0.0;
    unsigned streak = 0;
    unsigned clean_streak = 0;
    std::string explanation;
};

struct NativeDiagnosticsConfig {
    bool enabled = true;
    int interval_seconds = 10;
    bool experimental_observer = false;
    std::size_t max_history = 60;
    double overhead_warning_us = 5000.0;
};

ProcessDiagnosticsSnapshot collect_process_diagnostics(double uptime_s);

class NativeDiagnostics {
public:
    static constexpr std::size_t kMaxIncidents = 32;

    NativeDiagnostics() = default;

    void apply_config(const NativeDiagnosticsConfig &cfg, OptimizationPolicyEngine *policy_engine = nullptr);
    void register_policies(OptimizationPolicyEngine &policy_engine) const;

    bool should_collect(double uptime_s) const;
    ProcessDiagnosticsSnapshot collect(double uptime_s, const WorkerPoolStats *worker_stats = nullptr);

    nlohmann::json status_json() const;
    nlohmann::json process_json() const;
    nlohmann::json incidents_json() const;
    nlohmann::json history_json() const;
    void reset();

private:
    void evaluate_incidents(const ProcessDiagnosticsSnapshot &snap, const WorkerPoolStats *worker_stats);
    void update_incident(const std::string &id, bool triggered, const std::string &severity,
                         const std::string &explanation, double uptime_s);

    mutable std::mutex mutex_;
    NativeDiagnosticsConfig config_;
    double last_collect_s_ = -1.0;
    std::deque<ProcessDiagnosticsSnapshot> history_;
    std::deque<DiagnosticIncident> incidents_;
};

} // namespace eo
