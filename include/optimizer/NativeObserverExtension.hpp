#pragma once

#include "optimizer/CapabilityLayer.hpp"

#include <cstdint>
#include <string>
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
    std::uint64_t tick_observations = 0;
    std::uint64_t chunk_count_refreshes = 0;
    std::vector<DimensionSnapshot> dimensions;
};

// Native high-resolution thread CPU counter:
// - Windows x64: QueryThreadCycleTime(GetCurrentThread(), ...)
// - Linux x86-64: clock_gettime(CLOCK_THREAD_CPUTIME_ID, ...) (nanoseconds)
std::uint64_t current_thread_cpu_counter();
std::string_view current_thread_cpu_unit();

// First functional opt-in native extension registered via CapabilityLayer.
// Disabled by default (activated ONLY when EO_EXPERIMENTAL_EXTENSION=1 AND pinned host verified).
// Performs real server-thread boundary instrumentation using native OS counters and live
// Endstone SDK dimension/chunk/actor snapshots.
// Sets ONLY ExtensionCapabilityBit::StartupInstrumentation — NEVER EngineAcceleration.
const EngineExtensionInterface *native_observer_extension_descriptor(const RuntimeFingerprint &host);

// Called on the server thread to record a live boundary observation when active.
void native_observer_mark_enable();
bool native_observer_should_refresh_chunks();
void native_observer_record_sample(const std::vector<DimensionSnapshot> &dimensions,
                                   double overhead_us = 0.0,
                                   bool refreshed_chunks = false);
nlohmann::json native_observer_status_json();

} // namespace eo
