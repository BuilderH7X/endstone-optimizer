// Portions of the outward spiral planning and adaptive MSPT governor design
// are derived from Chunkize v2.0.0 (https://github.com/ozorical/Chunkize,
// commit 15aa3b39076f1dfda2408cfdb0156698270747f6).
// Copyright (c) 2026 ozz — licensed under the MIT License.
// Native C++20 port and extensions for Endstone Optimizer.
// See THIRD-PARTY-NOTICES.md and THIRD-PARTY-NOTICES.txt for full license text.

#pragma once

#include "optimizer/AddonEngine.hpp"
#include "optimizer/Core.hpp"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace eo {

enum class PrepShape : std::uint8_t { Square, Circle };
enum class PrepDimension : std::uint8_t { Overworld, Nether, TheEnd };
enum class PrepState : std::uint8_t {
    Idle,
    Planned,
    Queued,
    Running,
    Paused,
    Settling,
    Completed,
    Canceled,
    Failed,
    AwaitingRecovery,
};
enum class PauseReason : std::uint8_t {
    None,
    UserPaused,
    PlayerOnline,
    PerformanceSafety,
    RuntimeUnavailable,
    Error,
};
enum class PersistenceStage : std::uint8_t {
    Planned,
    Queued,
    Requested,
    Loading,
    LoadedObserved,
    Settling,
    SaveRequested,
    SaveConfirmed,
    Persisted,
    Failed,
    Canceled,
    AwaitingRecovery,
};
enum class RecoveryState : std::uint8_t {
    None,
    SafeToResume,
    AwaitingConfirmation,
    BlockedWorldMismatch,
    BlockedCapability,
    CorruptedProgress,
    Completed,
    Canceled,
};

std::string_view name(PrepShape shape);
std::string_view name(PrepDimension dim);
std::string_view name(PrepState state);
std::string_view name(PauseReason reason);
std::string_view name(PersistenceStage stage);
std::string_view name(RecoveryState state);

std::optional<PrepShape> parse_prep_shape(std::string_view s);
std::optional<PrepDimension> parse_prep_dimension(std::string_view s);
std::optional<PrepState> parse_prep_state(std::string_view s);
std::optional<PauseReason> parse_pause_reason(std::string_view s);
std::optional<PersistenceStage> parse_persistence_stage(std::string_view s);

// Mathematical floor division matching Python `//` for negative coordinates.
std::int64_t floor_div(std::int64_t a, std::int64_t b);

// Safe checked coordinate arithmetic (throws std::overflow_error on overflow).
std::int64_t checked_add(std::int64_t a, std::int64_t b, const char *label);
std::int64_t checked_mul(std::int64_t a, std::int64_t b, const char *label);

struct ChunkBounds {
    std::int64_t min_x = 0;
    std::int64_t min_z = 0;
    std::int64_t max_x = 0;
    std::int64_t max_z = 0;

    bool contains(std::int64_t cx, std::int64_t cz) const {
        return cx >= min_x && cx <= max_x && cz >= min_z && cz <= max_z;
    }
    bool overlaps(const ChunkBounds &other) const {
        return !(max_x < other.min_x || min_x > other.max_x ||
                 max_z < other.min_z || min_z > other.max_z);
    }
    std::uint64_t chunk_count() const;
};

struct PrepCell {
    std::uint64_t index = 0;
    std::int64_t ring = 0;
    ChunkBounds bounds;
    std::uint64_t chunk_count = 0;
};

struct WorldPrepPlanSpec {
    std::string world;
    std::int64_t seed = 0;
    PrepDimension dimension = PrepDimension::Overworld;
    PrepShape shape = PrepShape::Square;

    // Mode 1 (Chunkize-style radial) vs Mode 2 (legacy rectangle).
    bool rectangle_mode = false;
    std::int64_t center_chunk_x = 0;
    std::int64_t center_chunk_z = 0;
    std::int64_t radius_chunks = 0;
    std::int64_t rect_min_chunk_x = 0;
    std::int64_t rect_min_chunk_z = 0;
    std::int64_t rect_width = 0;
    std::int64_t rect_depth = 0;

    int cell_chunks = 6;   // 1..10, clamped to 10 - 2 * edge_margin
    int edge_margin = 2;   // 0..4
    std::optional<ChunkBounds> exclude_zone;

    std::uint64_t disk_budget_mib = 512;
    double target_mspt = 35.0;
    double max_mspt = 45.0;
    double min_tps = 19.0;
    double cpu_limit_pct = 500.0;
    int max_areas = 4;
    int settle_seconds = 3;
    int cell_timeout_seconds = 45;
    int max_retries = 2;
    bool pause_on_players = true;
    int resume_delay_seconds = 10;
    bool auto_start = false;
};

// Supports both Chunkize-style JSON and legacy pregeneration.json rectangle format.
WorldPrepPlanSpec parse_world_prep_plan_spec(const nlohmann::json &doc);

struct WorldPrepPlan {
    WorldPrepPlanSpec spec;
    std::string plan_hash;
    ChunkBounds overall_bounds;
    int effective_cell_chunks = 6;
    std::vector<PrepCell> cells;
    std::uint64_t total_chunks = 0;
    std::uint64_t excluded_chunks_skipped = 0;

    nlohmann::json preview_json() const;
};

// Pure deterministic outward spiral planner. Throws std::runtime_error / std::overflow_error on invalid spec.
WorldPrepPlan build_world_prep_plan(const WorldPrepPlanSpec &spec);

// Constrained ticking-area command builders (strict dimension allowlist and slot name validation).
bool is_valid_prep_slot_name(std::string_view slot_name);
std::string build_add_tickingarea_command(PrepDimension dim, const ChunkBounds &bounds, std::string_view slot_name);
std::string build_remove_tickingarea_command(PrepDimension dim, std::string_view slot_name);

// Adaptive Chunkize-inspired MSPT/TPS/CPU/memory governor with hysteresis.
struct GovernorTelemetry {
    Number mspt;
    Number tps;
    Number cpu_pct_one_core;
    Number available_memory_ratio; // [0, 1] when known
    bool workload_severe = false;  // Optional Stage 3/5 signal
};

struct PrepGovernorDecision {
    int target_areas = 1;
    int ceiling = 1;
    bool should_pause = false;
    std::string action = "hold";
    std::string reason = "within_target";
};

class PrepGovernor {
public:
    static constexpr double kSevereLoadRatio = 1.3;
    static constexpr double kHeadroomRatio = 0.8;
    static constexpr int kHeadroomRampTicks = 3;
    static constexpr int kMildPressureTicks = 2;

    PrepGovernor(int min_areas = 1, int max_areas = 4, double target_mspt = 35.0,
                 double max_mspt = 45.0, double min_tps = 19.0, double cpu_limit_pct = 500.0);

    void configure(int min_areas, int max_areas, double target_mspt,
                   double max_mspt, double min_tps, double cpu_limit_pct);
    void reset();
    PrepGovernorDecision evaluate(const GovernorTelemetry &telemetry);
    void notify_area_limit_reached(int occupied_areas);

    int target_areas() const { return limit_; }
    int ceiling() const { return ceiling_; }
    int max_areas() const { return max_areas_; }
    const PrepGovernorDecision &last_decision() const { return last_decision_; }
    nlohmann::json status_json() const;

private:
    int min_areas_ = 1;
    int max_areas_ = 4;
    int ceiling_ = 4;
    int limit_ = 1;
    double target_mspt_ = 35.0;
    double max_mspt_ = 45.0;
    double min_tps_ = 19.0;
    double cpu_limit_pct_ = 500.0;
    bool ramping_ = true;
    int consecutive_headroom_ = 0;
    int consecutive_pressure_ = 0;
    PrepGovernorDecision last_decision_;
};

// Monotonic 120-second sliding rate tracker.
class RateTracker {
public:
    explicit RateTracker(double window_seconds = 120.0);

    void reset();
    void record(Clock::time_point now, std::uint64_t chunks);
    double cells_per_minute(Clock::time_point now) const;
    double chunks_per_minute(Clock::time_point now) const;
    std::optional<double> eta_seconds(Clock::time_point now, std::uint64_t remaining_chunks) const;

private:
    struct Entry {
        Clock::time_point time;
        std::uint64_t chunks = 0;
    };
    void prune(Clock::time_point now) const;

    double window_seconds_ = 120.0;
    mutable std::deque<Entry> entries_;
};

// Versioned atomic progress record persisted to disk.
struct ProgressRecord {
    static constexpr int kSchemaVersion = 1;

    int schema_version = kSchemaVersion;
    std::string plan_hash;
    std::string world;
    std::int64_t seed = 0;
    PrepDimension dimension = PrepDimension::Overworld;
    PrepState state = PrepState::Idle;
    PauseReason pause_reason = PauseReason::None;
    bool user_paused = false;
    PersistenceStage persistence_stage = PersistenceStage::Planned;
    std::uint64_t watermark_index = 0;
    std::uint64_t total_cells = 0;
    std::uint64_t completed_cells = 0;
    std::uint64_t completed_chunks = 0;
    std::uint64_t total_chunks = 0;
    std::vector<std::uint64_t> skipped_cells;
    std::map<std::uint64_t, int> retry_counts;
    std::int64_t updated_epoch_ms = 0;

    nlohmann::json to_json() const;
    static ProgressRecord from_json(const nlohmann::json &doc);
};

struct RecoveryAssessment {
    RecoveryState state = RecoveryState::None;
    std::string reason;
    std::optional<ProgressRecord> record;

    nlohmann::json to_json() const;
};

class AtomicProgressStore {
public:
    explicit AtomicProgressStore(std::filesystem::path file = {});

    void set_path(std::filesystem::path file) { path_ = std::move(file); }
    const std::filesystem::path &path() const { return path_; }

    // Writes to <path>.eo.tmp, flushes, validates JSON round-trip, then atomically replaces <path>.
    // Throws on failure without corrupting the previous valid file.
    void save(const ProgressRecord &record) const;

    // Loads and validates record. Returns std::nullopt if file does not exist; throws if corrupt.
    std::optional<ProgressRecord> load() const;

    // Removes progress file cleanly if present.
    void remove() const;

    RecoveryAssessment evaluate_recovery(std::string_view active_world,
                                         std::int64_t active_seed,
                                         bool runtime_capable,
                                         std::string_view expected_plan_hash = {},
                                         std::optional<PrepDimension> expected_dimension = std::nullopt) const;

private:
    std::filesystem::path path_;
};

// Single-threaded coalescing async progress writer (zero Endstone pointers).
// Guarantees monotonic snapshot ordering so older writes never overwrite newer state.
class AsyncProgressWriter {
public:
    AsyncProgressWriter() = default;
    AsyncProgressWriter(const AsyncProgressWriter &) = delete;
    AsyncProgressWriter &operator=(const AsyncProgressWriter &) = delete;
    ~AsyncProgressWriter();

    void set_path(const std::filesystem::path &path);
    void enqueue(ProgressRecord record);
    void flush();
    void stop();
    std::string last_error() const;
    std::uint64_t written_count() const;

private:
    void ensure_started_locked();
    void loop();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable done_cv_;
    std::thread thread_;
    std::filesystem::path path_;
    std::optional<ProgressRecord> pending_;
    std::uint64_t latest_seq_ = 0;
    std::uint64_t written_seq_ = 0;
    std::uint64_t written_count_ = 0;
    bool stopping_ = false;
    bool started_ = false;
    std::string last_error_;
};

struct ActiveSlot {
    int slot_index = 0;
    std::string slot_name;
    std::uint64_t cell_index = 0;
    ChunkBounds bounds;
    std::uint64_t expected_chunks = 0;
    std::set<std::pair<std::int64_t, std::int64_t>> loaded_chunks;
    PersistenceStage stage = PersistenceStage::Requested;
    Clock::time_point requested_at{};
    std::optional<Clock::time_point> all_loaded_at;
    std::optional<Clock::time_point> settle_until;
    int attempt = 1;
};

struct PrepHistoryEntry {
    std::string plan_hash;
    std::string world;
    std::string dimension;
    std::string final_state;
    std::uint64_t completed_cells = 0;
    std::uint64_t total_cells = 0;
    std::uint64_t completed_chunks = 0;
    std::uint64_t total_chunks = 0;
    std::uint64_t skipped_cells = 0;
    std::int64_t finished_epoch_ms = 0;
    std::string note;
};

struct WorldPrepTickInput {
    Clock::time_point now = Clock::now();
    std::string active_world;
    std::int64_t active_seed = 0;
    std::size_t online_players = 0;
    Number mspt;
    Number tps;
    Number cpu_pct_one_core;
    Number available_memory_ratio;
    std::uintmax_t available_disk_bytes = std::uintmax_t(-1);
    bool workload_severe = false;
    bool runtime_capable = true;
    // Optional snapshot of currently loaded chunks in the target dimension (for already-loaded chunks).
    std::vector<std::pair<std::int64_t, std::int64_t>> observed_loaded_chunks;
};

using CommandDispatcher = std::function<bool(const std::string &command)>;

class WorldPreparationManager {
public:
    static constexpr int kMaxHardwareSlots = 10;
    static constexpr std::uintmax_t kMinFreeDiskBytes = 256ULL * 1024ULL * 1024ULL;
    static constexpr std::size_t kDefaultMaxHistory = 16;

    WorldPreparationManager();
    ~WorldPreparationManager();

    void apply_config(const Config::WorldPrepConfig &cfg);
    void set_storage_folder(const std::filesystem::path &folder);
    void set_async_persistence(bool enabled);
    bool async_persistence() const { return async_persistence_; }
    void flush_persistence();
    void register_policies(OptimizationPolicyEngine &engine);
    void set_policy_engine(OptimizationPolicyEngine *engine) { policies_ = engine; }

    // Plans an operation without starting it.
    WorldPrepPlan plan_operation(const WorldPrepPlanSpec &spec);

    // Starts a planned operation (single-operation guard; verifies world/seed, disk headroom, runtime capability).
    void start(const WorldPrepPlan &plan,
               std::string_view active_world,
               std::int64_t active_seed,
               std::size_t online_players,
               std::uintmax_t available_disk_bytes,
               bool runtime_capable = true,
               Clock::time_point now = Clock::now());

    // Called from ChunkLoadEvent on primary server thread.
    bool on_chunk_load(std::string_view dimension_name, std::int64_t cx, std::int64_t cz);

    // Primary-thread scheduler tick.
    void tick(const WorldPrepTickInput &input, const CommandDispatcher &dispatch);

    // Manual pause sets user_paused_ = true; auto-recovery will NEVER override it.
    void pause(const CommandDispatcher &dispatch, std::string_view detail = "Paused by operator");
    // Explicit resume clears user_paused_ and resumes eligibility.
    void resume();
    // Cancels active operation, removes all live ticking areas, releases save-hold if owned.
    void cancel(const CommandDispatcher &dispatch, std::string_view final_note = "Canceled by operator");

    // Recovery management.
    RecoveryAssessment inspect_recovery(std::string_view active_world,
                                        std::int64_t active_seed,
                                        bool runtime_capable) const;
    void clear_recovery();

    bool active() const { return active_; }
    bool save_held_by_optimizer() const { return save_held_by_optimizer_; }
    bool user_paused() const { return user_paused_; }
    PrepState state() const { return state_; }
    PauseReason pause_reason() const { return pause_reason_; }
    PersistenceStage persistence_stage() const { return persistence_stage_; }
    const std::vector<ActiveSlot> &active_slots() const { return slots_; }
    const std::optional<WorldPrepPlan> &current_plan() const { return plan_; }
    std::string_view last_error() const { return last_error_; }

    nlohmann::json status_json(Clock::time_point now = Clock::now()) const;
    nlohmann::json progress_json(Clock::time_point now = Clock::now()) const;
    nlohmann::json areas_json() const;
    nlohmann::json retries_json() const;
    nlohmann::json recovery_json(std::string_view active_world,
                                 std::int64_t active_seed,
                                 bool runtime_capable) const;
    nlohmann::json history_json() const;
    static nlohmann::json about_json();

private:
    std::string allocate_slot_name(int &out_slot_index,
                                   const std::array<bool, kMaxHardwareSlots> &blocked = {}) const;
    bool remove_all_slots(const CommandDispatcher &dispatch, bool throw_on_error);
    void release_save_hold_if_owned(const CommandDispatcher &dispatch);
    void enter_pause(PauseReason reason, bool user_initiated, const CommandDispatcher &dispatch, std::string_view note);
    void finish_operation(PrepState final_state, const CommandDispatcher &dispatch, std::string_view note);
    void persist_progress(bool force_sync = false);
    void push_history(PrepState final_state, std::string_view note);
    void sync_policy_state();
    std::uint64_t remaining_chunks() const;

    Config::WorldPrepConfig config_;
    std::filesystem::path storage_folder_;
    AtomicProgressStore progress_store_;
    AsyncProgressWriter async_writer_;
    bool async_persistence_ = true;
    OptimizationPolicyEngine *policies_ = nullptr;

    std::optional<WorldPrepPlan> plan_;
    PrepGovernor governor_;
    RateTracker rate_tracker_;

    bool active_ = false;
    bool user_paused_ = false;
    bool save_held_by_optimizer_ = false;
    PrepState state_ = PrepState::Idle;
    PauseReason pause_reason_ = PauseReason::None;
    PersistenceStage persistence_stage_ = PersistenceStage::Planned;
    std::string last_error_;
    std::string last_note_;

    std::uintmax_t initial_disk_bytes_ = 0;
    std::uint64_t next_cell_index_ = 0;
    std::uint64_t watermark_index_ = 0;
    std::uint64_t completed_cells_ = 0;
    std::uint64_t completed_chunks_ = 0;
    std::deque<std::uint64_t> retry_queue_;
    std::map<std::uint64_t, int> retry_counts_;
    std::vector<std::uint64_t> skipped_cells_;
    std::vector<ActiveSlot> slots_;
    std::set<std::uint64_t> completed_cell_set_;

    std::optional<Clock::time_point> players_cleared_at_;
    std::optional<Clock::time_point> last_governor_eval_;
    std::deque<PrepHistoryEntry> history_;
    std::size_t max_history_ = kDefaultMaxHistory;
};

} // namespace eo
