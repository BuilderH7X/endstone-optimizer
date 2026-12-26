#pragma once

#include "optimizer/CapabilityLayer.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace eo {

struct DimensionSnapshot {
    std::string name;
    std::size_t loaded_chunks = 0;
    std::size_t actors = 0;
};

struct ObserverTickRecord {
    std::uint64_t cpu_cycles_delta = 0;
    double wall_ms_delta = 0.0;
    double first_tick_readiness_ms = -1.0;
    double last_observer_overhead_us = 0.0;
    double last_observation_uptime_s = -1.0;
    std::uint64_t tick_observations = 0;
    std::uint64_t failed_observations = 0;
    std::uint64_t dropped_events = 0;
    std::uint64_t chunk_count_refreshes = 0;
    std::vector<DimensionSnapshot> dimensions;
};

// Native high-resolution thread CPU counter:
// - Windows x64: QueryThreadCycleTime(GetCurrentThread(), ...)
// - Linux x86-64: clock_gettime(CLOCK_THREAD_CPUTIME_ID, ...) (nanoseconds)
std::uint64_t current_thread_cpu_counter();
std::string_view current_thread_cpu_unit();

// Opt-in native boundary observer registered via fail-closed ExtensionRegistry.
// Disabled by default. Sets ONLY ExtensionCapabilityBit::StartupInstrumentation — NEVER EngineAcceleration.
const EngineExtensionInterface *native_observer_extension_descriptor(const RuntimeFingerprint &host);

void native_observer_mark_enable();
bool native_observer_should_refresh_chunks();
void native_observer_record_sample(const std::vector<DimensionSnapshot> &dimensions,
                                   double overhead_us = 0.0,
                                   bool refreshed_chunks = false,
                                   double uptime_s = -1.0);
void native_observer_record_failure(bool dropped = false);
nlohmann::json native_observer_status_json();

} // namespace eo
