#include "optimizer/WorldPreparation.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <numeric>
#include <vector>

#include <nlohmann/json.hpp>

namespace {
using Clock = std::chrono::steady_clock;

nlohmann::json summarize(std::vector<double> samples) {
    std::sort(samples.begin(), samples.end());
    const double sum = std::accumulate(samples.begin(), samples.end(), 0.0);
    const auto p = [&](double q) {
        if (samples.empty()) return 0.0;
        const double idx = q * static_cast<double>(samples.size() - 1);
        return samples[static_cast<std::size_t>(idx)];
    };
    return {
        {"trials", samples.size()},
        {"mean_us", samples.empty() ? 0.0 : sum / static_cast<double>(samples.size())},
        {"median_us", p(0.5)},
        {"p95_us", p(0.95)},
        {"max_us", samples.empty() ? 0.0 : samples.back()},
    };
}
} // namespace

int main() {
    constexpr int kTrials = 25;
    eo::WorldPrepPlanSpec spec;
    spec.world = "bench-world";
    spec.seed = 123456789;
    spec.dimension = eo::PrepDimension::Overworld;
    spec.shape = eo::PrepShape::Circle;
    spec.center_chunk_x = 0;
    spec.center_chunk_z = 0;
    spec.radius_chunks = 64; // 129x129 bounding box (~16,641 chunks)
    spec.cell_chunks = 6;
    spec.edge_margin = 2;
    spec.max_areas = 4;
    spec.settle_seconds = 1;

    // 1. Spiral plan generation.
    std::vector<double> plan_us;
    plan_us.reserve(kTrials);
    eo::WorldPrepPlan last_plan;
    for (int i = 0; i < kTrials; ++i) {
        const auto t0 = Clock::now();
        last_plan = eo::build_world_prep_plan(spec);
        const auto t1 = Clock::now();
        plan_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
    }

    // 2. Atomic progress JSON save (write + flush + validate + atomic replace).
    const auto dir = std::filesystem::temp_directory_path() / "eo_worldprep_bench";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    eo::AtomicProgressStore store(dir / "world-preparation-progress.json");
    eo::ProgressRecord rec;
    rec.plan_hash = last_plan.plan_hash;
    rec.world = spec.world;
    rec.seed = spec.seed;
    rec.state = eo::PrepState::Running;
    rec.persistence_stage = eo::PersistenceStage::SaveRequested;
    rec.total_cells = last_plan.cells.size();
    rec.total_chunks = last_plan.total_chunks;
    std::vector<double> save_us;
    save_us.reserve(kTrials);
    for (int i = 0; i < kTrials; ++i) {
        rec.completed_cells = static_cast<std::uint64_t>(i);
        rec.completed_chunks = static_cast<std::uint64_t>(i) * 36;
        const auto t0 = Clock::now();
        store.save(rec);
        const auto t1 = Clock::now();
        save_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
    }

    // 3. PrepGovernor evaluation overhead (1,000 evals per trial).
    eo::PrepGovernor gov(1, 10, 35.0, 45.0, 19.0, 500.0);
    std::vector<double> gov_us;
    gov_us.reserve(kTrials);
    volatile int sink = 0;
    for (int i = 0; i < kTrials; ++i) {
        const auto t0 = Clock::now();
        for (int j = 0; j < 1000; ++j) {
            const double mspt = 20.0 + static_cast<double>(j % 30);
            sink = gov.evaluate({mspt, 20.0, 120.0, 0.5, false}).target_areas;
        }
        const auto t1 = Clock::now();
        gov_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count() / 1000.0);
    }

    // 4. Scheduler tick overhead (4 active slots, steady state, no I/O).
    eo::WorldPreparationManager mgr;
    mgr.set_storage_folder(dir);
    mgr.set_async_persistence(true);
    auto fast_spec = spec;
    fast_spec.radius_chunks = 16;
    const auto fast_plan = mgr.plan_operation(fast_spec);
    const std::uintmax_t plenty_disk = 20ULL * 1024ULL * 1024ULL * 1024ULL;
    auto noop = [](const std::string &) { return true; };
    std::vector<double> tick_us;
    tick_us.reserve(kTrials);
    auto now = Clock::now();
    mgr.start(fast_plan, fast_spec.world, fast_spec.seed, 0, plenty_disk, true, now);
    eo::WorldPrepTickInput tin;
    tin.active_world = fast_spec.world;
    tin.active_seed = fast_spec.seed;
    tin.mspt = 20.0;
    tin.tps = 20.0;
    tin.cpu_pct_one_core = 100.0;
    tin.available_memory_ratio = 0.5;
    tin.available_disk_bytes = plenty_disk;
    for (int i = 0; i < 12; ++i) {
        tin.now = now + std::chrono::seconds(i);
        mgr.tick(tin, noop);
    }
    for (int i = 0; i < kTrials; ++i) {
        tin.now = now + std::chrono::seconds(13 + (i % 5));
        const auto t0 = Clock::now();
        mgr.tick(tin, noop);
        const auto t1 = Clock::now();
        tick_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
    }
    mgr.cancel(noop, "bench done");

    // 5. Async progress enqueue overhead on main thread (vs sync ~6.7 ms save).
    eo::AsyncProgressWriter async_writer;
    async_writer.set_path(dir / "world-preparation-progress.json");
    std::vector<double> async_enqueue_us;
    async_enqueue_us.reserve(kTrials);
    for (int i = 0; i < kTrials; ++i) {
        rec.completed_cells = static_cast<std::uint64_t>(i);
        rec.completed_chunks = static_cast<std::uint64_t>(i) * 36;
        const auto t0 = Clock::now();
        async_writer.enqueue(rec);
        const auto t1 = Clock::now();
        async_enqueue_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
    }
    async_writer.flush();
    async_writer.stop();
    std::filesystem::remove_all(dir);

    nlohmann::json out = {
        {"benchmark", "optimizer-worldprep-bench"},
        {"plan_radius_chunks", spec.radius_chunks},
        {"plan_cells", last_plan.cells.size()},
        {"plan_chunks", last_plan.total_chunks},
        {"active_slots_during_tick_bench", 4},
        {"sink", static_cast<int>(sink)},
        {"plan_generation", summarize(std::move(plan_us))},
        {"atomic_progress_save_sync", summarize(std::move(save_us))},
        {"async_progress_enqueue_main_thread", summarize(std::move(async_enqueue_us))},
        {"governor_eval_per_call", summarize(std::move(gov_us))},
        {"scheduler_tick", summarize(std::move(tick_us))},
    };
    std::cout << out.dump(2) << '\n';
    return 0;
}
