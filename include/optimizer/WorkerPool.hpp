#pragma once

#include "optimizer/WorkloadGovernor.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <queue>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

namespace eo {

enum class TaskPriority : std::uint8_t {
    High = 0,
    Normal = 1,
    Low = 2,
};

enum class SubmitStatus : std::uint8_t {
    Queued,
    RanSynchronously,
    QueueFull,
    Stopped,
    Cancelled,
};

class CancelToken {
public:
    CancelToken() : flag_(std::make_shared<std::atomic<bool>>(false)) {}
    void cancel() { flag_->store(true, std::memory_order_release); }
    bool is_cancelled() const { return flag_->load(std::memory_order_acquire); }
private:
    std::shared_ptr<std::atomic<bool>> flag_;
};

// Conservative hardware-aware CPU budget reserving cores for BDS and the OS.
std::size_t recommended_worker_count(const nlohmann::json &cpu_topology_json);

struct WorkerPoolStats {
    bool enabled = false;
    bool running = false;
    std::size_t worker_count = 0;
    std::size_t max_queue_size = 0;
    std::size_t queue_depth = 0;
    std::size_t peak_queue_depth = 0;
    std::size_t active_workers = 0;
    std::uint64_t submitted = 0;
    std::uint64_t completed = 0;
    std::uint64_t failed = 0;
    std::uint64_t cancelled = 0;
    std::uint64_t rejected = 0;
    std::uint64_t sync_fallbacks = 0;
    double last_task_us = 0.0;
};

// Bounded priority worker pool strictly for Optimizer-owned, immutable-data workloads.
// NEVER accesses Endstone API objects. Falls back synchronously when disabled or worker_count == 0.
class WorkerPool {
public:
    static constexpr std::size_t kHardMaxWorkers = 8;
    static constexpr std::size_t kMinQueueSize = 8;
    static constexpr std::size_t kMaxQueueSize = 512;

    WorkerPool() = default;
    WorkerPool(const WorkerPool &) = delete;
    WorkerPool &operator=(const WorkerPool &) = delete;
    ~WorkerPool();

    void start(std::size_t worker_count, std::size_t max_queue_size = 64, bool enabled = true);
    void shutdown(bool cancel_queued = false);

    SubmitStatus submit(std::function<void()> task,
                        TaskPriority priority = TaskPriority::Normal,
                        CancelToken token = {});

    bool is_running() const;
    bool is_enabled() const;
    std::size_t worker_count() const;
    WorkerPoolStats stats() const;
    nlohmann::json status_json() const;

private:
    struct QueueItem {
        TaskPriority priority = TaskPriority::Normal;
        std::uint64_t seq = 0;
        CancelToken token;
        std::function<void()> fn;
        bool operator<(const QueueItem &other) const {
            if (priority != other.priority) return static_cast<int>(priority) > static_cast<int>(other.priority);
            return seq > other.seq;
        }
    };

    void worker_loop();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable drained_cv_;
    std::priority_queue<QueueItem> queue_;
    std::vector<std::thread> workers_;
    bool enabled_ = false;
    bool running_ = false;
    bool stopping_ = false;
    std::size_t max_queue_size_ = 64;
    std::size_t peak_queue_depth_ = 0;
    std::size_t active_workers_ = 0;
    std::uint64_t next_seq_ = 1;
    std::uint64_t submitted_ = 0;
    std::uint64_t completed_ = 0;
    std::uint64_t failed_ = 0;
    std::uint64_t cancelled_ = 0;
    std::uint64_t rejected_ = 0;
    std::uint64_t sync_fallbacks_ = 0;
    double last_task_us_ = 0.0;
};

// Parallel Optimizer-owned workload #1: FIPS 180-4 SHA-256 hashing over independent files.
// Runs sequentially if fewer than 4 files or pool is disabled/stopped.
std::vector<std::optional<std::string>> parallel_hash_files(
    WorkerPool &pool,
    std::span<const std::filesystem::path> paths);

// Parallel Optimizer-owned workload #2: deterministic lock-free partitioned actor aggregation
// over immutable owned ActorSample data (zero Endstone API access).
// Runs sequentially if fewer than 2048 actors or pool is disabled/stopped.
struct ActorAggregateResult {
    std::size_t observed_count = 0;
    std::size_t invalid_skipped = 0;
    std::size_t moving_count = 0;
    std::size_t player_count = 0;
    std::map<std::string, std::size_t> by_category;
    std::map<std::string, std::size_t> by_dimension;
    std::unordered_map<RegionKey, std::size_t, RegionKeyHash> regions;
    bool used_parallel = false;
    std::size_t partitions = 1;
};

ActorAggregateResult parallel_analyze_actor_snapshot(
    WorkerPool &pool,
    std::span<const ActorSample> actors,
    int region_size_chunks = 4);

} // namespace eo
