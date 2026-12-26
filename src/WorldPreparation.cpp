// Portions of the outward spiral planning and adaptive MSPT governor design
// are derived from Chunkize v2.0.0 (https://github.com/ozorical/Chunkize,
// commit 15aa3b39076f1dfda2408cfdb0156698270747f6).
// Copyright (c) 2026 ozz — licensed under the MIT License.
// Native C++20 port and extensions for Endstone Optimizer.
// See THIRD-PARTY-NOTICES.md and THIRD-PARTY-NOTICES.txt for full license text.

#include "optimizer/WorldPreparation.hpp"

#include "optimizer/BoundedFile.hpp"
#include "optimizer/CapabilityLayer.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace eo {
using nlohmann::json;
namespace fs = std::filesystem;

namespace {
constexpr std::int64_t kMaxRadiusChunks = 100000;
constexpr std::uint64_t kMaxTotalChunks = 10000000ULL;
constexpr std::uint64_t kMaxPlanCells = 250000ULL;

std::int64_t epoch_ms_now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int read_bounded_int(const json &obj, const char *key, int low, int high, int fallback) {
    const auto it = obj.find(key);
    if (it == obj.end()) return fallback;
    if (!it->is_number_integer()) throw std::runtime_error(std::string("Invalid integer for ") + key);
    const auto v = it->get<std::int64_t>();
    if (v < low || v > high) throw std::runtime_error(std::string(key) + " out of supported range");
    return static_cast<int>(v);
}

std::int64_t read_bounded_i64(const json &obj, const char *key, std::int64_t low, std::int64_t high) {
    const auto &it = obj.at(key);
    if (!it.is_number_integer()) throw std::runtime_error(std::string("Invalid integer for ") + key);
    if (it.is_number_unsigned() && it.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        throw std::runtime_error(std::string(key) + " overflows signed 64-bit integer");
    const auto v = it.get<std::int64_t>();
    if (v < low || v > high) throw std::runtime_error(std::string(key) + " out of supported range");
    return v;
}

double read_bounded_double(const json &obj, const char *key, double low, double high, double fallback) {
    const auto it = obj.find(key);
    if (it == obj.end()) return fallback;
    if (!it->is_number()) throw std::runtime_error(std::string("Invalid number for ") + key);
    const auto v = it->get<double>();
    if (!std::isfinite(v) || v < low || v > high)
        throw std::runtime_error(std::string(key) + " out of supported range");
    return v;
}

bool read_bool(const json &obj, const char *key, bool fallback) {
    const auto it = obj.find(key);
    if (it == obj.end()) return fallback;
    if (!it->is_boolean()) throw std::runtime_error(std::string("Invalid boolean for ") + key);
    return it->get<bool>();
}

void emit_ring_cells(std::int64_t center_cx, std::int64_t center_cz, std::int64_t ring,
                     std::vector<std::pair<std::int64_t, std::int64_t>> &out) {
    if (ring == 0) {
        out.emplace_back(center_cx, center_cz);
        return;
    }
    const std::int64_t span = 2 * ring;
    const std::int64_t x0 = center_cx - ring;
    const std::int64_t z0 = center_cz - ring;
    for (std::int64_t step = 0; step < span; ++step) out.emplace_back(x0 + step, z0);
    for (std::int64_t step = 0; step < span; ++step) out.emplace_back(x0 + span, z0 + step);
    for (std::int64_t step = 0; step < span; ++step) out.emplace_back(x0 + span - step, z0 + span);
    for (std::int64_t step = 0; step < span; ++step) out.emplace_back(x0, z0 + span - step);
}

bool cell_intersects_circle(const ChunkBounds &cell, std::int64_t cx, std::int64_t cz, std::int64_t radius) {
    const std::int64_t nearest_x = std::clamp(cx, cell.min_x, cell.max_x);
    const std::int64_t nearest_z = std::clamp(cz, cell.min_z, cell.max_z);
    const std::int64_t dx = nearest_x - cx;
    const std::int64_t dz = nearest_z - cz;
    const long double dist2 = static_cast<long double>(dx) * dx + static_cast<long double>(dz) * dz;
    const long double r2 = static_cast<long double>(radius) * radius;
    return dist2 <= r2;
}

std::optional<ChunkBounds> trim_cell_to_exclusion(const ChunkBounds &cell, const ChunkBounds &zone) {
    if (!cell.overlaps(zone)) return cell;
    std::optional<ChunkBounds> best;
    std::uint64_t best_area = 0;
    const std::array<ChunkBounds, 4> candidates = {{
        {cell.min_x, cell.min_z, std::min(cell.max_x, zone.min_x - 1), cell.max_z},
        {std::max(cell.min_x, zone.max_x + 1), cell.min_z, cell.max_x, cell.max_z},
        {cell.min_x, cell.min_z, cell.max_x, std::min(cell.max_z, zone.min_z - 1)},
        {cell.min_x, std::max(cell.min_z, zone.max_z + 1), cell.max_x, cell.max_z},
    }};
    for (const auto &c : candidates) {
        if (c.min_x > c.max_x || c.min_z > c.max_z) continue;
        const auto area = c.chunk_count();
        if (area > best_area) {
            best = c;
            best_area = area;
        }
    }
    return best;
}

void atomic_replace_file(const fs::path &tmp, const fs::path &target) {
#ifdef _WIN32
    if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const auto err = GetLastError();
        std::error_code ignored;
        fs::remove(tmp, ignored);
        throw std::runtime_error(std::format("Atomic progress replace failed (Win32 error {})", err));
    }
#else
    // Best-effort fsync of temp file prior to rename improves crash atomicity
    // (does NOT claim power-loss durability / Gate B closure).
    if (const int fd = ::open(tmp.c_str(), O_RDONLY); fd >= 0) {
        (void)::fsync(fd);
        (void)::close(fd);
    }
    std::error_code ec;
    fs::rename(tmp, target, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        throw std::runtime_error("Atomic progress replace failed: " + ec.message());
    }
    if (const auto parent = target.parent_path(); !parent.empty()) {
        if (const int dir_fd = ::open(parent.c_str(), O_RDONLY); dir_fd >= 0) {
            (void)::fsync(dir_fd);
            (void)::close(dir_fd);
        }
    }
#endif
}

std::uint64_t parse_strict_u64_key(std::string_view s) {
    if (s.empty()) throw std::runtime_error("Progress retry_counts contains empty key");
    std::uint64_t value = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        throw std::runtime_error("Progress retry_counts contains invalid unsigned integer key");
    }
    return value;
}

std::string compute_plan_hash(const WorldPrepPlanSpec &spec, int effective_cell_chunks,
                              std::uint64_t total_cells, std::uint64_t total_chunks,
                              const ChunkBounds &overall) {
    json canonical = {
        {"world", spec.world},
        {"seed", spec.seed},
        {"dimension", std::string(name(spec.dimension))},
        {"shape", std::string(name(spec.shape))},
        {"rectangle_mode", spec.rectangle_mode},
        {"overall", {{"min_x", overall.min_x}, {"min_z", overall.min_z},
                     {"max_x", overall.max_x}, {"max_z", overall.max_z}}},
        {"effective_cell_chunks", effective_cell_chunks},
        {"edge_margin", spec.edge_margin},
        {"total_cells", total_cells},
        {"total_chunks", total_chunks},
    };
    if (spec.exclude_zone) {
        canonical["exclude_zone"] = {
            {"min_x", spec.exclude_zone->min_x}, {"min_z", spec.exclude_zone->min_z},
            {"max_x", spec.exclude_zone->max_x}, {"max_z", spec.exclude_zone->max_z},
        };
    }
    return sha256_hex(canonical.dump());
}
} // namespace

std::string_view name(PrepShape shape) {
    return shape == PrepShape::Circle ? "circle" : "square";
}

std::string_view name(PrepDimension dim) {
    switch (dim) {
    case PrepDimension::Overworld: return "overworld";
    case PrepDimension::Nether: return "nether";
    case PrepDimension::TheEnd: return "the_end";
    }
    return "overworld";
}

std::string_view name(PrepState state) {
    switch (state) {
    case PrepState::Idle: return "idle";
    case PrepState::Planned: return "planned";
    case PrepState::Queued: return "queued";
    case PrepState::Running: return "running";
    case PrepState::Paused: return "paused";
    case PrepState::Settling: return "settling";
    case PrepState::Completed: return "loaded_targets_observed";
    case PrepState::Canceled: return "canceled";
    case PrepState::Failed: return "failed";
    case PrepState::AwaitingRecovery: return "awaiting_recovery";
    }
    return "idle";
}

std::string_view name(PauseReason reason) {
    switch (reason) {
    case PauseReason::None: return "none";
    case PauseReason::UserPaused: return "user_paused";
    case PauseReason::PlayerOnline: return "player_online";
    case PauseReason::PerformanceSafety: return "performance_safety";
    case PauseReason::RuntimeUnavailable: return "runtime_unavailable";
    case PauseReason::Error: return "error";
    }
    return "none";
}

std::string_view name(PersistenceStage stage) {
    switch (stage) {
    case PersistenceStage::Planned: return "planned";
    case PersistenceStage::Queued: return "queued";
    case PersistenceStage::Requested: return "requested";
    case PersistenceStage::Loading: return "loading";
    case PersistenceStage::LoadedObserved: return "loaded_observed";
    case PersistenceStage::Settling: return "settling";
    case PersistenceStage::SaveRequested: return "save_requested";
    case PersistenceStage::SaveConfirmed: return "save_confirmed";
    case PersistenceStage::Persisted: return "persisted";
    case PersistenceStage::Failed: return "failed";
    case PersistenceStage::Canceled: return "canceled";
    case PersistenceStage::AwaitingRecovery: return "awaiting_recovery";
    }
    return "planned";
}

std::string_view name(RecoveryState state) {
    switch (state) {
    case RecoveryState::None: return "none";
    case RecoveryState::SafeToResume: return "safe_to_resume";
    case RecoveryState::AwaitingConfirmation: return "awaiting_confirmation";
    case RecoveryState::BlockedWorldMismatch: return "blocked_world_mismatch";
    case RecoveryState::BlockedCapability: return "blocked_capability";
    case RecoveryState::CorruptedProgress: return "corrupted_progress";
    case RecoveryState::Completed: return "completed";
    case RecoveryState::Canceled: return "canceled";
    }
    return "none";
}

std::optional<PrepShape> parse_prep_shape(std::string_view s) {
    if (s == "square") return PrepShape::Square;
    if (s == "circle") return PrepShape::Circle;
    return std::nullopt;
}

std::optional<PrepDimension> parse_prep_dimension(std::string_view s) {
    if (s == "overworld") return PrepDimension::Overworld;
    if (s == "nether") return PrepDimension::Nether;
    if (s == "the_end") return PrepDimension::TheEnd;
    return std::nullopt;
}

std::optional<PrepState> parse_prep_state(std::string_view s) {
    if (s == "idle") return PrepState::Idle;
    if (s == "planned") return PrepState::Planned;
    if (s == "queued") return PrepState::Queued;
    if (s == "running") return PrepState::Running;
    if (s == "paused") return PrepState::Paused;
    if (s == "settling") return PrepState::Settling;
    if (s == "loaded_targets_observed" || s == "completed") return PrepState::Completed;
    if (s == "canceled") return PrepState::Canceled;
    if (s == "failed") return PrepState::Failed;
    if (s == "awaiting_recovery") return PrepState::AwaitingRecovery;
    return std::nullopt;
}

std::optional<PauseReason> parse_pause_reason(std::string_view s) {
    if (s == "none") return PauseReason::None;
    if (s == "user_paused") return PauseReason::UserPaused;
    if (s == "player_online") return PauseReason::PlayerOnline;
    if (s == "performance_safety") return PauseReason::PerformanceSafety;
    if (s == "runtime_unavailable") return PauseReason::RuntimeUnavailable;
    if (s == "error") return PauseReason::Error;
    return std::nullopt;
}

std::optional<PersistenceStage> parse_persistence_stage(std::string_view s) {
    if (s == "planned") return PersistenceStage::Planned;
    if (s == "queued") return PersistenceStage::Queued;
    if (s == "requested") return PersistenceStage::Requested;
    if (s == "loading") return PersistenceStage::Loading;
    if (s == "loaded_observed") return PersistenceStage::LoadedObserved;
    if (s == "settling") return PersistenceStage::Settling;
    if (s == "save_requested") return PersistenceStage::SaveRequested;
    if (s == "save_confirmed") return PersistenceStage::SaveConfirmed;
    if (s == "persisted") return PersistenceStage::Persisted;
    if (s == "failed") return PersistenceStage::Failed;
    if (s == "canceled") return PersistenceStage::Canceled;
    if (s == "awaiting_recovery") return PersistenceStage::AwaitingRecovery;
    return std::nullopt;
}

std::int64_t floor_div(std::int64_t a, std::int64_t b) {
    if (b == 0) throw std::invalid_argument("floor_div division by zero");
    std::int64_t q = a / b;
    std::int64_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) --q;
    return q;
}

std::int64_t checked_add(std::int64_t a, std::int64_t b, const char *label) {
    if ((b > 0 && a > std::numeric_limits<std::int64_t>::max() - b) ||
        (b < 0 && a < std::numeric_limits<std::int64_t>::min() - b)) {
        throw std::overflow_error(std::string("Integer overflow in ") + label);
    }
    return a + b;
}

std::int64_t checked_mul(std::int64_t a, std::int64_t b, const char *label) {
    if (a == 0 || b == 0) return 0;
    if (a > 0) {
        if (b > 0 && a > std::numeric_limits<std::int64_t>::max() / b)
            throw std::overflow_error(std::string("Integer overflow in ") + label);
        if (b < 0 && b < std::numeric_limits<std::int64_t>::min() / a)
            throw std::overflow_error(std::string("Integer overflow in ") + label);
    } else {
        if (b > 0 && a < std::numeric_limits<std::int64_t>::min() / b)
            throw std::overflow_error(std::string("Integer overflow in ") + label);
        if (b < 0 && a < std::numeric_limits<std::int64_t>::max() / b)
            throw std::overflow_error(std::string("Integer overflow in ") + label);
    }
    return a * b;
}

std::uint64_t ChunkBounds::chunk_count() const {
    if (max_x < min_x || max_z < min_z) return 0;
    const auto w = static_cast<std::uint64_t>(checked_add(checked_add(max_x, -min_x, "width"), 1, "width+1"));
    const auto d = static_cast<std::uint64_t>(checked_add(checked_add(max_z, -min_z, "depth"), 1, "depth+1"));
    if (w > 0 && d > std::numeric_limits<std::uint64_t>::max() / w)
        throw std::overflow_error("Chunk count overflow");
    return w * d;
}

WorldPrepPlanSpec parse_world_prep_plan_spec(const json &doc) {
    if (!doc.is_object()) throw std::runtime_error("World preparation plan must be a JSON object");
    WorldPrepPlanSpec spec;
    spec.world = doc.at("world").get<std::string>();
    if (spec.world.empty()) throw std::runtime_error("Plan world name cannot be empty");
    spec.seed = read_bounded_i64(doc, "seed", std::numeric_limits<std::int64_t>::min(),
                                 std::numeric_limits<std::int64_t>::max());
    const auto dim_str = doc.at("dimension").get<std::string>();
    const auto dim = parse_prep_dimension(dim_str);
    if (!dim) throw std::runtime_error("Unsupported dimension (allowlist: overworld, nether, the_end)");
    spec.dimension = *dim;

    if (doc.contains("shape")) {
        const auto shape = parse_prep_shape(doc.at("shape").get<std::string>());
        if (!shape) throw std::runtime_error("Unsupported shape (allowlist: square, circle)");
        spec.shape = *shape;
    }

    spec.edge_margin = read_bounded_int(doc, "edge_margin", 0, 4, 2);
    spec.cell_chunks = read_bounded_int(doc, "cell_chunks", 1, 10, 10 - 2 * spec.edge_margin);
    spec.disk_budget_mib = static_cast<std::uint64_t>(read_bounded_int(doc, "disk_budget_mib", 16, 65536, 512));
    spec.target_mspt = read_bounded_double(doc, "target_mspt", 10.0, 48.0, 35.0);
    spec.max_mspt = read_bounded_double(doc, "mspt_limit", 10.0, 49.0, 45.0);
    if (doc.contains("max_mspt")) spec.max_mspt = read_bounded_double(doc, "max_mspt", 10.0, 49.0, spec.max_mspt);
    spec.min_tps = read_bounded_double(doc, "min_tps", 15.0, 20.0, 19.0);
    spec.cpu_limit_pct = read_bounded_double(doc, "cpu_percent_one_core", 25.0, 6400.0, 500.0);
    if (doc.contains("cpu_limit_pct")) spec.cpu_limit_pct = read_bounded_double(doc, "cpu_limit_pct", 25.0, 6400.0, spec.cpu_limit_pct);
    spec.max_areas = read_bounded_int(doc, "max_areas", 1, 10, 4);
    spec.settle_seconds = read_bounded_int(doc, "settle_seconds", 0, 30, 3);
    spec.cell_timeout_seconds = read_bounded_int(doc, "cell_timeout_seconds", 10, 300, 45);
    spec.max_retries = read_bounded_int(doc, "max_retries", 0, 5, 2);
    spec.pause_on_players = read_bool(doc, "pause_on_players", true);
    spec.resume_delay_seconds = read_bounded_int(doc, "resume_delay_seconds", 0, 300, 10);
    spec.auto_start = read_bool(doc, "auto_start", false);

    if (doc.contains("radius_chunks")) {
        spec.rectangle_mode = false;
        spec.center_chunk_x = doc.contains("center_chunk_x")
            ? read_bounded_i64(doc, "center_chunk_x", -1000000, 1000000) : 0;
        spec.center_chunk_z = doc.contains("center_chunk_z")
            ? read_bounded_i64(doc, "center_chunk_z", -1000000, 1000000) : 0;
        spec.radius_chunks = read_bounded_i64(doc, "radius_chunks", 0, kMaxRadiusChunks);
    } else if (doc.contains("chunk_x") && doc.contains("chunk_z") && doc.contains("width") && doc.contains("depth")) {
        spec.rectangle_mode = true;
        spec.rect_min_chunk_x = read_bounded_i64(doc, "chunk_x", -1000000, 1000000);
        spec.rect_min_chunk_z = read_bounded_i64(doc, "chunk_z", -1000000, 1000000);
        spec.rect_width = read_bounded_i64(doc, "width", 1, 10000);
        spec.rect_depth = read_bounded_i64(doc, "depth", 1, 10000);
    } else {
        throw std::runtime_error("Plan must specify either radius_chunks or legacy chunk_x/chunk_z/width/depth");
    }

    if (doc.contains("exclude") && !doc.at("exclude").is_null()) {
        const auto &ex = doc.at("exclude");
        if (ex.is_number_integer()) {
            const auto r_blocks = read_bounded_i64(doc, "exclude", 0, 1600000);
            if (r_blocks > 0) {
                const auto lo = floor_div(-r_blocks, 16);
                const auto hi = floor_div(r_blocks, 16);
                spec.exclude_zone = ChunkBounds{lo, lo, hi, hi};
            }
        } else if (ex.is_object()) {
            ChunkBounds b;
            b.min_x = read_bounded_i64(ex, "min_x", -1000000, 1000000);
            b.min_z = read_bounded_i64(ex, "min_z", -1000000, 1000000);
            b.max_x = read_bounded_i64(ex, "max_x", -1000000, 1000000);
            b.max_z = read_bounded_i64(ex, "max_z", -1000000, 1000000);
            if (b.min_x > b.max_x || b.min_z > b.max_z)
                throw std::runtime_error("Invalid exclusion zone bounds");
            spec.exclude_zone = b;
        }
    }
    return spec;
}

json WorldPrepPlan::preview_json() const {
    // Rough conservative Bedrock chunk disk footprint estimates (uncompressed/LevelDB compressed range).
    const double low_mib = static_cast<double>(total_chunks) * 0.008;
    const double high_mib = static_cast<double>(total_chunks) * 0.045;
    // Rough conservative throughput range (10..80 chunks/s depending on hardware & single-thread gen).
    const double fast_s = static_cast<double>(total_chunks) / 80.0;
    const double slow_s = static_cast<double>(total_chunks) / 10.0;
    return {
        {"schema_version", 1},
        {"plan_hash", plan_hash},
        {"world", spec.world},
        {"seed", spec.seed},
        {"dimension", std::string(name(spec.dimension))},
        {"shape", std::string(name(spec.shape))},
        {"rectangle_mode", spec.rectangle_mode},
        {"bounds", {{"min_x", overall_bounds.min_x}, {"min_z", overall_bounds.min_z},
                    {"max_x", overall_bounds.max_x}, {"max_z", overall_bounds.max_z}}},
        {"effective_cell_chunks", effective_cell_chunks},
        {"edge_margin", spec.edge_margin},
        {"total_cells", cells.size()},
        {"total_chunks", total_chunks},
        {"excluded_chunks_skipped", excluded_chunks_skipped},
        {"estimated_disk_mib_range", json::array({std::round(low_mib * 100.0) / 100.0,
                                                   std::round(high_mib * 100.0) / 100.0})},
        {"estimated_seconds_range", json::array({std::round(fast_s * 10.0) / 10.0,
                                                  std::round(slow_s * 10.0) / 10.0})},
        {"caveat", "Loaded chunk observation does not certify durable LevelDB persistence (Gate B open)."},
        {"durable_generation_verified", nullptr},
    };
}

WorldPrepPlan build_world_prep_plan(const WorldPrepPlanSpec &spec) {
    if (spec.world.empty()) throw std::runtime_error("Plan world name cannot be empty");
    if (spec.edge_margin < 0 || spec.edge_margin > 4)
        throw std::runtime_error("edge_margin must be within [0, 4]");
    const int max_safe_cell = 10 - 2 * spec.edge_margin;
    if (max_safe_cell < 1) throw std::runtime_error("edge_margin leaves no usable cell area");
    if (spec.cell_chunks < 1 || spec.cell_chunks > 10)
        throw std::runtime_error("cell_chunks must be within [1, 10]");
    const int eff_cell = std::min(spec.cell_chunks, max_safe_cell);

    WorldPrepPlan plan;
    plan.spec = spec;
    plan.effective_cell_chunks = eff_cell;

    std::int64_t cx = 0;
    std::int64_t cz = 0;
    if (spec.rectangle_mode) {
        if (spec.rect_width < 1 || spec.rect_depth < 1)
            throw std::runtime_error("Rectangle width and depth must be >= 1");
        const auto max_x = checked_add(spec.rect_min_chunk_x, spec.rect_width - 1, "rect max_x");
        const auto max_z = checked_add(spec.rect_min_chunk_z, spec.rect_depth - 1, "rect max_z");
        plan.overall_bounds = ChunkBounds{spec.rect_min_chunk_x, spec.rect_min_chunk_z, max_x, max_z};
        cx = floor_div(checked_add(plan.overall_bounds.min_x, plan.overall_bounds.max_x, "cx sum"), 2);
        cz = floor_div(checked_add(plan.overall_bounds.min_z, plan.overall_bounds.max_z, "cz sum"), 2);
    } else {
        if (spec.radius_chunks < 0 || spec.radius_chunks > kMaxRadiusChunks)
            throw std::runtime_error("radius_chunks must be within [0, 100000]");
        const auto min_x = checked_add(spec.center_chunk_x, -spec.radius_chunks, "min_x");
        const auto max_x = checked_add(spec.center_chunk_x, spec.radius_chunks, "max_x");
        const auto min_z = checked_add(spec.center_chunk_z, -spec.radius_chunks, "min_z");
        const auto max_z = checked_add(spec.center_chunk_z, spec.radius_chunks, "max_z");
        plan.overall_bounds = ChunkBounds{min_x, min_z, max_x, max_z};
        cx = spec.center_chunk_x;
        cz = spec.center_chunk_z;
    }

    // Validate block-coordinate conversion safety against int32 BDS command limits.
    const auto blk_min_x = checked_mul(plan.overall_bounds.min_x, 16, "block min_x");
    const auto blk_max_x = checked_add(checked_mul(plan.overall_bounds.max_x, 16, "block max_x"), 15, "block max_x+15");
    const auto blk_min_z = checked_mul(plan.overall_bounds.min_z, 16, "block min_z");
    const auto blk_max_z = checked_add(checked_mul(plan.overall_bounds.max_z, 16, "block max_z"), 15, "block max_z+15");
    if (blk_min_x < std::numeric_limits<std::int32_t>::min() || blk_max_x > std::numeric_limits<std::int32_t>::max() ||
        blk_min_z < std::numeric_limits<std::int32_t>::min() || blk_max_z > std::numeric_limits<std::int32_t>::max()) {
        throw std::overflow_error("Plan block coordinates exceed signed 32-bit BDS command limits");
    }

    const auto bbox_chunks = plan.overall_bounds.chunk_count();
    if (bbox_chunks > kMaxTotalChunks)
        throw std::runtime_error("Plan exceeds safety limit of 10,000,000 chunks");

    const std::int64_t center_gx = floor_div(cx, eff_cell);
    const std::int64_t center_gz = floor_div(cz, eff_cell);
    const std::int64_t min_gx = floor_div(plan.overall_bounds.min_x, eff_cell);
    const std::int64_t max_gx = floor_div(plan.overall_bounds.max_x, eff_cell);
    const std::int64_t min_gz = floor_div(plan.overall_bounds.min_z, eff_cell);
    const std::int64_t max_gz = floor_div(plan.overall_bounds.max_z, eff_cell);

    const std::int64_t max_ring = std::max({
        std::abs(center_gx - min_gx), std::abs(max_gx - center_gx),
        std::abs(center_gz - min_gz), std::abs(max_gz - center_gz),
    });

    std::vector<std::pair<std::int64_t, std::int64_t>> ring_coords;
    std::uint64_t index = 0;
    for (std::int64_t ring = 0; ring <= max_ring; ++ring) {
        ring_coords.clear();
        emit_ring_cells(center_gx, center_gz, ring, ring_coords);
        for (const auto &[gx, gz] : ring_coords) {
            if (gx < min_gx || gx > max_gx || gz < min_gz || gz > max_gz) continue;
            ChunkBounds raw{
                checked_mul(gx, eff_cell, "cell min_x"),
                checked_mul(gz, eff_cell, "cell min_z"),
                checked_add(checked_mul(gx, eff_cell, "cell max_x"), eff_cell - 1, "cell max_x"),
                checked_add(checked_mul(gz, eff_cell, "cell max_z"), eff_cell - 1, "cell max_z"),
            };
            // Clip to overall requested bounds.
            ChunkBounds clipped{
                std::max(raw.min_x, plan.overall_bounds.min_x),
                std::max(raw.min_z, plan.overall_bounds.min_z),
                std::min(raw.max_x, plan.overall_bounds.max_x),
                std::min(raw.max_z, plan.overall_bounds.max_z),
            };
            if (clipped.min_x > clipped.max_x || clipped.min_z > clipped.max_z) continue;

            if (!spec.rectangle_mode && spec.shape == PrepShape::Circle) {
                if (!cell_intersects_circle(clipped, spec.center_chunk_x, spec.center_chunk_z, spec.radius_chunks))
                    continue;
            }

            if (spec.exclude_zone) {
                const auto before = clipped.chunk_count();
                const auto trimmed = trim_cell_to_exclusion(clipped, *spec.exclude_zone);
                if (!trimmed) {
                    plan.excluded_chunks_skipped += before;
                    continue;
                }
                plan.excluded_chunks_skipped += (before - trimmed->chunk_count());
                clipped = *trimmed;
            }

            if (plan.cells.size() >= kMaxPlanCells)
                throw std::runtime_error("Plan exceeds maximum cell safety cap (250,000 cells)");

            const auto count = clipped.chunk_count();
            plan.cells.push_back(PrepCell{index++, ring, clipped, count});
            plan.total_chunks += count;
        }
    }

    plan.plan_hash = compute_plan_hash(spec, eff_cell, plan.cells.size(), plan.total_chunks, plan.overall_bounds);
    return plan;
}

bool is_valid_prep_slot_name(std::string_view slot_name) {
    if (slot_name.size() != 8) return false;
    return slot_name.starts_with("eo_prep") && slot_name[7] >= '0' && slot_name[7] <= '9';
}

std::string build_add_tickingarea_command(PrepDimension dim, const ChunkBounds &bounds, std::string_view slot_name) {
    if (!is_valid_prep_slot_name(slot_name))
        throw std::invalid_argument("Invalid internal ticking area slot name");
    if (bounds.min_x > bounds.max_x || bounds.min_z > bounds.max_z)
        throw std::invalid_argument("Invalid ticking area chunk bounds");
    const auto x1 = checked_mul(bounds.min_x, 16, "tickingarea x1");
    const auto z1 = checked_mul(bounds.min_z, 16, "tickingarea z1");
    const auto x2 = checked_add(checked_mul(bounds.max_x, 16, "tickingarea x2"), 15, "tickingarea x2+15");
    const auto z2 = checked_add(checked_mul(bounds.max_z, 16, "tickingarea z2"), 15, "tickingarea z2+15");
    if (dim == PrepDimension::Overworld) {
        return std::format("tickingarea add {} 64 {} {} 64 {} {} true", x1, z1, x2, z2, slot_name);
    }
    return std::format("execute in {} run tickingarea add {} 64 {} {} 64 {} {} true",
                       name(dim), x1, z1, x2, z2, slot_name);
}

std::string build_remove_tickingarea_command(PrepDimension dim, std::string_view slot_name) {
    if (!is_valid_prep_slot_name(slot_name))
        throw std::invalid_argument("Invalid internal ticking area slot name");
    if (dim == PrepDimension::Overworld) {
        return std::format("tickingarea remove {}", slot_name);
    }
    return std::format("execute in {} run tickingarea remove {}", name(dim), slot_name);
}

PrepGovernor::PrepGovernor(int min_areas, int max_areas, double target_mspt,
                           double max_mspt, double min_tps, double cpu_limit_pct) {
    configure(min_areas, max_areas, target_mspt, max_mspt, min_tps, cpu_limit_pct);
}

void PrepGovernor::configure(int min_areas, int max_areas, double target_mspt,
                             double max_mspt, double min_tps, double cpu_limit_pct) {
    min_areas_ = std::clamp(min_areas, 1, 10);
    max_areas_ = std::clamp(max_areas, min_areas_, 10);
    target_mspt_ = std::clamp(target_mspt, 5.0, 49.0);
    max_mspt_ = std::clamp(max_mspt, target_mspt_, 50.0);
    min_tps_ = std::clamp(min_tps, 10.0, 20.0);
    cpu_limit_pct_ = std::clamp(cpu_limit_pct, 25.0, 6400.0);
    reset();
}

void PrepGovernor::reset() {
    ceiling_ = max_areas_;
    limit_ = min_areas_;
    ramping_ = true;
    consecutive_headroom_ = 0;
    consecutive_pressure_ = 0;
    last_decision_ = {limit_, ceiling_, false, "hold", "initialized"};
}

PrepGovernorDecision PrepGovernor::evaluate(const GovernorTelemetry &t) {
    const bool memory_low = t.available_memory_ratio.has_value() && *t.available_memory_ratio < 0.08;
    const bool cpu_high = t.cpu_pct_one_core.has_value() && *t.cpu_pct_one_core > cpu_limit_pct_;
    const bool tps_low = t.tps.has_value() && *t.tps < min_tps_;
    const bool mspt_missing = !t.mspt.has_value();

    if (mspt_missing) {
        consecutive_headroom_ = 0;
        last_decision_ = {limit_, ceiling_, false, "hold", "mspt_unavailable"};
        return last_decision_;
    }

    const double mspt = *t.mspt;
    const bool severe = t.workload_severe || memory_low || cpu_high || tps_low ||
                        mspt > target_mspt_ * kSevereLoadRatio;
    if (severe) {
        ramping_ = false;
        consecutive_headroom_ = 0;
        ++consecutive_pressure_;
        const bool must_pause = (limit_ <= min_areas_ && mspt >= max_mspt_) || memory_low;
        if (limit_ > min_areas_) {
            limit_ = std::max(min_areas_, limit_ / 2);
        }
        std::string reason = memory_low ? "low_memory" :
                             cpu_high ? "high_cpu" :
                             tps_low ? "low_tps" :
                             t.workload_severe ? "workload_governor_severe" : "severe_mspt";
        last_decision_ = {limit_, ceiling_, must_pause, must_pause ? "pause" : "halve", std::move(reason)};
        return last_decision_;
    }

    if (mspt > target_mspt_) {
        ramping_ = false;
        consecutive_headroom_ = 0;
        ++consecutive_pressure_;
        if (consecutive_pressure_ >= kMildPressureTicks && limit_ > min_areas_) {
            --limit_;
            last_decision_ = {limit_, ceiling_, false, "decrease", "above_target_mspt"};
        } else {
            last_decision_ = {limit_, ceiling_, false, "hold", "mild_pressure_hysteresis"};
        }
        return last_decision_;
    }

    consecutive_pressure_ = 0;
    const bool cpu_headroom = !t.cpu_pct_one_core.has_value() || *t.cpu_pct_one_core <= cpu_limit_pct_ * kHeadroomRatio;
    const bool tps_headroom = !t.tps.has_value() || *t.tps >= min_tps_;
    if (mspt <= target_mspt_ * kHeadroomRatio && cpu_headroom && tps_headroom) {
        ++consecutive_headroom_;
        if (consecutive_headroom_ >= kHeadroomRampTicks) {
            consecutive_headroom_ = 0;
            if (limit_ >= ceiling_ && ceiling_ < max_areas_) ++ceiling_;
            const int next = ramping_ ? std::min(ceiling_, limit_ * 2) : std::min(ceiling_, limit_ + 1);
            if (next > limit_) {
                limit_ = next;
                last_decision_ = {limit_, ceiling_, false, "ramp_up", "sustained_headroom"};
            } else {
                last_decision_ = {limit_, ceiling_, false, "hold", "at_ceiling"};
            }
        } else {
            last_decision_ = {limit_, ceiling_, false, "hold", "headroom_hysteresis"};
        }
        return last_decision_;
    }

    consecutive_headroom_ = 0;
    last_decision_ = {limit_, ceiling_, false, "hold", "within_target"};
    return last_decision_;
}

void PrepGovernor::notify_area_limit_reached(int occupied_areas) {
    const int clamped = std::max(min_areas_, occupied_areas);
    ceiling_ = std::min(ceiling_, clamped);
    limit_ = std::min(limit_, ceiling_);
    ramping_ = false;
    last_decision_ = {limit_, ceiling_, false, "clamp", "area_limit_reached"};
}

json PrepGovernor::status_json() const {
    return {
        {"min_areas", min_areas_},
        {"max_areas", max_areas_},
        {"ceiling", ceiling_},
        {"target_areas", limit_},
        {"target_mspt", target_mspt_},
        {"max_mspt", max_mspt_},
        {"min_tps", min_tps_},
        {"cpu_limit_pct", cpu_limit_pct_},
        {"ramping", ramping_},
        {"last_action", last_decision_.action},
        {"last_reason", last_decision_.reason},
    };
}

RateTracker::RateTracker(double window_seconds) : window_seconds_(std::max(1.0, window_seconds)) {}

void RateTracker::reset() { entries_.clear(); }

void RateTracker::prune(Clock::time_point now) const {
    while (!entries_.empty()) {
        const double age = std::chrono::duration<double>(now - entries_.front().time).count();
        if (age > window_seconds_) entries_.pop_front();
        else break;
    }
}

void RateTracker::record(Clock::time_point now, std::uint64_t chunks) {
    prune(now);
    entries_.push_back(Entry{now, chunks});
}

double RateTracker::cells_per_minute(Clock::time_point now) const {
    prune(now);
    if (entries_.empty()) return 0.0;
    const double span = std::max(1.0, std::chrono::duration<double>(now - entries_.front().time).count());
    return (static_cast<double>(entries_.size()) / span) * 60.0;
}

double RateTracker::chunks_per_minute(Clock::time_point now) const {
    prune(now);
    if (entries_.empty()) return 0.0;
    std::uint64_t total = 0;
    for (const auto &e : entries_) total += e.chunks;
    const double span = std::max(1.0, std::chrono::duration<double>(now - entries_.front().time).count());
    return (static_cast<double>(total) / span) * 60.0;
}

std::optional<double> RateTracker::eta_seconds(Clock::time_point now, std::uint64_t remaining_chunks) const {
    if (remaining_chunks == 0) return 0.0;
    const double cpm = chunks_per_minute(now);
    if (cpm <= 0.001) return std::nullopt;
    return (static_cast<double>(remaining_chunks) / cpm) * 60.0;
}

json ProgressRecord::to_json() const {
    json retries = json::object();
    for (const auto &[idx, count] : retry_counts) {
        retries[std::to_string(idx)] = count;
    }
    return {
        {"schema_version", schema_version},
        {"plan_hash", plan_hash},
        {"world", world},
        {"seed", seed},
        {"dimension", std::string(name(dimension))},
        {"state", std::string(name(state))},
        {"pause_reason", std::string(name(pause_reason))},
        {"user_paused", user_paused},
        {"persistence_stage", std::string(name(persistence_stage))},
        {"watermark_index", watermark_index},
        {"total_cells", total_cells},
        {"completed_cells", completed_cells},
        {"completed_chunks", completed_chunks},
        {"total_chunks", total_chunks},
        {"skipped_cells", skipped_cells},
        {"retry_counts", std::move(retries)},
        {"updated_epoch_ms", updated_epoch_ms},
        {"durable_generation_verified", nullptr},
    };
}

ProgressRecord ProgressRecord::from_json(const json &doc) {
    if (!doc.is_object()) throw std::runtime_error("Progress file is not a JSON object");
    ProgressRecord r;
    r.schema_version = read_bounded_int(doc, "schema_version", 1, kSchemaVersion, 0);
    if (r.schema_version != kSchemaVersion) throw std::runtime_error("Unsupported progress schema_version");
    r.plan_hash = doc.at("plan_hash").get<std::string>();
    if (r.plan_hash.size() != 64) throw std::runtime_error("Progress file contains invalid plan_hash length");
    r.world = doc.at("world").get<std::string>();
    if (r.world.empty()) throw std::runtime_error("Progress file contains empty world name");
    r.seed = read_bounded_i64(doc, "seed", std::numeric_limits<std::int64_t>::min(),
                              std::numeric_limits<std::int64_t>::max());
    const auto dim = parse_prep_dimension(doc.at("dimension").get<std::string>());
    const auto st = parse_prep_state(doc.at("state").get<std::string>());
    const auto pr = parse_pause_reason(doc.at("pause_reason").get<std::string>());
    const auto ps = parse_persistence_stage(doc.at("persistence_stage").get<std::string>());
    if (!dim || !st || !pr || !ps) throw std::runtime_error("Progress file contains invalid enum value");
    r.dimension = *dim;
    r.state = *st;
    r.pause_reason = *pr;
    r.persistence_stage = *ps;
    r.user_paused = read_bool(doc, "user_paused", false);
    r.watermark_index = doc.at("watermark_index").get<std::uint64_t>();
    r.total_cells = doc.at("total_cells").get<std::uint64_t>();
    r.completed_cells = doc.at("completed_cells").get<std::uint64_t>();
    r.completed_chunks = doc.at("completed_chunks").get<std::uint64_t>();
    r.total_chunks = doc.at("total_chunks").get<std::uint64_t>();
    if (r.completed_cells > r.total_cells || r.completed_chunks > r.total_chunks || r.watermark_index > r.total_cells) {
        throw std::runtime_error("Progress file contains inconsistent cell/chunk bounds");
    }
    if (doc.contains("skipped_cells")) {
        for (const auto &v : doc.at("skipped_cells")) {
            r.skipped_cells.push_back(v.get<std::uint64_t>());
        }
    }
    if (doc.contains("retry_counts") && doc.at("retry_counts").is_object()) {
        for (const auto &[k, v] : doc.at("retry_counts").items()) {
            const auto idx = parse_strict_u64_key(k);
            if (!v.is_number_integer()) throw std::runtime_error("Progress retry_counts value must be integer");
            r.retry_counts[idx] = v.get<int>();
        }
    }
    r.updated_epoch_ms = doc.value("updated_epoch_ms", std::int64_t{0});
    return r;
}

json RecoveryAssessment::to_json() const {
    return {
        {"recovery_state", std::string(name(state))},
        {"reason", reason},
        {"has_record", record.has_value()},
        {"record", record ? record->to_json() : json(nullptr)},
        {"durable_generation_verified", nullptr},
    };
}

AtomicProgressStore::AtomicProgressStore(fs::path file) : path_(std::move(file)) {}

void AtomicProgressStore::save(const ProgressRecord &record) const {
    if (path_.empty()) return;
    if (const auto parent = path_.parent_path(); !parent.empty()) {
        fs::create_directories(parent);
    }
    const auto tmp = fs::path(path_.string() + ".eo.tmp");
    const std::string payload = record.to_json().dump(2) + "\n";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("Cannot open temporary progress file for writing");
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        out.flush();
        if (!out) {
            out.close();
            std::error_code ignored;
            fs::remove(tmp, ignored);
            throw std::runtime_error("Failed writing temporary progress file");
        }
    }
    // Validate written JSON before replacing the last known valid progress file.
    try {
        const auto raw = read_bounded(tmp, 16 * 1024 * 1024);
        (void)ProgressRecord::from_json(json::parse(raw));
    } catch (...) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        throw;
    }
    atomic_replace_file(tmp, path_);
}

std::optional<ProgressRecord> AtomicProgressStore::load() const {
    if (path_.empty()) return std::nullopt;
    std::error_code ec;
    if (!fs::exists(path_, ec) || ec) return std::nullopt;
    const auto raw = read_bounded(path_, 16 * 1024 * 1024);
    return ProgressRecord::from_json(json::parse(raw));
}

void AtomicProgressStore::remove() const {
    if (path_.empty()) return;
    std::error_code ec;
    fs::remove(path_, ec);
    fs::remove(fs::path(path_.string() + ".eo.tmp"), ec);
}

RecoveryAssessment AtomicProgressStore::evaluate_recovery(std::string_view active_world,
                                                          std::int64_t active_seed,
                                                          bool runtime_capable,
                                                          std::string_view expected_plan_hash,
                                                          std::optional<PrepDimension> expected_dimension) const {
    RecoveryAssessment res;
    if (path_.empty()) return res;
    std::error_code ec;
    if (!fs::exists(path_, ec) || ec) return res;
    try {
        auto rec = load();
        if (!rec) return res;
        res.record = *rec;
        if (rec->state == PrepState::Completed) {
            res.state = RecoveryState::Completed;
            res.reason = "Previous operation finished observing all target chunks.";
        } else if (rec->state == PrepState::Canceled) {
            res.state = RecoveryState::Canceled;
            res.reason = "Previous operation was explicitly canceled.";
        } else if (rec->world != active_world || rec->seed != active_seed) {
            res.state = RecoveryState::BlockedWorldMismatch;
            res.reason = "Persisted progress world name or seed differs from the active world.";
        } else if (expected_dimension && rec->dimension != *expected_dimension) {
            res.state = RecoveryState::BlockedWorldMismatch;
            res.reason = "Persisted progress dimension differs from the requested plan dimension.";
        } else if (!runtime_capable) {
            res.state = RecoveryState::BlockedCapability;
            res.reason = "Current runtime does not satisfy required capability gates for resumption.";
        } else if (!expected_plan_hash.empty() && rec->plan_hash != expected_plan_hash) {
            res.state = RecoveryState::AwaitingConfirmation;
            res.reason = "Active plan hash differs from persisted progress; operator confirmation required.";
        } else {
            res.state = RecoveryState::SafeToResume;
            res.reason = "Persisted progress matches active world, seed, and runtime capability.";
        }
    } catch (const std::exception &e) {
        res.state = RecoveryState::CorruptedProgress;
        res.reason = std::string("Progress file failed integrity validation: ") + e.what();
    }
    return res;
}

AsyncProgressWriter::~AsyncProgressWriter() {
    stop();
}

void AsyncProgressWriter::set_path(const fs::path &path) {
    flush();
    std::lock_guard lock(mutex_);
    path_ = path;
}

void AsyncProgressWriter::ensure_started_locked() {
    if (started_) return;
    stopping_ = false;
    started_ = true;
    thread_ = std::thread([this] { loop(); });
}

void AsyncProgressWriter::enqueue(ProgressRecord record) {
    {
        std::lock_guard lock(mutex_);
        if (path_.empty()) return;
        ensure_started_locked();
        pending_ = std::move(record);
        ++latest_seq_;
    }
    cv_.notify_one();
}

void AsyncProgressWriter::flush() {
    std::unique_lock lock(mutex_);
    if (!started_) return;
    const auto target = latest_seq_;
    done_cv_.wait(lock, [this, target] { return !pending_.has_value() && written_seq_ >= target; });
}

void AsyncProgressWriter::stop() {
    std::thread to_join;
    {
        std::lock_guard lock(mutex_);
        if (!started_) return;
        stopping_ = true;
        to_join = std::move(thread_);
        started_ = false;
    }
    cv_.notify_all();
    if (to_join.joinable()) to_join.join();
}

std::string AsyncProgressWriter::last_error() const {
    std::lock_guard lock(mutex_);
    return last_error_;
}

std::uint64_t AsyncProgressWriter::written_count() const {
    std::lock_guard lock(mutex_);
    return written_count_;
}

void AsyncProgressWriter::loop() {
    for (;;) {
        ProgressRecord snap;
        std::uint64_t seq = 0;
        fs::path path;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || pending_.has_value(); });
            if (!pending_.has_value() && stopping_) return;
            snap = std::move(*pending_);
            pending_.reset();
            seq = latest_seq_;
            path = path_;
        }
        std::string err;
        try {
            AtomicProgressStore store(path);
            store.save(snap);
        } catch (const std::exception &e) {
            err = e.what();
        }
        {
            std::lock_guard lock(mutex_);
            written_seq_ = seq;
            if (err.empty()) {
                ++written_count_;
            } else {
                last_error_ = std::move(err);
            }
            if (!pending_.has_value() && written_seq_ >= latest_seq_) {
                done_cv_.notify_all();
            }
        }
    }
}

WorldPreparationManager::WorldPreparationManager()
    : rate_tracker_(120.0) {}

WorldPreparationManager::~WorldPreparationManager() {
    async_writer_.stop();
}

void WorldPreparationManager::set_async_persistence(bool enabled) {
    if (!enabled) flush_persistence();
    async_persistence_ = enabled;
}

void WorldPreparationManager::flush_persistence() {
    async_writer_.flush();
}

void WorldPreparationManager::apply_config(const Config::WorldPrepConfig &cfg) {
    config_ = cfg;
    max_history_ = static_cast<std::size_t>(std::clamp(cfg.max_history, 4, 64));
    while (history_.size() > max_history_) history_.pop_front();
    governor_.configure(1, cfg.max_areas, cfg.target_mspt, cfg.max_mspt, cfg.min_tps, cfg.cpu_limit_pct);
    sync_policy_state();
}

void WorldPreparationManager::set_storage_folder(const fs::path &folder) {
    flush_persistence();
    storage_folder_ = folder;
    const auto p = folder.empty() ? fs::path{} : (folder / "world-preparation-progress.json");
    progress_store_.set_path(p);
    async_writer_.set_path(p);
}

void WorldPreparationManager::register_policies(OptimizationPolicyEngine &engine) {
    policies_ = &engine;
    OptimizationPolicyEntry sched;
    sched.id = "world-prep-scheduler";
    sched.description = "Unified Chunkize-derived spiral ticking-area world preparation scheduler (loaded-chunk observation; Gate B open).";
    sched.runtime_requirements = "Primary server thread, Endstone tickingarea command, ChunkLoadEvent, verified world/seed";
    sched.safety_level = "assisted";
    sched.rollback_instructions = "Run /eo pregenerate cancel to remove all eo_prep* ticking areas and clear active state.";
    sched.configured_mode = config_.enabled ? PolicyMode::OptIn : PolicyMode::Disabled;
    sched.runtime_state = active_ ? "active" : "idle";
    sched.active = active_;
    sched.validated = true;
    engine.register_policy(std::move(sched));

    OptimizationPolicyEntry gov;
    gov.id = "world-prep-adaptive-governor";
    gov.description = "Adaptive MSPT/TPS/CPU/memory hysteresis governor scaling concurrent eo_prep0..9 slots.";
    gov.runtime_requirements = "Sampled MSPT/TPS/CPU telemetry";
    gov.safety_level = "safe";
    gov.rollback_instructions = "Disable world_preparation or reduce world_preparation.max_areas to 1.";
    gov.configured_mode = config_.enabled ? PolicyMode::Enabled : PolicyMode::Disabled;
    gov.runtime_state = active_ ? "active" : "idle";
    gov.active = active_;
    gov.validated = true;
    engine.register_policy(std::move(gov));
}

void WorldPreparationManager::sync_policy_state() {
    if (!policies_) return;
    const std::string_view rstate = !config_.enabled ? "disabled" :
                                    active_ ? (state_ == PrepState::Paused ? "paused" : "active") : "idle";
    policies_->set_runtime_active("world-prep-scheduler", active_ && config_.enabled, rstate);
    policies_->set_runtime_active("world-prep-adaptive-governor", active_ && config_.enabled, rstate);
}

WorldPrepPlan WorldPreparationManager::plan_operation(const WorldPrepPlanSpec &spec) {
    auto plan = build_world_prep_plan(spec);
    if (!active_) {
        plan_ = plan;
        state_ = PrepState::Planned;
        persistence_stage_ = PersistenceStage::Planned;
    }
    return plan;
}

void WorldPreparationManager::start(const WorldPrepPlan &plan,
                                    std::string_view active_world,
                                    std::int64_t active_seed,
                                    std::size_t online_players,
                                    std::uintmax_t available_disk_bytes,
                                    bool runtime_capable,
                                    Clock::time_point now) {
    if (!config_.enabled)
        throw std::runtime_error("World preparation is disabled in configuration");
    if (active_)
        throw std::runtime_error("A world preparation operation is already active");
    if (!runtime_capable)
        throw std::runtime_error("Current runtime does not satisfy world preparation capability requirements");
    if (plan.spec.world != active_world || plan.spec.seed != active_seed)
        throw std::runtime_error("Active world name or seed differs from the confirmed plan");
    if (plan.spec.pause_on_players && online_players > 0)
        throw std::runtime_error("Start during a maintenance window with no online players");
    const std::uintmax_t required = kMinFreeDiskBytes + plan.spec.disk_budget_mib * 1024ULL * 1024ULL;
    if (available_disk_bytes == std::uintmax_t(-1) || available_disk_bytes < required)
        throw std::runtime_error("Insufficient free volume space for disk budget and 256 MiB reserve");

    plan_ = plan;
    governor_.configure(1, std::min(kMaxHardwareSlots, plan.spec.max_areas),
                        plan.spec.target_mspt, plan.spec.max_mspt,
                        plan.spec.min_tps, plan.spec.cpu_limit_pct);
    rate_tracker_.reset();
    initial_disk_bytes_ = available_disk_bytes;
    next_cell_index_ = 0;
    watermark_index_ = 0;
    completed_cells_ = 0;
    completed_chunks_ = 0;
    retry_queue_.clear();
    retry_counts_.clear();
    skipped_cells_.clear();
    slots_.clear();
    completed_cell_set_.clear();
    players_cleared_at_.reset();
    last_governor_eval_.reset();
    user_paused_ = false;
    save_held_by_optimizer_ = false;
    last_error_.clear();
    last_note_ = "Operation started; waiting for headroom";
    pause_reason_ = PauseReason::None;
    persistence_stage_ = PersistenceStage::Queued;
    active_ = true;
    state_ = plan.cells.empty() ? PrepState::Completed : PrepState::Queued;
    if (plan.cells.empty()) {
        active_ = false;
        persistence_stage_ = PersistenceStage::LoadedObserved;
        push_history(PrepState::Completed, "Empty plan completed immediately");
    } else {
        (void)now;
        persist_progress();
    }
    sync_policy_state();
}

bool WorldPreparationManager::on_chunk_load(std::string_view dimension_name, std::int64_t cx, std::int64_t cz) {
    if (!active_ || !plan_) return false;
    if (dimension_name != name(plan_->spec.dimension)) return false;
    bool matched = false;
    for (auto &slot : slots_) {
        if (slot.bounds.contains(cx, cz)) {
            if (slot.loaded_chunks.emplace(cx, cz).second) {
                matched = true;
                if (slot.stage == PersistenceStage::Requested)
                    slot.stage = PersistenceStage::Loading;
            }
        }
    }
    return matched;
}

std::string WorldPreparationManager::allocate_slot_name(
    int &out_slot_index,
    const std::array<bool, kMaxHardwareSlots> &blocked) const {
    std::array<bool, kMaxHardwareSlots> used = blocked;
    for (const auto &s : slots_) {
        if (s.slot_index >= 0 && s.slot_index < kMaxHardwareSlots) used[static_cast<std::size_t>(s.slot_index)] = true;
    }
    for (int i = 0; i < kMaxHardwareSlots; ++i) {
        if (!used[static_cast<std::size_t>(i)]) {
            out_slot_index = i;
            return std::format("eo_prep{}", i);
        }
    }
    out_slot_index = -1;
    return {};
}

bool WorldPreparationManager::remove_all_slots(const CommandDispatcher &dispatch, bool throw_on_error) {
    if (!plan_) {
        slots_.clear();
        return true;
    }
    bool ok = true;
    for (const auto &slot : slots_) {
        const auto cmd = build_remove_tickingarea_command(plan_->spec.dimension, slot.slot_name);
        const bool removed = dispatch ? dispatch(cmd) : true;
        if (!removed) {
            ok = false;
            last_error_ = "Failed to remove ticking area " + slot.slot_name;
            if (throw_on_error) throw std::runtime_error(last_error_);
        }
    }
    slots_.clear();
    return ok;
}

void WorldPreparationManager::release_save_hold_if_owned(const CommandDispatcher &dispatch) {
    if (!save_held_by_optimizer_) return;
    if (dispatch) (void)dispatch("save resume");
    save_held_by_optimizer_ = false;
}

void WorldPreparationManager::enter_pause(PauseReason reason, bool user_initiated,
                                          const CommandDispatcher &dispatch, std::string_view note) {
    if (!active_) return;
    // Preserve interrupted in-flight cells at the front of retry_queue_ so pause/resume
    // never drops cells or stalls watermark_index_.
    for (auto it = slots_.rbegin(); it != slots_.rend(); ++it) {
        const auto cell_idx = it->cell_index;
        if (!completed_cell_set_.contains(cell_idx) &&
            std::find(retry_queue_.begin(), retry_queue_.end(), cell_idx) == retry_queue_.end()) {
            retry_queue_.push_front(cell_idx);
        }
    }
    (void)remove_all_slots(dispatch, false);
    release_save_hold_if_owned(dispatch);
    if (user_initiated) user_paused_ = true;
    pause_reason_ = reason;
    state_ = PrepState::Paused;
    last_note_ = std::string(note);
    persist_progress(true);
    sync_policy_state();
}

void WorldPreparationManager::pause(const CommandDispatcher &dispatch, std::string_view detail) {
    if (!active_) return;
    enter_pause(PauseReason::UserPaused, true, dispatch, detail);
}

void WorldPreparationManager::resume() {
    if (!active_ || state_ != PrepState::Paused) return;
    user_paused_ = false;
    pause_reason_ = PauseReason::None;
    players_cleared_at_.reset();
    last_governor_eval_.reset();
    state_ = PrepState::Queued;
    last_note_ = "Resumed by operator";
    persist_progress();
    sync_policy_state();
}

void WorldPreparationManager::finish_operation(PrepState final_state, const CommandDispatcher &dispatch,
                                               std::string_view note) {
    if (!active_ && state_ == final_state) return;
    (void)remove_all_slots(dispatch, false);
    release_save_hold_if_owned(dispatch);
    active_ = false;
    user_paused_ = false;
    pause_reason_ = PauseReason::None;
    state_ = final_state;
    if (final_state == PrepState::Completed) {
        if (persistence_stage_ != PersistenceStage::SaveRequested) {
            persistence_stage_ = PersistenceStage::LoadedObserved;
        }
    } else if (final_state == PrepState::Canceled) {
        persistence_stage_ = PersistenceStage::Canceled;
    } else if (final_state == PrepState::Failed) {
        persistence_stage_ = PersistenceStage::Failed;
    }
    last_note_ = std::string(note);
    push_history(final_state, note);
    persist_progress(true);
    sync_policy_state();
}

void WorldPreparationManager::cancel(const CommandDispatcher &dispatch, std::string_view final_note) {
    if (!active_) {
        release_save_hold_if_owned(dispatch);
        return;
    }
    finish_operation(PrepState::Canceled, dispatch, final_note);
}

void WorldPreparationManager::tick(const WorldPrepTickInput &input, const CommandDispatcher &dispatch) {
    if (!active_ || !plan_) return;

    // 1. Validate runtime capability, world name, and exact seed.
    if (!input.runtime_capable) {
        enter_pause(PauseReason::RuntimeUnavailable, false, dispatch, "Runtime capability lost");
        return;
    }
    if (input.active_world != plan_->spec.world || input.active_seed != plan_->spec.seed) {
        last_error_ = "Active world name or seed changed during operation";
        finish_operation(PrepState::Failed, dispatch, last_error_);
        return;
    }

    // 2. Disk-space budget guard.
    const std::uintmax_t budget_bytes = plan_->spec.disk_budget_mib * 1024ULL * 1024ULL;
    const bool disk_exhausted =
        input.available_disk_bytes == std::uintmax_t(-1) ||
        input.available_disk_bytes < kMinFreeDiskBytes ||
        (input.available_disk_bytes < initial_disk_bytes_ &&
         initial_disk_bytes_ - input.available_disk_bytes >= budget_bytes);
    if (disk_exhausted) {
        last_error_ = "Disk space reserve or configured disk budget reached";
        finish_operation(PrepState::Failed, dispatch, last_error_);
        return;
    }

    // 3. Respect manual user pause unconditionally — auto-recovery MUST NEVER override it.
    if (user_paused_) {
        return;
    }

    // 4. Player-online pause & delayed auto-resume.
    if (plan_->spec.pause_on_players) {
        if (input.online_players > 0) {
            players_cleared_at_.reset();
            if (state_ != PrepState::Paused || pause_reason_ != PauseReason::PlayerOnline) {
                enter_pause(PauseReason::PlayerOnline, false, dispatch, "Paused while players are online");
            }
            return;
        }
        if (state_ == PrepState::Paused && pause_reason_ == PauseReason::PlayerOnline) {
            if (!players_cleared_at_) players_cleared_at_ = input.now;
            const auto waited = std::chrono::duration<double>(input.now - *players_cleared_at_).count();
            if (waited < static_cast<double>(plan_->spec.resume_delay_seconds)) return;
            pause_reason_ = PauseReason::None;
            players_cleared_at_.reset();
            state_ = PrepState::Queued;
            last_note_ = "Auto-resumed after player-clear delay";
        }
    }

    // 5. Evaluate adaptive governor at most once per ~1 s so fast scheduler ticks (e.g. 5 ticks / 250 ms)
    //    preserve the 1 s hysteresis ramp/clamp timing.
    const bool eval_governor = !last_governor_eval_ ||
        std::chrono::duration<double>(input.now - *last_governor_eval_).count() >= 0.95;
    if (eval_governor) {
        last_governor_eval_ = input.now;
        governor_.evaluate(GovernorTelemetry{
            input.mspt,
            input.tps,
            input.cpu_pct_one_core,
            input.available_memory_ratio,
            input.workload_severe,
        });
    }
    const auto &decision = governor_.last_decision();
    if (decision.should_pause) {
        enter_pause(PauseReason::PerformanceSafety, false, dispatch,
                    "Paused by performance safety governor: " + decision.reason);
        return;
    }
    if (state_ == PrepState::Paused && pause_reason_ == PauseReason::PerformanceSafety) {
        // Recover only when MSPT is safely below target and TPS/CPU have headroom.
        const bool ok_mspt = input.mspt.has_value() && *input.mspt <= plan_->spec.target_mspt;
        const bool ok_tps = !input.tps.has_value() || *input.tps >= plan_->spec.min_tps;
        if (!ok_mspt || !ok_tps) return;
        pause_reason_ = PauseReason::None;
        state_ = PrepState::Queued;
        last_note_ = "Auto-resumed after performance recovery";
    }
    if (state_ == PrepState::Paused) return;

    // 6. Fold in any already-loaded chunk snapshot supplied by caller.
    if (!input.observed_loaded_chunks.empty()) {
        for (const auto &[cx, cz] : input.observed_loaded_chunks) {
            for (auto &slot : slots_) {
                if (slot.bounds.contains(cx, cz)) {
                    if (slot.loaded_chunks.emplace(cx, cz).second &&
                        slot.stage == PersistenceStage::Requested) {
                        slot.stage = PersistenceStage::Loading;
                    }
                }
            }
        }
    }

    // 7. Advance active slots (LoadedObserved -> Settling -> SaveRequested -> remove slot).
    bool progress_changed = false;
    bool any_settling = false;
    // BDS defers tickingarea name reclamation until the following tick; avoid
    // reusing a slot name removed during this same tick (HIGH #6 live BDS fix).
    std::array<bool, kMaxHardwareSlots> removed_this_tick{};
    for (auto it = slots_.begin(); it != slots_.end();) {
        auto &slot = *it;
        if (slot.loaded_chunks.size() >= slot.expected_chunks && !slot.all_loaded_at) {
            slot.all_loaded_at = input.now;
            slot.stage = PersistenceStage::LoadedObserved;
            slot.settle_until = input.now + std::chrono::seconds(plan_->spec.settle_seconds);
        }

        if (slot.all_loaded_at) {
            if (plan_->spec.settle_seconds > 0 && slot.settle_until && input.now < *slot.settle_until) {
                slot.stage = PersistenceStage::Settling;
                any_settling = true;
                ++it;
                continue;
            }
            // Mark SaveRequested honestly — NEVER claim SaveConfirmed or Persisted without Gate B proof.
            slot.stage = PersistenceStage::SaveRequested;
            persistence_stage_ = PersistenceStage::SaveRequested;
            const auto rm_cmd = build_remove_tickingarea_command(plan_->spec.dimension, slot.slot_name);
            if (dispatch && !dispatch(rm_cmd)) {
                last_error_ = "Failed to remove completed ticking area " + slot.slot_name;
                finish_operation(PrepState::Failed, dispatch, last_error_);
                return;
            }
            if (slot.slot_index >= 0 && slot.slot_index < kMaxHardwareSlots) {
                removed_this_tick[static_cast<std::size_t>(slot.slot_index)] = true;
            }
            completed_cell_set_.insert(slot.cell_index);
            ++completed_cells_;
            completed_chunks_ += slot.expected_chunks;
            rate_tracker_.record(input.now, slot.expected_chunks);
            while (completed_cell_set_.contains(watermark_index_)) {
                ++watermark_index_;
            }
            it = slots_.erase(it);
            progress_changed = true;
            continue;
        }

        const auto age_s = std::chrono::duration<double>(input.now - slot.requested_at).count();
        if (age_s >= static_cast<double>(plan_->spec.cell_timeout_seconds)) {
            const auto rm_cmd = build_remove_tickingarea_command(plan_->spec.dimension, slot.slot_name);
            if (dispatch) (void)dispatch(rm_cmd);
            if (slot.slot_index >= 0 && slot.slot_index < kMaxHardwareSlots) {
                removed_this_tick[static_cast<std::size_t>(slot.slot_index)] = true;
            }
            const auto cell_idx = slot.cell_index;
            const int retries = ++retry_counts_[cell_idx];
            it = slots_.erase(it);
            if (retries <= plan_->spec.max_retries) {
                retry_queue_.push_back(cell_idx);
                last_note_ = std::format("Cell {} timed out; queued retry {}/{}",
                                         cell_idx, retries, plan_->spec.max_retries);
            } else {
                skipped_cells_.push_back(cell_idx);
                completed_cell_set_.insert(cell_idx);
                while (completed_cell_set_.contains(watermark_index_)) {
                    ++watermark_index_;
                }
                last_note_ = std::format("Cell {} exceeded {} retries; skipped",
                                         cell_idx, plan_->spec.max_retries);
            }
            progress_changed = true;
            continue;
        }
        ++it;
    }

    // 8. Dispatch new slots up to governor target while work remains.
    const int desired_slots = std::clamp(decision.target_areas, 1, kMaxHardwareSlots);
    while (static_cast<int>(slots_.size()) < desired_slots) {
        std::optional<std::uint64_t> next_idx;
        if (!retry_queue_.empty()) {
            next_idx = retry_queue_.front();
            retry_queue_.pop_front();
        } else if (next_cell_index_ < plan_->cells.size()) {
            next_idx = next_cell_index_++;
        }
        if (!next_idx) break;

        int slot_num = -1;
        const std::string slot_name = allocate_slot_name(slot_num, removed_this_tick);
        if (slot_num < 0) break;

        const auto &cell = plan_->cells[static_cast<std::size_t>(*next_idx)];
        const auto add_cmd = build_add_tickingarea_command(plan_->spec.dimension, cell.bounds, slot_name);
        const bool ok = dispatch ? dispatch(add_cmd) : true;
        if (!ok) {
            if (!slots_.empty()) {
                // Re-queue cell and clamp governor ceiling (likely BDS ticking-area limit reached).
                retry_queue_.push_front(*next_idx);
                governor_.notify_area_limit_reached(static_cast<int>(slots_.size()));
                last_note_ = "Server rejected additional ticking area; clamped slot ceiling";
                break;
            }
            last_error_ = "Server rejected the temporary ticking area";
            finish_operation(PrepState::Failed, dispatch, last_error_);
            return;
        }

        ActiveSlot slot;
        slot.slot_index = slot_num;
        slot.slot_name = slot_name;
        slot.cell_index = *next_idx;
        slot.bounds = cell.bounds;
        slot.expected_chunks = cell.chunk_count;
        slot.stage = PersistenceStage::Requested;
        slot.requested_at = input.now;
        slot.attempt = retry_counts_.contains(*next_idx) ? (retry_counts_.at(*next_idx) + 1) : 1;
        slots_.push_back(std::move(slot));
        persistence_stage_ = PersistenceStage::Requested;
        progress_changed = true;
    }

    // 9. Determine state / completion.
    if (slots_.empty() && retry_queue_.empty() && next_cell_index_ >= plan_->cells.size()) {
        finish_operation(PrepState::Completed, dispatch,
                         "All target chunks observed loaded (durable persistence unverified — Gate B open)");
        return;
    }

    state_ = any_settling ? PrepState::Settling : PrepState::Running;
    if (progress_changed) persist_progress();
    sync_policy_state();
}

RecoveryAssessment WorldPreparationManager::inspect_recovery(std::string_view active_world,
                                                             std::int64_t active_seed,
                                                             bool runtime_capable) const {
    const std::string expected_hash = plan_ ? plan_->plan_hash : std::string{};
    const std::optional<PrepDimension> expected_dim = plan_ ? std::optional<PrepDimension>(plan_->spec.dimension) : std::nullopt;
    return progress_store_.evaluate_recovery(active_world, active_seed, runtime_capable, expected_hash, expected_dim);
}

void WorldPreparationManager::clear_recovery() {
    flush_persistence();
    progress_store_.remove();
}

void WorldPreparationManager::persist_progress(bool force_sync) {
    if (storage_folder_.empty() || !plan_) return;
    ProgressRecord rec;
    rec.plan_hash = plan_->plan_hash;
    rec.world = plan_->spec.world;
    rec.seed = plan_->spec.seed;
    rec.dimension = plan_->spec.dimension;
    rec.state = state_;
    rec.pause_reason = pause_reason_;
    rec.user_paused = user_paused_;
    rec.persistence_stage = persistence_stage_;
    rec.watermark_index = watermark_index_;
    rec.total_cells = plan_->cells.size();
    rec.completed_cells = completed_cells_;
    rec.completed_chunks = completed_chunks_;
    rec.total_chunks = plan_->total_chunks;
    rec.skipped_cells = skipped_cells_;
    rec.retry_counts = retry_counts_;
    rec.updated_epoch_ms = epoch_ms_now();
    if (async_persistence_ && !force_sync) {
        async_writer_.enqueue(std::move(rec));
        return;
    }
    if (async_persistence_ && force_sync) {
        async_writer_.enqueue(std::move(rec));
        async_writer_.flush();
        if (const auto err = async_writer_.last_error(); !err.empty()) {
            last_error_ = "Progress save failed (previous file preserved): " + err;
        }
        return;
    }
    try {
        progress_store_.save(rec);
    } catch (const std::exception &e) {
        last_error_ = std::string("Progress save failed (previous file preserved): ") + e.what();
    }
}

void WorldPreparationManager::push_history(PrepState final_state, std::string_view note) {
    if (!plan_) return;
    PrepHistoryEntry e;
    e.plan_hash = plan_->plan_hash;
    e.world = plan_->spec.world;
    e.dimension = std::string(name(plan_->spec.dimension));
    e.final_state = std::string(name(final_state));
    e.completed_cells = completed_cells_;
    e.total_cells = plan_->cells.size();
    e.completed_chunks = completed_chunks_;
    e.total_chunks = plan_->total_chunks;
    e.skipped_cells = skipped_cells_.size();
    e.finished_epoch_ms = epoch_ms_now();
    e.note = std::string(note);
    history_.push_back(std::move(e));
    while (history_.size() > max_history_) history_.pop_front();
}

std::uint64_t WorldPreparationManager::remaining_chunks() const {
    if (!plan_ || completed_chunks_ >= plan_->total_chunks) return 0;
    return plan_->total_chunks - completed_chunks_;
}

json WorldPreparationManager::status_json(Clock::time_point now) const {
    const auto rem = remaining_chunks();
    const auto eta = active_ ? rate_tracker_.eta_seconds(now, rem) : std::nullopt;
    return {
        {"schema_version", 2},
        {"subsystem", "chunkize_world_preparation"},
        {"active", active_},
        {"state", std::string(name(state_))},
        {"pause_reason", std::string(name(pause_reason_))},
        {"user_paused", user_paused_},
        {"persistence_stage", std::string(name(persistence_stage_))},
        {"save_held_by_optimizer", save_held_by_optimizer_},
        {"world", plan_ ? json(plan_->spec.world) : json(nullptr)},
        {"dimension", plan_ ? json(std::string(name(plan_->spec.dimension))) : json("overworld")},
        {"plan_hash", plan_ ? json(plan_->plan_hash) : json(nullptr)},
        {"loaded_targets_observed", completed_chunks_},
        {"targets", plan_ ? json(plan_->total_chunks) : json(0)},
        {"completed_cells", completed_cells_},
        {"total_cells", plan_ ? json(plan_->cells.size()) : json(0)},
        {"watermark_index", watermark_index_},
        {"active_slots", slots_.size()},
        {"retry_queue", retry_queue_.size()},
        {"skipped_cells", skipped_cells_.size()},
        {"chunks_per_minute", active_ ? rate_tracker_.chunks_per_minute(now) : 0.0},
        {"eta_seconds", eta ? json(*eta) : json(nullptr)},
        {"governor", governor_.status_json()},
        {"last_note", last_note_},
        {"last_error", last_error_.empty() ? json(nullptr) : json(last_error_)},
        {"last_async_error", [&]() {
            const auto err = async_writer_.last_error();
            return err.empty() ? json(nullptr) : json(err);
        }()},
        {"async_persistence", async_persistence_},
        {"gate_b_status", "open"},
        {"durable_generation_verified", nullptr},
    };
}

json WorldPreparationManager::progress_json(Clock::time_point now) const {
    auto doc = status_json(now);
    const std::uint64_t total_chunks = plan_ ? plan_->total_chunks : 0;
    const double pct = total_chunks > 0 ? (100.0 * static_cast<double>(completed_chunks_) / static_cast<double>(total_chunks)) : 0.0;
    doc["percent_observed"] = std::min(100.0, pct);
    doc["cells_per_minute"] = active_ ? rate_tracker_.cells_per_minute(now) : 0.0;
    return doc;
}

json WorldPreparationManager::areas_json() const {
    json list = json::array();
    for (const auto &s : slots_) {
        list.push_back({
            {"slot_index", s.slot_index},
            {"slot_name", s.slot_name},
            {"cell_index", s.cell_index},
            {"bounds", {{"min_x", s.bounds.min_x}, {"min_z", s.bounds.min_z},
                        {"max_x", s.bounds.max_x}, {"max_z", s.bounds.max_z}}},
            {"loaded_chunks", s.loaded_chunks.size()},
            {"expected_chunks", s.expected_chunks},
            {"stage", std::string(name(s.stage))},
            {"attempt", s.attempt},
        });
    }
    return {
        {"schema_version", 1},
        {"active_slots", std::move(list)},
        {"target_slots", governor_.target_areas()},
        {"ceiling_slots", governor_.ceiling()},
        {"durable_generation_verified", nullptr},
    };
}

json WorldPreparationManager::retries_json() const {
    json counts = json::object();
    for (const auto &[idx, c] : retry_counts_) counts[std::to_string(idx)] = c;
    return {
        {"schema_version", 1},
        {"queued_retries", retry_queue_.size()},
        {"retry_counts", std::move(counts)},
        {"skipped_cells", skipped_cells_},
    };
}

json WorldPreparationManager::recovery_json(std::string_view active_world,
                                            std::int64_t active_seed,
                                            bool runtime_capable) const {
    return inspect_recovery(active_world, active_seed, runtime_capable).to_json();
}

json WorldPreparationManager::history_json() const {
    json items = json::array();
    for (const auto &h : history_) {
        items.push_back({
            {"plan_hash", h.plan_hash},
            {"world", h.world},
            {"dimension", h.dimension},
            {"final_state", h.final_state},
            {"completed_cells", h.completed_cells},
            {"total_cells", h.total_cells},
            {"completed_chunks", h.completed_chunks},
            {"total_chunks", h.total_chunks},
            {"skipped_cells", h.skipped_cells},
            {"finished_epoch_ms", h.finished_epoch_ms},
            {"note", h.note},
        });
    }
    return {{"schema_version", 1}, {"max_history", max_history_}, {"entries", std::move(items)}};
}

json WorldPreparationManager::about_json() {
    return {
        {"subsystem", "Endstone Optimizer World Preparation"},
        {"derived_from", "Chunkize v2.0.0 (native C++20 port and extensions)"},
        {"upstream_author", "ozz (ozorical)"},
        {"upstream_repo", "https://github.com/ozorical/Chunkize"},
        {"upstream_commit", "15aa3b39076f1dfda2408cfdb0156698270747f6"},
        {"license", "MIT License (Copyright (c) 2026 ozz)"},
        {"acknowledgment", "Thank you to ozz (ozorical) for the open-source Chunkize spiral planning and adaptive MSPT governor design."},
        {"notices", "See THIRD-PARTY-NOTICES.md and THIRD-PARTY-NOTICES.txt"},
        {"durable_generation_verified", nullptr},
    };
}

} // namespace eo
