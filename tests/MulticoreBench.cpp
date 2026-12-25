#include "optimizer/NativeDiagnostics.hpp"
#include "optimizer/WorkerPool.hpp"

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
} // namespace

int main() {
    constexpr int kTrials = 10;
    const auto temp = fs::temp_directory_path() /
        ("eo-multicore-bench-" + std::to_string(Clock::now().time_since_epoch().count()));
    fs::create_directories(temp);
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ec; fs::remove_all(path, ec); }
    } cleanup{temp};

    // 32 x 512 KiB temp files for pure C++20 FIPS 180-4 SHA-256 parallel scaling benchmark
    std::vector<fs::path> files;
    files.reserve(32);
    const std::string payload(512 * 1024, 'x');
    for (int i = 0; i < 32; ++i) {
        auto p = temp / ("blob_" + std::to_string(i) + ".bin");
        std::string copy = payload;
        copy[0] = static_cast<char>('A' + (i % 26));
        std::ofstream(p, std::ios::binary) << copy;
        files.push_back(std::move(p));
    }

    // 20,000 synthetic actors for partitioned aggregation scaling benchmark
    std::vector<eo::ActorSample> actors;
    actors.reserve(20000);
    for (int i = 0; i < 20000; ++i) {
        actors.push_back({static_cast<std::uint64_t>(i + 1),
                          (i % 3 == 0) ? "minecraft:zombie" : (i % 3 == 1 ? "minecraft:cow" : "custom:mob"),
                          (i % 2 == 0) ? "overworld" : "nether",
                          static_cast<double>((i % 256) * 4 - 512),
                          static_cast<double>(((i / 256) % 256) * 4 - 512),
                          (i % 4 == 0) ? 0.5 : 0.0, false, false, true, true});
    }

    eo::WorkerPool seq_pool;
    seq_pool.start(0, 64, false);
    const auto baseline_hashes = eo::parallel_hash_files(seq_pool, files);
    const auto baseline_actors = eo::parallel_analyze_actor_snapshot(seq_pool, actors, 4);

    nlohmann::json hash_scaling = nlohmann::json::array();
    nlohmann::json actor_scaling = nlohmann::json::array();
    double hash_seq_med = 0.0, actor_seq_med = 0.0;
    bool all_parity = true;

    for (const std::size_t w : {0ULL, 1ULL, 2ULL, 3ULL, 4ULL}) {
        eo::WorkerPool pool;
        pool.start(w, 64, w > 0);
        std::vector<double> h_ms, a_ms;
        for (int t = 0; t < kTrials; ++t) {
            const auto t0 = Clock::now();
            const auto h = eo::parallel_hash_files(pool, files);
            h_ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
            if (h != baseline_hashes) all_parity = false;

            const auto t1 = Clock::now();
            const auto a = eo::parallel_analyze_actor_snapshot(pool, actors, 4);
            a_ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t1).count());
            if (a.observed_count != baseline_actors.observed_count || a.regions != baseline_actors.regions)
                all_parity = false;
        }
        pool.shutdown(false);
        const double hm = pct(h_ms, 0.50);
        const double am = pct(a_ms, 0.50);
        if (w == 0) { hash_seq_med = hm; actor_seq_med = am; }
        const double h_speed = hm > 0.0 ? hash_seq_med / hm : 0.0;
        const double a_speed = am > 0.0 ? actor_seq_med / am : 0.0;
        const double eff_div = w > 0 ? static_cast<double>(w) : 1.0;
        hash_scaling.push_back({{"workers", w}, {"median_ms", hm}, {"p95_ms", pct(h_ms, 0.95)},
                                {"speedup_x", h_speed}, {"scaling_efficiency", w > 0 ? h_speed / eff_div : 1.0}});
        actor_scaling.push_back({{"workers", w}, {"median_ms", am}, {"p95_ms", pct(a_ms, 0.95)},
                                 {"speedup_x", a_speed}, {"scaling_efficiency", w > 0 ? a_speed / eff_div : 1.0}});
    }

    // Native diagnostics overhead
    std::vector<double> diag_us;
    for (int t = 0; t < 25; ++t) {
        const auto s = eo::collect_process_diagnostics(static_cast<double>(t));
        diag_us.push_back(s.collection_us);
    }

    nlohmann::json report = {
        {"schema_version", 1},
        {"measurement_category", "standalone_optimizer_internal_multicore_benchmark"},
        {"bedrock_engine_multithreading", false},
        {"trials", kTrials},
        {"parity_verified", all_parity},
        {"parallel_hash_files_32x512kib", std::move(hash_scaling)},
        {"parallel_actor_snapshot_20000", std::move(actor_scaling)},
        {"native_diagnostics_collect_median_us", pct(diag_us, 0.50)},
        {"native_diagnostics_collect_p95_us", pct(diag_us, 0.95)},
    };
    std::cout << report.dump(2) << '\n';
    return all_parity ? 0 : 1;
}
