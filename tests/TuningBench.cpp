#include "optimizer/AutotuningEngine.hpp"
#include "optimizer/Topology.hpp"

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
    constexpr int kTrials = 25;
    const auto temp = fs::temp_directory_path() /
        ("eo-tuning-bench-" + std::to_string(Clock::now().time_since_epoch().count()));
    fs::create_directories(temp);
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ec; fs::remove_all(path, ec); }
    } cleanup{temp};

    const std::string props = "# bench\nmax-threads=2\nview-distance=24\ntick-distance=8\nunknown=preserve\n";
    const auto props_file = temp / "server.properties";
    const auto backup_dir = temp / "backups";
    std::ofstream(props_file, std::ios::binary) << props;

    std::vector<double> hw_us, plan_us, apply_rb_ms;
    hw_us.reserve(kTrials);
    plan_us.reserve(kTrials);
    apply_rb_ms.reserve(kTrials);

    eo::RuntimeFingerprint fp;
    fp.endstone_version = "0.11.17"; fp.bedrock_version = "1.26.70.3"; fp.api_version = "0.11";
    eo::WorkloadContext wc;
    wc.sample_count = 20; wc.mean_mspt = 28.0; wc.mean_tps = 20.0; wc.players = 4; wc.observed_entities = 250;

    eo::AutotuningEngine engine;
    engine.set_profile(eo::TuningProfile::Balanced);
    auto cached_hw = eo::hardware_profile(temp);
    cached_hw["cpu"]["startup_affinity_logical"] = 12;

    for (int t = 0; t < kTrials; ++t) {
        const auto t0 = Clock::now();
        (void)eo::hardware_profile(temp);
        hw_us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());

        const auto t1 = Clock::now();
        const auto plan = engine.generate_plan(props, cached_hw, fp, wc);
        (void)engine.preview_plan(plan);
        plan_us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t1).count());

        const auto t2 = Clock::now();
        const auto ap = engine.apply_plan(plan, props_file, backup_dir, true, false);
        const auto rb = engine.rollback_last(props_file);
        apply_rb_ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t2).count());
        if (ap.status != eo::ApplyStatus::AppliedPendingRestart || rb.status != eo::ApplyStatus::Reverted) {
            std::cerr << "Benchmark apply/rollback invariant failed\n";
            return 1;
        }
    }

    nlohmann::json report = {
        {"schema_version", 1},
        {"measurement_category", "standalone_optimizer_component_microbenchmark"},
        {"note", "Measures Optimizer-owned hardware profiling, plan generation, and atomic config apply/rollback only; does NOT measure live Bedrock engine TPS/MSPT."},
        {"trials", kTrials},
        {"hardware_profile_median_us", pct(hw_us, 0.50)},
        {"hardware_profile_p95_us", pct(hw_us, 0.95)},
        {"plan_and_preview_median_us", pct(plan_us, 0.50)},
        {"plan_and_preview_p95_us", pct(plan_us, 0.95)},
        {"atomic_apply_and_rollback_median_ms", pct(apply_rb_ms, 0.50)},
        {"atomic_apply_and_rollback_p95_ms", pct(apply_rb_ms, 0.95)},
    };
    std::cout << report.dump(2) << '\n';
    return 0;
}
