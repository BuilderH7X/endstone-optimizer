#include "optimizer/AddonEngine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

double pct(std::vector<double> v, double q) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const double idx = q * static_cast<double>(v.size() - 1);
    const auto lo = static_cast<std::size_t>(std::floor(idx));
    const auto hi = static_cast<std::size_t>(std::ceil(idx));
    return v[lo] + (v[hi] - v[lo]) * (idx - static_cast<double>(lo));
}

nlohmann::json bench_profiler_mode(eo::ProfilingMode mode, int trials, int ops_per_trial) {
    std::vector<std::string> ids;
    ids.reserve(32);
    for (int i = 0; i < 32; ++i) ids.push_back("addon_" + std::to_string(i));

    std::vector<double> total_ms;
    total_ms.reserve(static_cast<std::size_t>(trials));
    for (int t = 0; t < trials; ++t) {
        eo::AddonProfiler prof(mode, 4, 500.0);
        if (mode == eo::ProfilingMode::Adaptive) {
            prof.set_adaptive_backoff(true);
            for (int p = 0; p < 3; ++p) prof.observe_pressure(60.0, 50.0, 100.0); // engage 2x stride
        }
        // Warmup registration outside steady-state timing where applicable
        if (mode != eo::ProfilingMode::Off) {
            for (const auto &id : ids) prof.record(id, "event_tick", 10.0, true, false);
        }
        const auto start = Clock::now();
        for (int i = 0; i < ops_per_trial; ++i) {
            prof.record(ids[static_cast<std::size_t>(i & 31)], "event_tick",
                        static_cast<double>((i & 127) + 1), true, false);
        }
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        total_ms.push_back(ms);
    }
    const double med_ms = pct(total_ms, 0.50);
    const double p95_ms = pct(total_ms, 0.95);
    return {
        {"mode", eo::name(mode)},
        {"trials", trials},
        {"ops_per_trial", ops_per_trial},
        {"median_ms", med_ms},
        {"p95_ms", p95_ms},
        {"median_ns_per_op", (med_ms * 1e6) / static_cast<double>(ops_per_trial)},
        {"p95_ns_per_op", (p95_ms * 1e6) / static_cast<double>(ops_per_trial)},
    };
}

nlohmann::json bench_metadata_cache(const fs::path &root, int pack_count, int trials) {
    const auto bp = root / "behavior_packs";
    fs::create_directories(bp);
    std::vector<eo::PluginSnapshot> plugins;
    for (int i = 0; i < pack_count; ++i) {
        const auto dir = bp / ("pack_" + std::to_string(i));
        fs::create_directories(dir);
        char uuid[40];
        std::snprintf(uuid, sizeof(uuid), "00000000-0000-0000-0000-%012d", i);
        nlohmann::json doc = {
            {"format_version", 2},
            {"header", {{"name", "Bench Pack " + std::to_string(i)}, {"uuid", uuid}, {"version", {1, 0, 0}}}},
            {"modules", {{{"type", "script"}, {"entry", "scripts/main.js"}}}},
            {"dependencies", {{{"module_name", "@minecraft/server"}, {"version", "2.11.0"}}}},
        };
        if (i > 0) {
            char prev_uuid[40];
            std::snprintf(prev_uuid, sizeof(prev_uuid), "00000000-0000-0000-0000-%012d", i - 1);
            doc["dependencies"].push_back({{"uuid", prev_uuid}, {"version", {1, 0, 0}}});
        }
        std::ofstream(dir / "manifest.json") << doc.dump(2);
    }

    eo::MetadataCache uncached(512);
    uncached.set_enabled(false, false);
    eo::MetadataCache cached(512);
    cached.set_enabled(true, true);

    // Exact parity check first
    const auto packs_u = uncached.scan_packs(root);
    const auto packs_c = cached.scan_packs(root);
    const auto audit_u = uncached.audit_cached(plugins, packs_u, "0.11", "2.11.0");
    const auto audit_c = cached.audit_cached(plugins, packs_c, "0.11", "2.11.0");
    const bool parity_ok = (audit_u == audit_c);

    std::vector<double> u_ms, c_ms;
    u_ms.reserve(static_cast<std::size_t>(trials));
    c_ms.reserve(static_cast<std::size_t>(trials));
    for (int t = 0; t < trials; ++t) {
        const auto t0 = Clock::now();
        const auto pu = uncached.scan_packs(root);
        (void)uncached.audit_cached(plugins, pu, "0.11", "2.11.0");
        u_ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());

        const auto t1 = Clock::now();
        const auto pc = cached.scan_packs(root);
        (void)cached.audit_cached(plugins, pc, "0.11", "2.11.0");
        c_ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t1).count());
    }
    const double u_med = pct(u_ms, 0.50);
    const double c_med = pct(c_ms, 0.50);
    const auto mstats = cached.metadata_stats();
    const auto dstats = cached.dependency_stats();
    return {
        {"packs", pack_count},
        {"trials", trials},
        {"parity_verified", parity_ok},
        {"uncached_median_ms", u_med},
        {"uncached_p95_ms", pct(u_ms, 0.95)},
        {"cached_median_ms", c_med},
        {"cached_p95_ms", pct(c_ms, 0.95)},
        {"speedup_x", c_med > 0.0 ? (u_med / c_med) : 0.0},
        {"metadata_cache_hits", mstats.hits},
        {"metadata_cache_misses", mstats.misses},
        {"dependency_cache_hits", dstats.hits},
        {"dependency_cache_misses", dstats.misses},
    };
}
} // namespace

int main() {
    const auto temp = fs::temp_directory_path() /
        ("eo-addon-bench-" + std::to_string(Clock::now().time_since_epoch().count()));
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ec; fs::remove_all(path, ec); }
    } cleanup{temp};

    nlohmann::json report = {
        {"schema_version", 1},
        {"measurement_category", "standalone_optimizer_component_microbenchmark"},
        {"note", "Measures Optimizer-owned profiling and cache overhead only; does NOT measure Bedrock engine speed."},
        {"profiler_overhead", {
            bench_profiler_mode(eo::ProfilingMode::Off, 10, 100000),
            bench_profiler_mode(eo::ProfilingMode::Basic, 10, 100000),
            bench_profiler_mode(eo::ProfilingMode::Detailed, 10, 100000),
            bench_profiler_mode(eo::ProfilingMode::Adaptive, 10, 100000),
        }},
        {"metadata_and_dependency_cache", bench_metadata_cache(temp, 64, 25)},
    };
    std::cout << report.dump(2) << '\n';
    return report["metadata_and_dependency_cache"]["parity_verified"].get<bool>() ? 0 : 1;
}
