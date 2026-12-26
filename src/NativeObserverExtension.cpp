#include "optimizer/NativeObserverExtension.hpp"

#include <chrono>
#include <mutex>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace eo {
namespace {

using SteadyClock = std::chrono::steady_clock;

struct ObserverState {
    std::mutex mutex;
    bool active = false;
    bool has_enable_time = false;
    bool has_first_tick = false;
    bool has_prev = false;
    SteadyClock::time_point enable_time{};
    SteadyClock::time_point prev_wall{};
    std::uint64_t prev_cpu = 0;
    ObserverTickRecord last{};
    std::string matched_profile;
    std::string runtime_sha256;
};

ObserverState &state() {
    static ObserverState instance;
    return instance;
}

bool observer_init(const RuntimeFingerprint &host) {
    auto &s = state();
    std::lock_guard lock(s.mutex);
    if (s.active) return false;
    s.active = true;
    s.has_first_tick = false;
    s.has_prev = false;
    s.last = {};
    s.matched_profile = host.matched_profile;
    s.runtime_sha256 = host.runtime_module_sha256.value_or("");
    if (!s.has_enable_time) {
        s.enable_time = SteadyClock::now();
        s.has_enable_time = true;
    }
    return true;
}

void observer_shutdown() {
    auto &s = state();
    std::lock_guard lock(s.mutex);
    s.active = false;
    s.has_prev = false;
}

std::string observer_status_str() {
    return native_observer_status_json().dump();
}

} // namespace

std::uint64_t current_thread_cpu_counter() {
#ifdef _WIN32
    ULONG64 cycles = 0;
    if (QueryThreadCycleTime(GetCurrentThread(), &cycles) != FALSE) {
        return static_cast<std::uint64_t>(cycles);
    }
    return 0;
#else
    struct timespec ts {};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0) {
        return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ULL +
               static_cast<std::uint64_t>(ts.tv_nsec);
    }
    return 0;
#endif
}

std::string_view current_thread_cpu_unit() {
#ifdef _WIN32
    return "cpu_cycles";
#else
    return "thread_cpu_ns";
#endif
}

const EngineExtensionInterface *native_observer_extension_descriptor(const RuntimeFingerprint &host) {
    static std::mutex desc_mutex;
    static std::string required_endstone;
    static std::string required_bds_sha256;
    static std::string required_runtime_sha256;
    static EngineExtensionInterface descriptor{};

    std::lock_guard lock(desc_mutex);
    required_endstone = host.endstone_version;
    required_bds_sha256 = host.executable_sha256.value_or("");
    required_runtime_sha256 = host.runtime_module_sha256.value_or("");

    descriptor.abi_version = kExtensionAbiVersion;
    descriptor.id = "eo_native_boundary_observer";
    descriptor.version = "0.2.0";
    descriptor.required_endstone = required_endstone.c_str();
    descriptor.required_bds_sha256 = required_bds_sha256.c_str();
    descriptor.required_runtime_sha256 = required_runtime_sha256.empty() ? nullptr : required_runtime_sha256.c_str();
    descriptor.capabilities_mask = static_cast<std::uint64_t>(ExtensionCapabilityBit::StartupInstrumentation);
    descriptor.init = &observer_init;
    descriptor.shutdown = &observer_shutdown;
    descriptor.status_json = &observer_status_str;
    return &descriptor;
}

void native_observer_mark_enable() {
    auto &s = state();
    std::lock_guard lock(s.mutex);
    s.enable_time = SteadyClock::now();
    s.has_enable_time = true;
}

bool native_observer_should_refresh_chunks() {
    auto &s = state();
    std::lock_guard lock(s.mutex);
    if (!s.active) return false;
    return (s.last.tick_observations % 10ULL) == 0ULL;
}

void native_observer_record_sample(const std::vector<DimensionSnapshot> &dimensions,
                                   double overhead_us,
                                   bool refreshed_chunks,
                                   double uptime_s) {
    const auto now_wall = SteadyClock::now();
    const auto now_cpu = current_thread_cpu_counter();

    auto &s = state();
    std::lock_guard lock(s.mutex);
    if (!s.active) return;

    if (!s.has_first_tick && s.has_enable_time) {
        s.last.first_tick_readiness_ms =
            std::chrono::duration<double, std::milli>(now_wall - s.enable_time).count();
        s.has_first_tick = true;
    }
    if (s.has_prev) {
        s.last.cpu_cycles_delta = now_cpu >= s.prev_cpu ? (now_cpu - s.prev_cpu) : 0;
        s.last.wall_ms_delta = std::chrono::duration<double, std::milli>(now_wall - s.prev_wall).count();
    }
    s.prev_cpu = now_cpu;
    s.prev_wall = now_wall;
    s.has_prev = true;
    s.last.last_observer_overhead_us = overhead_us;
    if (uptime_s >= 0.0) s.last.last_observation_uptime_s = uptime_s;
    if (refreshed_chunks) ++s.last.chunk_count_refreshes;
    ++s.last.tick_observations;
    s.last.dimensions = dimensions;
}

void native_observer_record_failure(bool dropped) {
    auto &s = state();
    std::lock_guard lock(s.mutex);
    if (dropped) ++s.last.dropped_events;
    else ++s.last.failed_observations;
}

nlohmann::json native_observer_status_json() {
    auto &s = state();
    std::lock_guard lock(s.mutex);
    nlohmann::json dims = nlohmann::json::array();
    for (const auto &d : s.last.dimensions) {
        dims.push_back({{"name", d.name}, {"loaded_chunks", d.loaded_chunks}, {"actors", d.actors}});
    }
    return {
        {"id", "eo_native_boundary_observer"},
        {"version", "0.2.0"},
        {"active", s.active},
        {"counter_unit", current_thread_cpu_unit()},
        {"tick_observations", s.last.tick_observations},
        {"failed_observations", s.last.failed_observations},
        {"dropped_events", s.last.dropped_events},
        {"chunk_count_refreshes", s.last.chunk_count_refreshes},
        {"last_observer_overhead_us", s.last.last_observer_overhead_us},
        {"last_observation_uptime_s",
         s.last.last_observation_uptime_s >= 0.0 ? nlohmann::json(s.last.last_observation_uptime_s) : nlohmann::json(nullptr)},
        {"last_thread_cpu_delta", s.last.cpu_cycles_delta},
        {"last_wall_ms_delta", s.last.wall_ms_delta},
        {"first_tick_readiness_ms",
         s.last.first_tick_readiness_ms >= 0.0 ? nlohmann::json(s.last.first_tick_readiness_ms) : nlohmann::json(nullptr)},
        {"matched_profile", s.matched_profile.empty() ? nlohmann::json(nullptr) : nlohmann::json(s.matched_profile)},
        {"runtime_module_sha256", s.runtime_sha256.empty() ? nlohmann::json(nullptr) : nlohmann::json(s.runtime_sha256)},
        {"dimensions", std::move(dims)},
        {"engine_acceleration", false},
        {"note", "Boundary observer only (not a third-party callback profiler or engine acceleration)."},
    };
}

} // namespace eo
