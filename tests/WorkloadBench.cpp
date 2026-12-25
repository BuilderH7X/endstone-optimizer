#include "optimizer/WorkloadGovernor.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;

double pct(std::vector<double> v, double q) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const double idx = q * static_cast<double>(v.size() - 1);
    const auto lo = static_cast<std::size_t>(std::floor(idx));
    const auto hi = static_cast<std::size_t>(std::ceil(idx));
    return v[lo] + (v[hi] - v[lo]) * (idx - static_cast<double>(lo));
}

std::vector<eo::ActorSample> make_actors(std::size_t count) {
    std::vector<eo::ActorSample> out;
    out.reserve(count);
    static const char *kTypes[] = {
        "minecraft:cow", "minecraft:zombie", "minecraft:item", "minecraft:villager",
        "minecraft:arrow", "minecraft:minecart", "myaddon:custom_npc", "minecraft:sheep",
    };
    static const char *kDims[] = {"overworld", "nether", "the_end"};
    for (std::size_t i = 0; i < count; ++i) {
        eo::ActorSample a;
        a.runtime_id = static_cast<std::uint64_t>(i + 1);
        a.type = kTypes[i % 8];
        a.dimension = kDims[i % 3];
        a.x = static_cast<double>(static_cast<int>(i % 64) * 8 - 256);
        a.z = static_cast<double>(static_cast<int>((i / 64) % 64) * 8 - 256);
        a.speed_sq = (i % 5 == 0) ? 0.5 : 0.0;
        a.is_item = (i % 8 == 2);
        a.is_mob = (i % 8 != 2 && i % 8 != 4 && i % 8 != 5);
        a.valid = true;
        out.push_back(std::move(a));
    }
    return out;
}

nlohmann::json run_case(eo::GovernorMode mode, std::size_t entity_count, int trials) {
    const auto actors = make_actors(entity_count);
    std::vector<double> obs_us, assess_us;
    obs_us.reserve(static_cast<std::size_t>(trials));
    assess_us.reserve(static_cast<std::size_t>(trials));

    eo::EntityGovernor gov;
    eo::EntityGovernorConfig cfg;
    cfg.mode = mode;
    cfg.max_history = 60;
    gov.apply_config(cfg);

    eo::Sample s;
    s.mspt = 28.0; s.tps = 20.0; s.players = 4; s.cpu_pct_one_core = 35.0;
    for (int t = 0; t < trials; ++t) {
        s.uptime_s = static_cast<double>(t + 1) * 5.0;
        const auto t0 = Clock::now();
        (void)gov.observe(actors, actors.size(), s, 3, 50.0);
        obs_us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());

        const auto t1 = Clock::now();
        (void)gov.assess_workload();
        (void)gov.correlate();
        assess_us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t1).count());
    }
    return {
        {"mode", eo::name(mode)},
        {"entities", entity_count},
        {"trials", trials},
        {"observe_median_us", pct(obs_us, 0.50)},
        {"observe_p95_us", pct(obs_us, 0.95)},
        {"assess_and_correlate_median_us", pct(assess_us, 0.50)},
        {"assess_and_correlate_p95_us", pct(assess_us, 0.95)},
    };
}
} // namespace

int main() {
    nlohmann::json results = nlohmann::json::array();
    for (const auto mode : {eo::GovernorMode::Disabled, eo::GovernorMode::Monitoring,
                            eo::GovernorMode::Advisory, eo::GovernorMode::Adaptive}) {
        for (const std::size_t count : {100ULL, 500ULL, 2000ULL, 5000ULL}) {
            results.push_back(run_case(mode, count, 25));
        }
    }
    nlohmann::json report = {
        {"schema_version", 1},
        {"measurement_category", "standalone_optimizer_component_microbenchmark"},
        {"note", "Measures Optimizer-owned actor snapshot ingestion, spatial aggregation, correlation, and governor logic only; does NOT measure live Bedrock engine TPS/MSPT."},
        {"cases", std::move(results)},
    };
    std::cout << report.dump(2) << '\n';
    return 0;
}
