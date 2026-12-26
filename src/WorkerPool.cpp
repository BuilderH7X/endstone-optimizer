#include "optimizer/WorkerPool.hpp"
#include "optimizer/CapabilityLayer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>

namespace eo {

namespace {
using SteadyClock = std::chrono::steady_clock;

ActorAggregateResult aggregate_partition(std::span<const ActorSample> slice, int region_size_chunks) {
    ActorAggregateResult out;
    for (const auto &a : slice) {
        if (!a.valid || !std::isfinite(a.x) || !std::isfinite(a.z) ||
            std::abs(a.x) > 32'000'000.0 || std::abs(a.z) > 32'000'000.0) {
            ++out.invalid_skipped;
            continue;
        }
        ++out.observed_count;
        if (a.speed_sq > 1e-4) ++out.moving_count;
        const auto cls = classify_entity(a.type, a.is_player, a.is_item, a.is_mob);
        if (cls.category == EntityCategory::Player) ++out.player_count;
        ++out.by_category[std::string(name(cls.category))];
        const std::string dim = a.dimension.empty() ? std::string("unknown") : a.dimension;
        ++out.by_dimension[dim];
        ++out.regions[RegionKey{dim, region_coord(a.x, region_size_chunks), region_coord(a.z, region_size_chunks)}];
    }
    return out;
}

void merge_aggregate(ActorAggregateResult &dst, const ActorAggregateResult &src) {
    dst.observed_count += src.observed_count;
    dst.invalid_skipped += src.invalid_skipped;
    dst.moving_count += src.moving_count;
    dst.player_count += src.player_count;
    for (const auto &[k, v] : src.by_category) dst.by_category[k] += v;
    for (const auto &[k, v] : src.by_dimension) dst.by_dimension[k] += v;
    for (const auto &[k, v] : src.regions) dst.regions[k] += v;
}
} // namespace

std::size_t recommended_worker_count(const nlohmann::json &cpu_topology_json) {
    unsigned logical = 0;
    auto read_count = [&](const char *key) -> unsigned {
        if (!cpu_topology_json.contains(key)) return 0;
        const auto &v = cpu_topology_json[key];
        if (v.is_number_unsigned()) return v.get<unsigned>();
        if (v.is_number_integer()) {
            const auto s = v.get<std::int64_t>();
            return s > 0 ? static_cast<unsigned>(s) : 0U;
        }
        return 0;
    };
    if (cpu_topology_json.is_object()) {
        logical = read_count("startup_affinity_logical");
        if (logical == 0) logical = read_count("os_online_logical");
    }
    if (logical <= 4) return 1;
    if (logical <= 8) return 2;
    if (logical <= 16) return 3;
    return 4;
}

WorkerPool::~WorkerPool() {
    shutdown(true);
}

void WorkerPool::start(std::size_t worker_count, std::size_t max_queue_size, bool enabled) {
    shutdown(true);
    std::lock_guard lock(mutex_);
    enabled_ = enabled;
    max_queue_size_ = std::clamp(max_queue_size, kMinQueueSize, kMaxQueueSize);
    stopping_ = false;
    peak_queue_depth_ = 0;
    active_workers_ = 0;
    submitted_ = completed_ = failed_ = cancelled_ = rejected_ = sync_fallbacks_ = 0;
    last_task_us_ = 0.0;

    const std::size_t count = enabled ? std::min(worker_count, kHardMaxWorkers) : 0;
    if (count == 0) {
        running_ = false;
        return;
    }
    running_ = true;
    workers_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        workers_.emplace_back([this] { worker_loop(); });
    }
}

void WorkerPool::shutdown(bool cancel_queued) {
    std::vector<std::thread> to_join;
    {
        std::lock_guard lock(mutex_);
        if (!running_ && workers_.empty()) {
            enabled_ = false;
            return;
        }
        stopping_ = true;
        if (cancel_queued) {
            while (!queue_.empty()) {
                queue_.pop();
                ++cancelled_;
            }
        }
        to_join = std::move(workers_);
        running_ = false;
        enabled_ = false;
    }
    cv_.notify_all();
    for (auto &t : to_join) {
        if (t.joinable()) t.join();
    }
}

void WorkerPool::worker_loop() {
    for (;;) {
        QueueItem item;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_ && queue_.empty()) return;
            item = std::move(const_cast<QueueItem &>(queue_.top()));
            queue_.pop();
            ++active_workers_;
        }

        if (item.token.is_cancelled()) {
            std::lock_guard lock(mutex_);
            ++cancelled_;
            --active_workers_;
            if (queue_.empty() && active_workers_ == 0) drained_cv_.notify_all();
            continue;
        }

        const auto t0 = SteadyClock::now();
        bool failed = false;
        try {
            if (item.fn) item.fn();
        } catch (...) {
            failed = true;
        }
        const double elapsed = std::chrono::duration<double, std::micro>(SteadyClock::now() - t0).count();

        {
            std::lock_guard lock(mutex_);
            if (failed) ++failed_;
            else ++completed_;
            last_task_us_ = elapsed;
            --active_workers_;
            if (queue_.empty() && active_workers_ == 0) drained_cv_.notify_all();
        }
    }
}

SubmitStatus WorkerPool::submit(std::function<void()> task, TaskPriority priority, CancelToken token) {
    if (!task) return SubmitStatus::Cancelled;
    if (token.is_cancelled()) {
        std::lock_guard lock(mutex_);
        ++cancelled_;
        return SubmitStatus::Cancelled;
    }

    bool run_sync = false;
    {
        std::lock_guard lock(mutex_);
        ++submitted_;
        if (!enabled_ || !running_ || stopping_) {
            if (stopping_) return SubmitStatus::Stopped;
            ++sync_fallbacks_;
            run_sync = true;
        } else if (queue_.size() >= max_queue_size_) {
            ++rejected_;
            return SubmitStatus::QueueFull;
        } else {
            queue_.push(QueueItem{priority, next_seq_++, std::move(token), std::move(task)});
            peak_queue_depth_ = std::max(peak_queue_depth_, queue_.size());
        }
    }

    if (run_sync) {
        const auto t0 = SteadyClock::now();
        bool failed = false;
        try {
            task();
        } catch (...) {
            failed = true;
        }
        const double elapsed = std::chrono::duration<double, std::micro>(SteadyClock::now() - t0).count();
        std::lock_guard lock(mutex_);
        if (failed) ++failed_;
        else ++completed_;
        last_task_us_ = elapsed;
        return SubmitStatus::RanSynchronously;
    }

    cv_.notify_one();
    return SubmitStatus::Queued;
}

bool WorkerPool::is_running() const {
    std::lock_guard lock(mutex_);
    return running_;
}

bool WorkerPool::is_enabled() const {
    std::lock_guard lock(mutex_);
    return enabled_;
}

std::size_t WorkerPool::worker_count() const {
    std::lock_guard lock(mutex_);
    return workers_.size();
}

WorkerPoolStats WorkerPool::stats() const {
    std::lock_guard lock(mutex_);
    return {
        enabled_, running_, workers_.size(), max_queue_size_, queue_.size(), peak_queue_depth_,
        active_workers_, submitted_, completed_, failed_, cancelled_, rejected_, sync_fallbacks_, last_task_us_,
    };
}

nlohmann::json WorkerPool::status_json() const {
    const auto st = stats();
    return {
        {"schema_version", 1},
        {"scope", "optimizer_internal_only"},
        {"bedrock_engine_multithreading", false},
        {"enabled", st.enabled},
        {"running", st.running},
        {"worker_count", st.worker_count},
        {"max_queue_size", st.max_queue_size},
        {"queue_depth", st.queue_depth},
        {"peak_queue_depth", st.peak_queue_depth},
        {"active_workers", st.active_workers},
        {"submitted", st.submitted},
        {"completed", st.completed},
        {"failed", st.failed},
        {"cancelled", st.cancelled},
        {"rejected", st.rejected},
        {"sync_fallbacks", st.sync_fallbacks},
        {"last_task_us", st.last_task_us},
    };
}

std::vector<std::optional<std::string>> parallel_hash_files(
    WorkerPool &pool,
    std::span<const std::filesystem::path> paths) {
    std::vector<std::optional<std::string>> results(paths.size());
    if (paths.size() < 4 || !pool.is_running() || pool.worker_count() <= 1) {
        for (std::size_t i = 0; i < paths.size(); ++i) {
            results[i] = sha256_file_hex(paths[i]);
        }
        return results;
    }

    const std::size_t workers = std::min(pool.worker_count(), paths.size());
    std::atomic<std::size_t> next_index{0};
    std::vector<std::promise<void>> done(workers - 1);
    std::vector<std::future<void>> futs;
    futs.reserve(workers - 1);

    auto work = [&] {
        for (;;) {
            const std::size_t i = next_index.fetch_add(1, std::memory_order_relaxed);
            if (i >= paths.size()) break;
            results[i] = sha256_file_hex(paths[i]);
        }
    };

    for (std::size_t w = 0; w < workers - 1; ++w) {
        futs.push_back(done[w].get_future());
        const auto st = pool.submit([&work, p = &done[w]] {
            work();
            p->set_value();
        }, TaskPriority::High);
        if (st != SubmitStatus::Queued) {
            // Queue full/stopped fallback: fulfill inline.
            if (st != SubmitStatus::RanSynchronously) done[w].set_value();
        }
    }
    work();
    for (auto &f : futs) f.wait();
    return results;
}

ActorAggregateResult parallel_analyze_actor_snapshot(
    WorkerPool &pool,
    std::span<const ActorSample> actors,
    int region_size_chunks) {
    if (actors.size() < 2048 || !pool.is_running() || pool.worker_count() <= 1) {
        return aggregate_partition(actors, region_size_chunks);
    }

    const std::size_t parts = std::min<std::size_t>(pool.worker_count(), 8);
    const std::size_t chunk = (actors.size() + parts - 1) / parts;
    std::vector<ActorAggregateResult> partial(parts);
    std::vector<std::promise<void>> done(parts - 1);
    std::vector<std::future<void>> futs;
    futs.reserve(parts - 1);

    for (std::size_t p = 1; p < parts; ++p) {
        const std::size_t begin = std::min(p * chunk, actors.size());
        const std::size_t end = std::min(begin + chunk, actors.size());
        auto slice = actors.subspan(begin, end - begin);
        futs.push_back(done[p - 1].get_future());
        const auto st = pool.submit([&, p, slice, pr = &done[p - 1]] {
            partial[p] = aggregate_partition(slice, region_size_chunks);
            pr->set_value();
        }, TaskPriority::High);
        if (st != SubmitStatus::Queued && st != SubmitStatus::RanSynchronously) {
            partial[p] = aggregate_partition(slice, region_size_chunks);
            done[p - 1].set_value();
        }
    }

    partial[0] = aggregate_partition(actors.subspan(0, std::min(chunk, actors.size())), region_size_chunks);
    for (auto &f : futs) f.wait();

    ActorAggregateResult merged = std::move(partial[0]);
    for (std::size_t p = 1; p < parts; ++p) merge_aggregate(merged, partial[p]);
    merged.used_parallel = true;
    merged.partitions = parts;
    return merged;
}

} // namespace eo
