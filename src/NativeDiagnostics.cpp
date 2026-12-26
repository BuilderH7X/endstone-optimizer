#include "optimizer/NativeDiagnostics.hpp"
#include "optimizer/Topology.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#else
#include <time.h>
#include <unistd.h>
#endif

namespace eo {
using nlohmann::json;

namespace {
std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
} // namespace

ProcessDiagnosticsSnapshot collect_process_diagnostics(double uptime_s) {
    const auto t0 = std::chrono::steady_clock::now();
    ProcessDiagnosticsSnapshot snap;
    snap.uptime_s = uptime_s;
    snap.timestamp_ms = now_ms();

#ifdef _WIN32
    const DWORD self_pid = GetCurrentProcessId();
    HANDLE hsnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hsnap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(hsnap, &pe)) {
            do {
                if (pe.th32ProcessID == self_pid) {
                    snap.thread_count = static_cast<std::uint32_t>(pe.cntThreads);
                    snap.thread_source = "os_reported";
                    break;
                }
            } while (Process32NextW(hsnap, &pe));
        }
        CloseHandle(hsnap);
    }
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pmc), sizeof(pmc))) {
        snap.rss_bytes = static_cast<std::uint64_t>(pmc.WorkingSetSize);
        snap.virtual_bytes = static_cast<std::uint64_t>(pmc.PrivateUsage);
        snap.memory_source = "os_reported";
    }
    FILETIME ct{}, et{}, kt{}, ut{};
    if (GetProcessTimes(GetCurrentProcess(), &ct, &et, &kt, &ut)) {
        const auto sec = [](FILETIME ft) {
            return static_cast<double>((static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 1e7;
        };
        snap.cpu_time_s = sec(kt) + sec(ut);
        snap.cpu_source = "os_reported";
    }
#else
    std::ifstream status("/proc/self/status");
    std::string key;
    while (status >> key) {
        if (key == "Threads:") {
            std::uint32_t tc = 0;
            if (status >> tc) {
                snap.thread_count = tc;
                snap.thread_source = "os_reported";
            }
        } else if (key == "VmRSS:") {
            std::uint64_t kb = 0;
            if (status >> kb) {
                snap.rss_bytes = kb * 1024ULL;
                snap.memory_source = "os_reported";
            }
        } else if (key == "VmSize:") {
            std::uint64_t kb = 0;
            if (status >> kb) {
                snap.virtual_bytes = kb * 1024ULL;
                snap.memory_source = "os_reported";
            }
        }
        std::string rest;
        std::getline(status, rest);
    }
    timespec ts{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0) {
        snap.cpu_time_s = static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1e9;
        snap.cpu_source = "os_reported";
    }
#endif

    const auto mem = system_memory();
    if (mem["available_bytes"].is_number_unsigned()) {
        snap.os_available_memory_bytes = mem["available_bytes"].get<std::uint64_t>();
    }
    if (mem["physical_bytes"].is_number_unsigned()) {
        snap.os_total_memory_bytes = mem["physical_bytes"].get<std::uint64_t>();
    }
    snap.collection_us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    return snap;
}

void NativeDiagnostics::register_policies(OptimizationPolicyEngine &policy_engine) const {
    policy_engine.register_policy({
        "native-diagnostics-collector",
        "Collects OS-reported process CPU, memory, and thread counts with source attribution.",
        "Windows x64 / Linux x86-64",
        "safe_read_only",
        "Set native_diagnostics.enabled=false and reload.",
        PolicyMode::MonitoringOnly, "monitoring_active", true, true});
    policy_engine.register_policy({
        "optimizer-internal-workers",
        "Bounded worker pool strictly for Optimizer-owned immutable-data analysis (NOT engine multithreading).",
        "Windows x64 / Linux x86-64",
        "safe_optimizer_owned",
        "Set workers.enabled=false for immediate synchronous fallback.",
        PolicyMode::Enabled, "enabled_active", true, true});
}

void NativeDiagnostics::apply_config(const NativeDiagnosticsConfig &cfg, OptimizationPolicyEngine *policy_engine) {
    std::lock_guard lock(mutex_);
    config_ = cfg;
    config_.interval_seconds = std::clamp(config_.interval_seconds, 5, 300);
    config_.max_history = std::clamp<std::size_t>(config_.max_history, 8, 240);
    while (history_.size() > config_.max_history) history_.pop_front();
    if (policy_engine) {
        policy_engine->set_policy_mode("native-diagnostics-collector",
                                       config_.enabled ? PolicyMode::MonitoringOnly : PolicyMode::Disabled);
        policy_engine->set_runtime_active("native-diagnostics-collector", config_.enabled,
                                          config_.enabled ? "monitoring_active" : "disabled");
    }
}

bool NativeDiagnostics::should_collect(double uptime_s) const {
    std::lock_guard lock(mutex_);
    if (!config_.enabled) return false;
    if (last_collect_s_ < 0.0) return true;
    return (uptime_s - last_collect_s_) >= static_cast<double>(config_.interval_seconds);
}

void NativeDiagnostics::update_incident(const std::string &id, bool triggered, const std::string &severity,
                                        const std::string &explanation, double uptime_s) {
    for (auto &inc : incidents_) {
        if (inc.id == id && inc.state != "resolved") {
            inc.last_seen_s = uptime_s;
            if (triggered) {
                inc.clean_streak = 0;
                if (++inc.streak >= 2) inc.state = "active";
                inc.severity = severity;
                inc.explanation = explanation;
            } else {
                inc.streak = 0;
                if (++inc.clean_streak >= 3) inc.state = "resolved";
            }
            return;
        }
    }
    if (!triggered) return;
    if (incidents_.size() >= kMaxIncidents) incidents_.pop_front();
    incidents_.push_back({id, severity, "detected", uptime_s, uptime_s, 1, 0, explanation});
}

void NativeDiagnostics::evaluate_incidents(const ProcessDiagnosticsSnapshot &snap, const WorkerPoolStats *worker_stats) {
    const bool low_mem = snap.os_available_memory_bytes && snap.os_total_memory_bytes &&
                         *snap.os_total_memory_bytes > 0 &&
                         (*snap.os_available_memory_bytes * 10ULL <= *snap.os_total_memory_bytes);
    update_incident("memory_pressure", low_mem, "moderate",
                    "OS available memory is <= 10% of total physical memory.", snap.uptime_s);

    update_incident("excessive_diagnostic_overhead", snap.collection_us > config_.overhead_warning_us, "low",
                    "Native diagnostic snapshot collection exceeded overhead warning threshold.", snap.uptime_s);

    if (worker_stats) {
        const bool sat = worker_stats->max_queue_size > 0 &&
                         (worker_stats->rejected > 0 || worker_stats->queue_depth * 10 >= worker_stats->max_queue_size * 8);
        update_incident("worker_queue_saturation", sat, "moderate",
                        "Internal Optimizer worker queue reached >= 80% capacity or rejected tasks.", snap.uptime_s);
        update_incident("worker_failures", worker_stats->failed > 0, "moderate",
                        "One or more internal Optimizer worker tasks threw an exception.", snap.uptime_s);
    }
}

ProcessDiagnosticsSnapshot NativeDiagnostics::collect(double uptime_s, const WorkerPoolStats *worker_stats) {
    auto snap = collect_process_diagnostics(uptime_s);
    std::lock_guard lock(mutex_);
    last_collect_s_ = uptime_s;
    if (history_.size() >= config_.max_history) history_.pop_front();
    history_.push_back(snap);
    evaluate_incidents(snap, worker_stats);
    return snap;
}

json NativeDiagnostics::process_json() const {
    std::lock_guard lock(mutex_);
    if (history_.empty()) return {{"available", false}};
    const auto &s = history_.back();
    return {
        {"available", true},
        {"uptime_s", s.uptime_s},
        {"timestamp_ms", s.timestamp_ms},
        {"thread_count", s.thread_count ? json(*s.thread_count) : json(nullptr)},
        {"thread_source", s.thread_source},
        {"cpu_time_s", s.cpu_time_s ? json(*s.cpu_time_s) : json(nullptr)},
        {"cpu_source", s.cpu_source},
        {"rss_bytes", s.rss_bytes ? json(*s.rss_bytes) : json(nullptr)},
        {"virtual_bytes", s.virtual_bytes ? json(*s.virtual_bytes) : json(nullptr)},
        {"memory_source", s.memory_source},
        {"os_available_memory_bytes", s.os_available_memory_bytes ? json(*s.os_available_memory_bytes) : json(nullptr)},
        {"os_total_memory_bytes", s.os_total_memory_bytes ? json(*s.os_total_memory_bytes) : json(nullptr)},
        {"collection_us", s.collection_us},
    };
}

json NativeDiagnostics::incidents_json() const {
    std::lock_guard lock(mutex_);
    json arr = json::array();
    for (const auto &inc : incidents_) {
        arr.push_back({
            {"id", inc.id},
            {"severity", inc.severity},
            {"state", inc.state},
            {"first_seen_s", inc.first_seen_s},
            {"last_seen_s", inc.last_seen_s},
            {"streak", inc.streak},
            {"clean_streak", inc.clean_streak},
            {"explanation", inc.explanation},
        });
    }
    return arr;
}

json NativeDiagnostics::history_json() const {
    std::lock_guard lock(mutex_);
    json arr = json::array();
    for (const auto &s : history_) {
        arr.push_back({
            {"uptime_s", s.uptime_s},
            {"thread_count", s.thread_count ? json(*s.thread_count) : json(nullptr)},
            {"rss_bytes", s.rss_bytes ? json(*s.rss_bytes) : json(nullptr)},
            {"cpu_time_s", s.cpu_time_s ? json(*s.cpu_time_s) : json(nullptr)},
            {"collection_us", s.collection_us},
        });
    }
    return arr;
}

json NativeDiagnostics::status_json() const {
    std::lock_guard lock(mutex_);
    return {
        {"schema_version", 1},
        {"enabled", config_.enabled},
        {"interval_seconds", config_.interval_seconds},
        {"experimental_observer_opt_in", config_.experimental_observer},
        {"history_snapshots", history_.size()},
        {"active_incidents", std::count_if(incidents_.begin(), incidents_.end(),
                                           [](const auto &i) { return i.state == "active" || i.state == "detected"; })},
    };
}

void NativeDiagnostics::reset() {
    std::lock_guard lock(mutex_);
    last_collect_s_ = -1.0;
    history_.clear();
    incidents_.clear();
}

} // namespace eo
