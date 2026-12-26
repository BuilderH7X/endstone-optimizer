#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace eo {

using Clock = std::chrono::steady_clock;
using Number = std::optional<double>;

struct Config {
    std::string profile = "safe";
    bool adaptive = false;
    bool enabled = true;
    bool telemetry = true;
    bool diagnostics = true;
    bool benchmark = false;
    bool debug = false;
    int interval = 20;
    int capacity = 3600;
    double slow_mspt = 50;
    double overhead_us = 1000;
    std::string level = "info";
    bool extended_resources = false;
    bool incidents = false;
    double spike_mspt = 100;
    int consecutive_slow = 3;
    int incident_cooldown = 30;
    bool entity_observation = false;
    bool entity_shadow = false;
    int entity_interval_seconds = 30;
    int entity_limit = 2048;

    // Optional Stage 2 add-on performance engine configuration (schema v3 additive).
    struct AddonOverrideConfig {
        bool profile_enabled = true;
        bool exclude_from_profiling = false;
        std::optional<std::string> policy_mode;
    };
    struct AddonConfig {
        bool enabled = true;
        std::string profiling_mode = "basic";
        bool metadata_cache = true;
        bool dependency_cache = true;
        bool adaptive_backoff = false;
        int sample_interval_ticks = 40;
        int max_history_snapshots = 32;
        double overhead_budget_us = 500.0;
        std::map<std::string, AddonOverrideConfig, std::less<>> overrides;
    } addon_engine;

    // Optional Stage 3 entity workload & governor configuration (schema v3 additive).
    struct EntityGovConfig {
        std::string mode = "monitoring";
        int entity_warning_threshold = 500;
        int region_density_threshold = 64;
        int region_size_chunks = 4;
        int max_tracked_regions = 256;
        int max_history = 60;
        int spatial_interval_seconds = 30;
        double collection_budget_us = 2500.0;
        int recovery_seconds = 30;
    } entity_governor;

    // Optional Stage 4 BDS performance autotuning configuration (schema v3 additive).
    struct AutotuneConfig {
        std::string mode = "advisory";
        std::string profile = "conservative";
        bool allow_gameplay_changes = false;
        int max_history = 32;
    } autotuning;

    // Optional Stage 5 native diagnostics & Optimizer-internal multicore config (schema v3 additive).
    struct NativeDiagConfig {
        bool enabled = true;
        int interval_seconds = 10;
        bool experimental_observer = false;
        int max_history = 60;
    } native_diagnostics;

    struct WorkersConfig {
        bool enabled = true;
        int max_workers = 0; // 0 = conservative hardware-aware default
        int max_queue = 64;
    } workers;

    // Optional Stage 6 Chunkize-derived world preparation configuration (schema v3 additive).
    struct WorldPrepConfig {
        bool enabled = true;
        bool auto_start = false;
        int max_areas = 4;
        double target_mspt = 35.0;
        double max_mspt = 45.0;
        double min_tps = 19.0;
        double cpu_limit_pct = 500.0;
        int disk_budget_mib = 512;
        int cell_chunks = 6;
        int edge_margin = 2;
        int settle_seconds = 3;
        int cell_timeout_seconds = 45;
        int max_retries = 2;
        bool pause_on_players = true;
        int resume_delay_seconds = 10;
        int max_history = 16;
    } world_preparation;

    static Config parse(const nlohmann::json &document);
    static Config load(const std::filesystem::path &file);
    static nlohmann::json defaults();
};

enum class Support { Supported, Partial, Unsupported, Unknown, Experimental };
std::string_view name(Support state);
Support runtime_support(std::string_view endstone, std::string_view bedrock,
                        std::string_view api, bool windows_x64);

struct Module {
    std::string_view id;
    std::string_view description;
    std::string_view version = "0.1.0";
    Support support = Support::Unsupported;
    bool active = false;
    std::string_view requirement = "Verified implementation and exact runtime";
};
inline constexpr Module modules[] = {
    {"entities", "Entity queries, collision and AI"}, {"scripting", "Script API and scheduling"},
    {"chunks", "Chunk and block processing"}, {"scheduler", "Tick workload scheduling"},
    {"memory", "Allocation and lifetime"}, {"network", "Broadcast and serialization"},
};

struct Sample {
    double uptime_s{};
    std::int64_t timestamp_ms{};
    Number tps, average_tps, mspt, average_mspt, tick_usage, average_tick_usage;
    std::size_t players{};
    Number cpu_time_s, resident_bytes;
    Number cpu_pct_one_core, cpu_pct_host, private_bytes, peak_resident_bytes, read_bytes, write_bytes;
    double sample_us{}, statistics_us{}, diagnostics_us{}, callback_us{};
};
struct Resources {
    Number cpu_time_s, resident_bytes, private_bytes, peak_resident_bytes, read_bytes, write_bytes;
};
Resources resources(bool extended = false);
Number reading(double value);
bool allowed(bool admin_action, bool operator_permission);
bool valid_command(const std::vector<std::string> &args);

class History {
public:
    explicit History(std::size_t capacity);
    Sample &push(Sample sample);
    const Sample *last() const;
    std::vector<Sample> copy() const;
    std::size_t size() const { return size_; }
    std::uint64_t dropped() const { return overwritten_; }
    std::size_t storage_bytes() const { return data_.capacity() * sizeof(Sample); }
private:
    std::vector<Sample> data_;
    std::size_t next_{}, size_{};
    std::uint64_t overwritten_{};
};

struct Benchmark {
    bool start(std::size_t capacity);
    bool append(const Sample &sample);
    std::optional<History> stop();
    bool active() const { return samples_.has_value(); }
    const History *samples() const { return samples_ ? &*samples_ : nullptr; }
private:
    std::optional<History> samples_;
};

struct Stats {
    std::size_t count{};
    Number mean, min, max, median, p95, p99;
};
Stats summarize(std::vector<Number> values);
class RateLimit {
public:
    std::optional<std::uint64_t> allow(std::string_view code, Clock::time_point now);
private:
    struct Entry { Clock::time_point next; std::uint64_t suppressed{}; };
    std::map<std::string, Entry, std::less<>> entries_;
};

struct Report {
    std::filesystem::path directory;
    nlohmann::json metadata;
    std::vector<Sample> samples;
    std::uint64_t dropped{};
    std::size_t history_bytes{};
    bool html{};
};
std::string write_report(Report report);

class ReportWorker {
public:
    bool submit(Report report);
    std::optional<std::string> poll();
    std::optional<std::string> drain();
    bool busy() const { return pending_.valid(); }
private:
    std::future<std::string> pending_;
};
} // namespace eo
