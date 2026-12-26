#include "optimizer/Analysis.hpp"
#include "optimizer/BoundedFile.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace eo {
using nlohmann::json;
namespace {
const json &section(const json &root, const char *key) {
    static const json empty = json::object();
    const auto it = root.find(key);
    if (it == root.end()) return empty;
    if (!it->is_object()) throw std::runtime_error(std::string(key) + " must be an object");
    return *it;
}

template<class T> T value(const json &object, const char *key, T fallback) {
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    bool correct_type;
    if constexpr (std::is_same_v<T, bool>) correct_type = it->is_boolean();
    else if constexpr (std::is_same_v<T, std::string>) correct_type = it->is_string();
    else if constexpr (std::is_integral_v<T>) correct_type = it->is_number_integer();
    else correct_type = it->is_number();
    if (!correct_type) throw std::runtime_error(std::string(key) + " has an invalid type");
    if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) {
        if (it->get<double>() < -2147483648.0 || it->get<double>() > 2147483647.0)
            throw std::runtime_error(std::string(key) + " is outside the integer range");
    }
    return it->get<T>();
}

void range(double number, double low, double high, const char *key) {
    if (!std::isfinite(number) || number < low || number > high)
        throw std::runtime_error(std::string(key) + " is outside the supported range");
}
json scalar(Number value) { return value ? json(*value) : json(nullptr); }
json stats_json(const Stats &s) {
    return {{"count", s.count}, {"mean", scalar(s.mean)}, {"min", scalar(s.min)},
            {"max", scalar(s.max)}, {"median", scalar(s.median)}, {"p95", scalar(s.p95)},
            {"p99", scalar(s.p99)}};
}
} // namespace

json Config::defaults() {
    return {{"schema_version", 3}, {"general", {{"enabled", true}, {"profile", "safe"}, {"debug", false}}},
        {"telemetry", {{"enabled", true}, {"sample_interval_ticks", 20}, {"history_capacity", 3600}}},
        {"diagnostics", {{"enabled", true}, {"level", "info"}, {"slow_sample_threshold_ms", 50.0},
                         {"overhead_threshold_us", 1000.0}}},
        {"adaptive", {{"enabled", false}}},
        {"benchmark", {{"enabled", false}}},
        {"analysis", {{"extended_resources", false}, {"incidents", false}, {"spike_mspt", 100.0},
                      {"consecutive_slow", 3}, {"incident_cooldown_seconds", 30}}},
        {"entity_analysis", {{"enabled", false}, {"shadow_validation", false}, {"interval_seconds", 30},
                             {"max_entities", 2048}}},
        {"addon_engine", {{"enabled", true}, {"profiling_mode", "basic"}, {"metadata_cache", true},
                          {"dependency_cache", true}, {"adaptive_backoff", false},
                          {"sample_interval_ticks", 40}, {"max_history_snapshots", 32},
                          {"overhead_budget_us", 500.0}, {"overrides", json::object()}}},
        {"entity_governor", {{"mode", "monitoring"}, {"entity_warning_threshold", 500},
                             {"region_density_threshold", 64}, {"region_size_chunks", 4},
                             {"max_tracked_regions", 256}, {"max_history", 60},
                             {"spatial_interval_seconds", 30}, {"collection_budget_us", 2500.0},
                             {"recovery_seconds", 30}}},
        {"autotuning", {{"mode", "advisory"}, {"profile", "conservative"},
                        {"allow_gameplay_changes", false}, {"max_history", 32}}},
        {"native_diagnostics", {{"enabled", true}, {"interval_seconds", 10},
                                {"experimental_observer", false}, {"max_history", 60}}},
        {"workers", {{"enabled", true}, {"max_workers", 0}, {"max_queue", 64}}},
        {"world_preparation", {{"enabled", true}, {"auto_start", false}, {"max_areas", 4},
                               {"target_mspt", 35.0}, {"max_mspt", 45.0}, {"min_tps", 19.0},
                               {"cpu_limit_pct", 500.0}, {"disk_budget_mib", 512},
                               {"cell_chunks", 6}, {"edge_margin", 2}, {"settle_seconds", 3},
                               {"cell_timeout_seconds", 45}, {"max_retries", 2},
                               {"pause_on_players", true}, {"resume_delay_seconds", 10},
                               {"max_history", 16}}}};
}

Config Config::parse(const json &root) {
    if (!root.is_object()) throw std::runtime_error("Expected configuration object");
    const auto schema = value(root, "schema_version", 0);
    if (schema < 1 || schema > 3) throw std::runtime_error("Expected configuration schema_version 1, 2 or 3");
    Config c;
    const auto &general = section(root, "general");
    const auto &telemetry = section(root, "telemetry");
    const auto &diagnostics = section(root, "diagnostics");
    const auto &benchmark = section(root, "benchmark");
    c.enabled = value(general, "enabled", c.enabled);
    c.debug = value(general, "debug", c.debug);
    c.profile = value(general, "profile", c.profile);
    if (c.profile != "safe" && c.profile != "balanced" && c.profile != "extreme")
        throw std::runtime_error("Expected safe, balanced or extreme profile");
    c.adaptive = value(section(root, "adaptive"), "enabled", false);
    c.telemetry = value(telemetry, "enabled", c.telemetry);
    c.interval = value(telemetry, "sample_interval_ticks", c.interval);
    c.capacity = value(telemetry, "history_capacity", c.capacity);
    c.diagnostics = value(diagnostics, "enabled", c.diagnostics);
    c.level = value(diagnostics, "level", c.level);
    if (c.level != "info" && c.level != "warning" && c.level != "error")
        throw std::runtime_error("diagnostics.level must be info, warning or error");
    c.slow_mspt = value(diagnostics, "slow_sample_threshold_ms", c.slow_mspt);
    c.overhead_us = value(diagnostics, "overhead_threshold_us", c.overhead_us);
    c.benchmark = value(benchmark, "enabled", c.benchmark);
    if (schema >= 2) {
        const auto &analysis = section(root, "analysis");
        c.extended_resources = value(analysis, "extended_resources", c.extended_resources);
        c.incidents = value(analysis, "incidents", c.incidents);
        c.spike_mspt = value(analysis, "spike_mspt", c.spike_mspt);
        c.consecutive_slow = value(analysis, "consecutive_slow", c.consecutive_slow);
        c.incident_cooldown = value(analysis, "incident_cooldown_seconds", c.incident_cooldown);
        range(c.spike_mspt, 1, 60000, "spike_mspt");
        range(c.consecutive_slow, 1, 60, "consecutive_slow");
        range(c.incident_cooldown, 1, 3600, "incident_cooldown_seconds");
    }
    if (schema >= 3) {
        const auto &entity = section(root, "entity_analysis");
        c.entity_observation = value(entity, "enabled", c.entity_observation);
        c.entity_shadow = value(entity, "shadow_validation", c.entity_shadow);
        c.entity_interval_seconds = value(entity, "interval_seconds", c.entity_interval_seconds);
        c.entity_limit = value(entity, "max_entities", c.entity_limit);
        range(c.entity_interval_seconds, 5, 3600, "entity interval_seconds");
        range(c.entity_limit, 1, 8192, "entity max_entities");
        if (root.contains("addon_engine")) {
            const auto &ae = section(root, "addon_engine");
            c.addon_engine.enabled = value(ae, "enabled", c.addon_engine.enabled);
            c.addon_engine.profiling_mode = value(ae, "profiling_mode", c.addon_engine.profiling_mode);
            if (c.addon_engine.profiling_mode != "off" && c.addon_engine.profiling_mode != "basic" &&
                c.addon_engine.profiling_mode != "detailed" && c.addon_engine.profiling_mode != "adaptive")
                throw std::runtime_error("addon_engine.profiling_mode must be off, basic, detailed or adaptive");
            c.addon_engine.metadata_cache = value(ae, "metadata_cache", c.addon_engine.metadata_cache);
            c.addon_engine.dependency_cache = value(ae, "dependency_cache", c.addon_engine.dependency_cache);
            c.addon_engine.adaptive_backoff = value(ae, "adaptive_backoff", c.addon_engine.adaptive_backoff);
            c.addon_engine.sample_interval_ticks = value(ae, "sample_interval_ticks", c.addon_engine.sample_interval_ticks);
            c.addon_engine.max_history_snapshots = value(ae, "max_history_snapshots", c.addon_engine.max_history_snapshots);
            c.addon_engine.overhead_budget_us = value(ae, "overhead_budget_us", c.addon_engine.overhead_budget_us);
            range(c.addon_engine.sample_interval_ticks, 20, 1200, "addon_engine.sample_interval_ticks");
            range(c.addon_engine.max_history_snapshots, 4, 64, "addon_engine.max_history_snapshots");
            range(c.addon_engine.overhead_budget_us, 50, 5000, "addon_engine.overhead_budget_us");
            if (ae.contains("overrides")) {
                const auto &ov_obj = ae.at("overrides");
                if (!ov_obj.is_object() || ov_obj.size() > 128)
                    throw std::runtime_error("addon_engine.overrides must be an object with at most 128 entries");
                for (const auto &[k, v] : ov_obj.items()) {
                    if (k.empty() || k.size() > 128 || !v.is_object())
                        throw std::runtime_error("Invalid addon_engine override entry");
                    Config::AddonOverrideConfig ov;
                    ov.profile_enabled = value(v, "profile_enabled", true);
                    ov.exclude_from_profiling = value(v, "exclude_from_profiling", false);
                    if (v.contains("policy_mode") && !v.at("policy_mode").is_null()) {
                        const auto pm = value(v, "policy_mode", std::string{});
                        if (pm != "disabled" && pm != "monitoring_only" && pm != "recommendations_only" &&
                            pm != "opt_in" && pm != "enabled")
                            throw std::runtime_error("Invalid addon_engine override policy_mode");
                        ov.policy_mode = pm;
                    }
                    c.addon_engine.overrides.emplace(k, std::move(ov));
                }
            }
        }
        if (root.contains("entity_governor")) {
            const auto &eg = section(root, "entity_governor");
            c.entity_governor.mode = value(eg, "mode", c.entity_governor.mode);
            if (c.entity_governor.mode != "disabled" && c.entity_governor.mode != "monitoring" &&
                c.entity_governor.mode != "advisory" && c.entity_governor.mode != "adaptive")
                throw std::runtime_error("entity_governor.mode must be disabled, monitoring, advisory or adaptive");
            c.entity_governor.entity_warning_threshold = value(eg, "entity_warning_threshold", c.entity_governor.entity_warning_threshold);
            c.entity_governor.region_density_threshold = value(eg, "region_density_threshold", c.entity_governor.region_density_threshold);
            c.entity_governor.region_size_chunks = value(eg, "region_size_chunks", c.entity_governor.region_size_chunks);
            c.entity_governor.max_tracked_regions = value(eg, "max_tracked_regions", c.entity_governor.max_tracked_regions);
            c.entity_governor.max_history = value(eg, "max_history", c.entity_governor.max_history);
            c.entity_governor.spatial_interval_seconds = value(eg, "spatial_interval_seconds", c.entity_governor.spatial_interval_seconds);
            c.entity_governor.collection_budget_us = value(eg, "collection_budget_us", c.entity_governor.collection_budget_us);
            c.entity_governor.recovery_seconds = value(eg, "recovery_seconds", c.entity_governor.recovery_seconds);
            range(c.entity_governor.entity_warning_threshold, 100, 50000, "entity_governor.entity_warning_threshold");
            range(c.entity_governor.region_density_threshold, 16, 4096, "entity_governor.region_density_threshold");
            range(c.entity_governor.region_size_chunks, 1, 16, "entity_governor.region_size_chunks");
            range(c.entity_governor.max_tracked_regions, 16, 1024, "entity_governor.max_tracked_regions");
            range(c.entity_governor.max_history, 8, 240, "entity_governor.max_history");
            range(c.entity_governor.spatial_interval_seconds, 5, 3600, "entity_governor.spatial_interval_seconds");
            range(c.entity_governor.collection_budget_us, 100, 20000, "entity_governor.collection_budget_us");
            range(c.entity_governor.recovery_seconds, 5, 600, "entity_governor.recovery_seconds");
        }
        if (root.contains("autotuning")) {
            const auto &at = section(root, "autotuning");
            c.autotuning.mode = value(at, "mode", c.autotuning.mode);
            if (c.autotuning.mode != "disabled" && c.autotuning.mode != "monitoring" &&
                c.autotuning.mode != "advisory" && c.autotuning.mode != "assisted")
                throw std::runtime_error("autotuning.mode must be disabled, monitoring, advisory or assisted");
            c.autotuning.profile = value(at, "profile", c.autotuning.profile);
            if (c.autotuning.profile != "conservative" && c.autotuning.profile != "balanced" &&
                c.autotuning.profile != "performance" && c.autotuning.profile != "custom")
                throw std::runtime_error("autotuning.profile must be conservative, balanced, performance or custom");
            c.autotuning.allow_gameplay_changes = value(at, "allow_gameplay_changes", c.autotuning.allow_gameplay_changes);
            c.autotuning.max_history = value(at, "max_history", c.autotuning.max_history);
            range(c.autotuning.max_history, 4, 64, "autotuning.max_history");
        }
        if (root.contains("native_diagnostics")) {
            const auto &nd = section(root, "native_diagnostics");
            c.native_diagnostics.enabled = value(nd, "enabled", c.native_diagnostics.enabled);
            c.native_diagnostics.interval_seconds = value(nd, "interval_seconds", c.native_diagnostics.interval_seconds);
            c.native_diagnostics.experimental_observer = value(nd, "experimental_observer", c.native_diagnostics.experimental_observer);
            c.native_diagnostics.max_history = value(nd, "max_history", c.native_diagnostics.max_history);
            range(c.native_diagnostics.interval_seconds, 5, 300, "native_diagnostics.interval_seconds");
            range(c.native_diagnostics.max_history, 8, 240, "native_diagnostics.max_history");
        }
        if (root.contains("workers")) {
            const auto &wk = section(root, "workers");
            c.workers.enabled = value(wk, "enabled", c.workers.enabled);
            c.workers.max_workers = value(wk, "max_workers", c.workers.max_workers);
            c.workers.max_queue = value(wk, "max_queue", c.workers.max_queue);
            range(c.workers.max_workers, 0, 8, "workers.max_workers");
            range(c.workers.max_queue, 8, 512, "workers.max_queue");
        }
        if (root.contains("world_preparation")) {
            const auto &wp = section(root, "world_preparation");
            c.world_preparation.enabled = value(wp, "enabled", c.world_preparation.enabled);
            c.world_preparation.auto_start = value(wp, "auto_start", c.world_preparation.auto_start);
            c.world_preparation.max_areas = value(wp, "max_areas", c.world_preparation.max_areas);
            c.world_preparation.target_mspt = value(wp, "target_mspt", c.world_preparation.target_mspt);
            c.world_preparation.max_mspt = value(wp, "max_mspt", c.world_preparation.max_mspt);
            c.world_preparation.min_tps = value(wp, "min_tps", c.world_preparation.min_tps);
            c.world_preparation.cpu_limit_pct = value(wp, "cpu_limit_pct", c.world_preparation.cpu_limit_pct);
            c.world_preparation.disk_budget_mib = value(wp, "disk_budget_mib", c.world_preparation.disk_budget_mib);
            c.world_preparation.cell_chunks = value(wp, "cell_chunks", c.world_preparation.cell_chunks);
            c.world_preparation.edge_margin = value(wp, "edge_margin", c.world_preparation.edge_margin);
            c.world_preparation.settle_seconds = value(wp, "settle_seconds", c.world_preparation.settle_seconds);
            c.world_preparation.cell_timeout_seconds = value(wp, "cell_timeout_seconds", c.world_preparation.cell_timeout_seconds);
            c.world_preparation.max_retries = value(wp, "max_retries", c.world_preparation.max_retries);
            c.world_preparation.pause_on_players = value(wp, "pause_on_players", c.world_preparation.pause_on_players);
            c.world_preparation.resume_delay_seconds = value(wp, "resume_delay_seconds", c.world_preparation.resume_delay_seconds);
            c.world_preparation.max_history = value(wp, "max_history", c.world_preparation.max_history);
            range(c.world_preparation.max_areas, 1, 10, "world_preparation.max_areas");
            range(c.world_preparation.target_mspt, 10, 48, "world_preparation.target_mspt");
            range(c.world_preparation.max_mspt, 10, 49, "world_preparation.max_mspt");
            range(c.world_preparation.min_tps, 15, 20, "world_preparation.min_tps");
            range(c.world_preparation.cpu_limit_pct, 25, 6400, "world_preparation.cpu_limit_pct");
            range(c.world_preparation.disk_budget_mib, 16, 65536, "world_preparation.disk_budget_mib");
            range(c.world_preparation.cell_chunks, 1, 10, "world_preparation.cell_chunks");
            range(c.world_preparation.edge_margin, 0, 4, "world_preparation.edge_margin");
            range(c.world_preparation.settle_seconds, 0, 30, "world_preparation.settle_seconds");
            range(c.world_preparation.cell_timeout_seconds, 10, 300, "world_preparation.cell_timeout_seconds");
            range(c.world_preparation.max_retries, 0, 5, "world_preparation.max_retries");
            range(c.world_preparation.resume_delay_seconds, 0, 300, "world_preparation.resume_delay_seconds");
            range(c.world_preparation.max_history, 4, 64, "world_preparation.max_history");
        }
    }
    range(c.interval, 1, 1200, "sample_interval_ticks");
    range(c.capacity, 16, 36000, "history_capacity");
    range(c.slow_mspt, 1, 60000, "slow_sample_threshold_ms");
    range(c.overhead_us, 1, 100000, "overhead_threshold_us");
    return c;
}

Config Config::load(const std::filesystem::path &file) {
    if (std::filesystem::symlink_status(file).type() == std::filesystem::file_type::not_found) {
        if (const auto parent = file.parent_path(); !parent.empty())
            std::filesystem::create_directories(parent);
        std::ofstream out(file);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << defaults().dump(2) << '\n';
        out.close();
    }
    return parse(json::parse(read_bounded(file, 1024 * 1024), nullptr, false));
}

std::string_view name(Support state) {
    switch (state) {
    case Support::Supported: return "Supported";
    case Support::Partial: return "Partially supported";
    case Support::Unsupported: return "Unsupported";
    case Support::Unknown: return "Unknown";
    case Support::Experimental: return "Experimental";
    }
    return "Unknown";
}

Support runtime_support(std::string_view endstone, std::string_view bedrock, std::string_view api, bool windows_x64) {
    if (endstone.empty() || bedrock.empty() || api.empty()) return Support::Unknown;
    if (api != "0.11") return Support::Unsupported;
    const bool match_01117 = endstone == "0.11.17" && (bedrock == "26.70" || bedrock == "1.26.70" || bedrock == "1.26.70.3");
    const bool match_01118 = endstone == "0.11.18" && (bedrock == "26.71" || bedrock == "1.26.71" || bedrock == "1.26.71.1");
    if (!match_01117 && !match_01118) return Support::Unsupported;
    return windows_x64 ? Support::Supported : Support::Partial;
}

Resources resources(bool extended) {
    Resources result;
#ifdef _WIN32
    FILETIME start{}, end{}, kernel{}, user{};
    if (GetProcessTimes(GetCurrentProcess(), &start, &end, &kernel, &user)) {
        const auto seconds = [](FILETIME time) {
            return ((static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime) / 1e7;
        };
        result.cpu_time_s = seconds(kernel) + seconds(user);
    }
    PROCESS_MEMORY_COUNTERS_EX counters{};
    const auto size = extended ? sizeof(counters) : sizeof(PROCESS_MEMORY_COUNTERS);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
                             static_cast<DWORD>(size))) {
        result.resident_bytes = static_cast<double>(counters.WorkingSetSize);
        if (extended) {
            result.private_bytes = static_cast<double>(counters.PrivateUsage);
            result.peak_resident_bytes = static_cast<double>(counters.PeakWorkingSetSize);
        }
    }
    if (extended) {
        IO_COUNTERS io{};
        if (GetProcessIoCounters(GetCurrentProcess(), &io)) {
            result.read_bytes = static_cast<double>(io.ReadTransferCount);
            result.write_bytes = static_cast<double>(io.WriteTransferCount);
        }
    }
#else
    timespec time{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &time) == 0)
        result.cpu_time_s = time.tv_sec + time.tv_nsec / 1e9;
    if (extended) {
        rusage usage{};
        if (getrusage(RUSAGE_SELF, &usage) == 0) result.peak_resident_bytes = usage.ru_maxrss * 1024.0;
    }
    // Current Linux RSS and I/O are collected by the external runner.
#endif
    return result;
}

Number reading(double value) { return std::isfinite(value) && value >= 0 ? Number(value) : std::nullopt; }
bool allowed(bool admin_action, bool operator_permission) { return !admin_action || operator_permission; }
bool valid_command(const std::vector<std::string> &args) {
    if (args.empty()) return true;
    if (args.size() == 3)
        return (args[0] == "optimize" && (args[1] == "info" || args[1] == "enable" || args[1] == "disable")) ||
               (args[0] == "pregenerate" &&
                ((args[1] == "start" && args[2] == "confirm") ||
                 (args[1] == "recovery" && (args[2] == "clear" || args[2] == "confirm")))) ||
               (args[0] == "addons" && args[1] == "profile" &&
                (args[2] == "basic" || args[2] == "detailed" || args[2] == "adaptive" ||
                 args[2] == "off" || args[2] == "status")) ||
               (args[0] == "addons" && args[1] == "policy" && !args[2].empty() && args[2].size() <= 64) ||
               (args[0] == "governor" && args[1] == "mode" &&
                (args[2] == "disabled" || args[2] == "monitoring" || args[2] == "advisory" || args[2] == "adaptive")) ||
               (args[0] == "tune" && args[1] == "profile" &&
                (args[2] == "conservative" || args[2] == "balanced" || args[2] == "performance" || args[2] == "custom")) ||
               (args[0] == "tune" && args[1] == "mode" &&
                (args[2] == "disabled" || args[2] == "monitoring" || args[2] == "advisory" ||
                 args[2] == "assisted" || args[2] == "automatic")) ||
               (args[0] == "workers" && args[1] == "mode" && (args[2] == "on" || args[2] == "off"));
    if (args.size() == 2) {
        if (args[0] == "diagnostics")
            return args[1] == "hardware" || args[1] == "process" || args[1] == "capabilities" ||
                   args[1] == "native" || args[1] == "incidents";
        if (args[0] == "workers")
            return args[1] == "stats" || args[1] == "budget" || args[1] == "tasks";
        if (args[0] == "governor")
            return args[1] == "status" || args[1] == "policies" || args[1] == "incidents" || args[1] == "assess";
        if (args[0] == "addons")
            return args[1] == "list" || args[1] == "audit" || args[1] == "hotspots" ||
                   args[1] == "policies" || args[1] == "history" || args[1] == "export";
        if (args[0] == "advisor") return args[1] == "analyze" || args[1] == "export" || args[1] == "status";
        if (args[0] == "pregenerate")
            return args[1] == "status" || args[1] == "pause" || args[1] == "resume" || args[1] == "cancel" ||
                   args[1] == "plan" || args[1] == "preview" || args[1] == "progress" || args[1] == "areas" ||
                   args[1] == "retries" || args[1] == "recovery" || args[1] == "history" || args[1] == "about";
        if (args[0] == "tune")
            return args[1] == "recommend" || args[1] == "status" || args[1] == "hardware" ||
                   args[1] == "properties" || args[1] == "profiles" || args[1] == "plan" ||
                   args[1] == "preview" || args[1] == "apply" || args[1] == "rollback" ||
                   args[1] == "history";
        if (args[0] == "benchmark") return args[1] == "start" || args[1] == "stop" || args[1] == "status";
        if (args[0] == "debug") return args[1] == "on" || args[1] == "off";
        if (args[0] == "ticks") return args[1] == "histogram";
        if (args[0] == "report") return args[1] == "html" || args[1] == "optimization";
        if (args[0] == "entities")
            return args[1] == "stats" || args[1] == "types" || args[1] == "dimensions" ||
                   args[1] == "density" || args[1] == "queries" || args[1] == "hotspots" ||
                   args[1] == "history" || args[1] == "export";
        if (args[0] == "optimize")
            return args[1] == "status" || args[1] == "modules" || args[1] == "conflicts" ||
                   args[1] == "validation" || args[1] == "diagnostics";
        if (args[0] == "ai") return args[1] == "stats" || args[1] == "hotspots";
        if (args[0] == "collision" || args[0] == "pathfinding" || args[0] == "cache") return args[1] == "stats";
        if (args[0] == "profile") return args[1] == "status";
        if (args[0] == "hotspots") return args[1] == "native" || args[1] == "scripts";
        return false;
    }
    if (args.size() != 1) return false;
    for (const auto action : {"help", "status", "version", "tps", "stats", "modules", "compatibility", "report", "reload", "ticks", "spikes", "memory", "addons", "threads", "hotspots", "hardware", "governor", "tune", "diagnostics", "workers"})
        if (args[0] == action) return true;
    return false;
}

History::History(std::size_t capacity) : data_(capacity) {
    if (!capacity) throw std::invalid_argument("History capacity must be positive");
}
Sample &History::push(Sample sample) {
    auto &slot = data_[next_];
    slot = std::move(sample);
    next_ = (next_ + 1) % data_.size();
    if (size_ < data_.size()) ++size_;
    else ++overwritten_;
    return slot;
}
const Sample *History::last() const {
    return size_ ? &data_[(next_ + data_.size() - 1) % data_.size()] : nullptr;
}
std::vector<Sample> History::copy() const {
    std::vector<Sample> result;
    result.reserve(size_);
    const auto first = (next_ + data_.size() - size_) % data_.size();
    for (std::size_t i = 0; i < size_; ++i) result.push_back(data_[(first + i) % data_.size()]);
    return result;
}

bool Benchmark::start(std::size_t capacity) {
    if (active()) return false;
    samples_.emplace(capacity);
    return true;
}
bool Benchmark::append(const Sample &sample) {
    if (!samples_) return false;
    samples_->push(sample);
    return true;
}
std::optional<History> Benchmark::stop() { return std::exchange(samples_, std::nullopt); }

Stats summarize(std::vector<Number> values) {
    std::erase_if(values, [](Number n) { return !n || !std::isfinite(*n); });
    if (values.empty()) return {};
    std::sort(values.begin(), values.end());
    double sum = 0;
    for (auto n : values) sum += *n;
    const auto percentile = [&values](double p) {
        const double index = (values.size() - 1) * p;
        const auto low = static_cast<std::size_t>(index);
        return std::lerp(*values[low], *values[static_cast<std::size_t>(std::ceil(index))], index - low);
    };
    return {values.size(), sum / values.size(), values.front(), values.back(),
            percentile(.5), percentile(.95), percentile(.99)};
}
std::optional<std::uint64_t> RateLimit::allow(std::string_view code, Clock::time_point now) {
    auto it = entries_.find(code);
    if (it == entries_.end()) {
        if (entries_.size() >= 128) {
            for (auto iter = entries_.begin(); iter != entries_.end();) {
                if (now >= iter->second.next) iter = entries_.erase(iter);
                else ++iter;
            }
            if (entries_.size() >= 128) return std::nullopt;
        }
        entries_.emplace(code, Entry{now + std::chrono::seconds(30)});
        return 0;
    }
    auto &entry = it->second;
    if (now < entry.next) {
        ++entry.suppressed;
        return std::nullopt;
    }
    entry.next = now + std::chrono::seconds(30);
    return std::exchange(entry.suppressed, 0);
}

namespace {
constexpr std::size_t kStreamFlushBytes = 64 * 1024;

inline void flush_if_needed(std::ofstream &out, std::string &buf, bool force = false) {
    if (buf.empty()) return;
    if (force || buf.size() >= kStreamFlushBytes) {
        out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
        buf.clear();
    }
}

template<typename Int>
inline void append_int(std::string &buf, Int v) {
    char tmp[32];
    const auto [ptr, ec] = std::to_chars(tmp, tmp + sizeof(tmp), v);
    if (ec == std::errc{}) buf.append(tmp, static_cast<std::size_t>(ptr - tmp));
}

// Matches nlohmann::json's exact floating-point dump format (shortest round-trip, fixed form
// for exact large integers like 512000000.0, "null" for non-finite values) with zero allocations.
inline void append_json_double(std::string &buf, double v) {
    if (!std::isfinite(v)) {
        buf.append("null");
        return;
    }
    char tmp[64];
    const bool exact_fixed_int = std::trunc(v) == v && std::abs(v) < 1e15;
    const auto [ptr, ec] = exact_fixed_int
        ? std::to_chars(tmp, tmp + sizeof(tmp), v, std::chars_format::fixed, 1)
        : std::to_chars(tmp, tmp + sizeof(tmp), v);
    if (ec != std::errc{}) {
        buf.append("null");
        return;
    }
    const std::string_view sv(tmp, static_cast<std::size_t>(ptr - tmp));
    buf.append(sv);
    if (!exact_fixed_int && sv.find_first_of(".eE") == std::string_view::npos) buf.append(".0");
}

inline void append_json_number(std::string &buf, Number n) {
    if (n) append_json_double(buf, *n);
    else buf.append("null");
}

inline void append_csv_double(std::string &buf, double v) {
    if (!std::isfinite(v)) return;
    char tmp[64];
    const auto [ptr, ec] = std::to_chars(tmp, tmp + sizeof(tmp), v, std::chars_format::general, 12);
    if (ec == std::errc{}) buf.append(tmp, static_cast<std::size_t>(ptr - tmp));
}

inline void append_csv_number(std::string &buf, Number n) {
    if (n) append_csv_double(buf, *n);
}

// Appends a sample row formatted identically to nlohmann::json::dump(2) inside a top-level
// "samples": [ ... ] array (keys strictly sorted lexicographically, 2-space indentation).
inline void append_sample_json(std::string &buf, const Sample &s, bool trailing_comma) {
    buf.append("    {\n      \"average_mspt\": ");
    append_json_number(buf, s.average_mspt);
    buf.append(",\n      \"average_tick_usage\": ");
    append_json_number(buf, s.average_tick_usage);
    buf.append(",\n      \"average_tps\": ");
    append_json_number(buf, s.average_tps);
    buf.append(",\n      \"callback_us\": ");
    append_json_double(buf, s.callback_us);
    buf.append(",\n      \"cpu_pct_host\": ");
    append_json_number(buf, s.cpu_pct_host);
    buf.append(",\n      \"cpu_pct_one_core\": ");
    append_json_number(buf, s.cpu_pct_one_core);
    buf.append(",\n      \"cpu_time_s\": ");
    append_json_number(buf, s.cpu_time_s);
    buf.append(",\n      \"diagnostics_us\": ");
    append_json_double(buf, s.diagnostics_us);
    buf.append(",\n      \"mspt\": ");
    append_json_number(buf, s.mspt);
    buf.append(",\n      \"optimizer_uptime_s\": ");
    append_json_double(buf, s.uptime_s);
    buf.append(",\n      \"peak_resident_bytes\": ");
    append_json_number(buf, s.peak_resident_bytes);
    buf.append(",\n      \"players\": ");
    append_int(buf, s.players);
    buf.append(",\n      \"private_bytes\": ");
    append_json_number(buf, s.private_bytes);
    buf.append(",\n      \"read_transfer_bytes\": ");
    append_json_number(buf, s.read_bytes);
    buf.append(",\n      \"resident_bytes\": ");
    append_json_number(buf, s.resident_bytes);
    buf.append(",\n      \"sample_us\": ");
    append_json_double(buf, s.sample_us);
    buf.append(",\n      \"statistics_us\": ");
    append_json_double(buf, s.statistics_us);
    buf.append(",\n      \"tick_usage\": ");
    append_json_number(buf, s.tick_usage);
    buf.append(",\n      \"timestamp_ms\": ");
    append_int(buf, s.timestamp_ms);
    buf.append(",\n      \"tps\": ");
    append_json_number(buf, s.tps);
    buf.append(",\n      \"write_transfer_bytes\": ");
    append_json_number(buf, s.write_bytes);
    buf.append(trailing_comma ? "\n    },\n" : "\n    }\n");
}

// Writes the top-level JSON document with 2-space indentation and sorted keys, streaming
// "samples" directly without materializing a json::object DOM for each row.
void write_report_json_streamed(const std::filesystem::path &target,
                                const json &document,
                                const std::vector<Sample> &samples) {
    // Validate and serialize every non-sample field before creating the temp file so
    // invalid UTF-8 or metadata errors fail cleanly without leaving partial artifacts.
    const auto &obj = document.get_ref<const json::object_t &>();
    std::vector<std::pair<std::string_view, std::string>> serialized_fields;
    serialized_fields.reserve(obj.size() + 1);
    for (const auto &[k, v] : obj) {
        if (k == "samples") continue;
        serialized_fields.emplace_back(k, v.dump(2));
    }
    const auto samples_it = std::lower_bound(
        serialized_fields.begin(), serialized_fields.end(), std::string_view("samples"),
        [](const auto &pair, std::string_view key) { return pair.first < key; });
    serialized_fields.emplace(samples_it, std::string_view("samples"), std::string{});

    const auto pending = target.parent_path() / (target.filename().string() + ".tmp");
    try {
        std::ofstream out(pending, std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        std::string buf;
        buf.reserve(kStreamFlushBytes + 4096);
        buf.append("{\n");
        for (std::size_t idx = 0; idx < serialized_fields.size(); ++idx) {
            const auto &[key, dumped] = serialized_fields[idx];
            const bool has_next = (idx + 1) < serialized_fields.size();
            buf.append("  ");
            buf.append(json(key).dump());
            buf.append(": ");
            if (key == "samples") {
                if (samples.empty()) {
                    buf.append("[]");
                } else {
                    buf.append("[\n");
                    flush_if_needed(out, buf);
                    for (std::size_t i = 0; i < samples.size(); ++i) {
                        append_sample_json(buf, samples[i], (i + 1) < samples.size());
                        flush_if_needed(out, buf);
                    }
                    buf.append("  ]");
                }
            } else {
                // Re-indent nested newlines by 2 spaces to match nlohmann::json::dump(2).
                for (char ch : dumped) {
                    buf.push_back(ch);
                    if (ch == '\n') buf.append("  ");
                }
            }
            buf.append(has_next ? ",\n" : "\n");
            flush_if_needed(out, buf);
        }
        buf.append("}\n");
        flush_if_needed(out, buf, true);
        out.close();
        std::filesystem::rename(pending, target);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(pending, ignored);
        throw;
    }
}
} // namespace

std::string write_report(Report report) {
    const auto start = Clock::now();
    auto document = std::move(report.metadata);
    std::vector<Number> mspt, tps, overhead;
    mspt.reserve(report.samples.size());
    tps.reserve(report.samples.size());
    overhead.reserve(report.samples.size());
    for (const auto &s : report.samples) {
        mspt.push_back(s.mspt);
        tps.push_back(s.tps);
        overhead.push_back(s.callback_us);
    }
    document["measurement"] = "sampled_server_telemetry";
    document["sampled_mspt"] = stats_json(summarize(std::move(mspt)));
    document["sampled_tps"] = stats_json(summarize(std::move(tps)));
    document["callback_us"] = stats_json(summarize(std::move(overhead)));
    document["individual_ticks"] = nullptr;
    document["rolling_sampled_mspt"] = sampled_windows(report.samples);
    document["dropped_samples"] = report.dropped;
    document["history_storage_bytes"] = report.history_bytes;
    document["report_queue_depth"] = 1;
    document["report_prepare_ms"] = std::chrono::duration<double, std::milli>(Clock::now() - start).count();

    // Fail fast on invalid metadata before creating the output directory.
    (void)document.dump();

    const auto write_text = [&report](const char *filename, const std::string &contents) {
        std::ofstream out(report.directory / filename, std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        out.close();
    };
    if (const auto parent = report.directory.parent_path(); !parent.empty())
        std::filesystem::create_directories(parent);
    if (!std::filesystem::create_directory(report.directory))
        throw std::runtime_error("Report directory already exists");

    // Buffered streaming CSV writer using std::to_chars (zero locale or per-field iostream overhead).
    {
        std::ofstream csv(report.directory / "samples.csv", std::ios::binary);
        csv.exceptions(std::ios::failbit | std::ios::badbit);
        std::string buf;
        buf.reserve(kStreamFlushBytes + 1024);
        buf.append("timestamp_ms,optimizer_uptime_s,tps,average_tps,mspt,average_mspt,tick_usage,average_tick_usage,players,"
                   "cpu_time_s,resident_bytes,sample_us,statistics_us,diagnostics_us,callback_us\n");
        for (const auto &s : report.samples) {
            append_int(buf, s.timestamp_ms);
            buf.push_back(',');
            append_csv_double(buf, s.uptime_s);
            for (auto item : {s.tps, s.average_tps, s.mspt, s.average_mspt, s.tick_usage, s.average_tick_usage}) {
                buf.push_back(',');
                append_csv_number(buf, item);
            }
            buf.push_back(',');
            append_int(buf, s.players);
            for (auto item : {s.cpu_time_s, s.resident_bytes}) {
                buf.push_back(',');
                append_csv_number(buf, item);
            }
            buf.push_back(',');
            append_csv_double(buf, s.sample_us);
            buf.push_back(',');
            append_csv_double(buf, s.statistics_us);
            buf.push_back(',');
            append_csv_double(buf, s.diagnostics_us);
            buf.push_back(',');
            append_csv_double(buf, s.callback_us);
            buf.push_back('\n');
            flush_if_needed(csv, buf);
        }
        flush_if_needed(csv, buf, true);
        csv.close();
    }

    std::string markdown;
    markdown.reserve(384);
    markdown.append("# Endstone Optimizer report\n\nSampled server telemetry. Individual tick metrics are unavailable.\n\n- Samples: ");
    append_int(markdown, report.samples.size());
    markdown.append("\n- Dropped samples: ");
    append_int(markdown, report.dropped);
    markdown.append("\n- Sampled MSPT mean: ");
    markdown.append(document["sampled_mspt"]["mean"].dump());
    markdown.append("\n- Sampled TPS minimum: ");
    markdown.append(document["sampled_tps"]["min"].dump());
    markdown.append("\n- Callback mean in microseconds: ");
    markdown.append(document["callback_us"]["mean"].dump());
    markdown.push_back('\n');
    write_text("summary.md", markdown);

    if (report.html) write_text("index.html", telemetry_html(document, report.samples));
    document["report_prepare_and_first_writes_ms"] =
        std::chrono::duration<double, std::milli>(Clock::now() - start).count();

    // Publish the completed JSON only after streamed serialization and close succeed.
    write_report_json_streamed(report.directory / "report.json", document, report.samples);
    return report.directory.filename().string();
}

bool ReportWorker::submit(Report report) {
    if (busy()) return false;
    pending_ = std::async(std::launch::async, write_report, std::move(report));
    return true;
}
std::optional<std::string> ReportWorker::poll() {
    if (!busy() || pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return std::nullopt;
    return drain();
}
std::optional<std::string> ReportWorker::drain() {
    if (!busy()) return std::nullopt;
    return pending_.get();
}
} // namespace eo
