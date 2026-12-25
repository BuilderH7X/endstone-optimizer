#include "optimizer/Pregeneration.hpp"

#include <endstone/command/console_command_sender.h>
#include <endstone/level/chunk.h>
#include <endstone/level/dimension.h>
#include <endstone/level/level.h>

#include <algorithm>
#include <fstream>
#include <format>
#include <limits>
#include <random>
#include <stdexcept>

namespace eo {
using nlohmann::json;
namespace fs = std::filesystem;
namespace {
constexpr std::uintmax_t mib = 1024 * 1024;

int bounded(const json &data, const char *key, int lower, int upper) {
    const auto &v = data.at(key);
    if (!v.is_number_integer() || v < lower || v > upper) throw std::runtime_error(std::string("Invalid ") + key);
    return v.get<int>();
}
}

endstone::Level *Pregeneration::level(endstone::Server &server) const {
    if (!server.isPrimaryThread()) throw std::runtime_error("Pregeneration requires the owner thread");
    const auto *current = server.getLevel();
    if (!current || current->getName() != world_ || current->getSeed() != seed_)
        throw std::runtime_error("Active world name or seed differs from the confirmed plan");
    return server.getLevel();
}

void Pregeneration::start(endstone::Server &server, const fs::path &folder) {
    if (running_) throw std::runtime_error("A pregeneration operation is already active");
    if (!server.getOnlinePlayers().empty()) throw std::runtime_error("Start during a maintenance window with no players");
    const auto plan = json::parse(read_bounded(folder / "pregeneration.json", 16384));
    if (plan.at("dimension") != "overworld" || !plan.at("seed").is_number_integer() ||
        (plan.at("seed").is_number_unsigned() && plan.at("seed") > std::numeric_limits<std::int64_t>::max()))
        throw std::runtime_error("The plan requires an exact seed and the Overworld dimension");
    world_ = plan.at("world").get<std::string>();
    seed_ = plan.at("seed").get<std::int64_t>();
    if (!level(server)->getDimension("overworld")) throw std::runtime_error("Overworld unavailable");
    x_ = bounded(plan, "chunk_x", -1000000, 1000000);
    z_ = bounded(plan, "chunk_z", -1000000, 1000000);
    width_ = bounded(plan, "width", 1, 16);
    depth_ = bounded(plan, "depth", 1, 16);
    disk_budget_ = mib * bounded(plan, "disk_budget_mib", 16, 2048);
    cpu_limit_ = bounded(plan, "cpu_percent_one_core", 25, 6400);
    mspt_limit_ = bounded(plan, "mspt_limit", 10, 48);
    const auto directory = fs::path(std::u8string(world_.begin(), world_.end()));
    if (directory != directory.filename() || directory.empty() || directory == "." || directory == "..")
        throw std::runtime_error("Expected a world name under the BDS worlds directory");
    volume_ = fs::canonical(fs::path("worlds") / directory);
    initial_space_ = fs::space(volume_).available;
    if (initial_space_ == std::uintmax_t(-1) || initial_space_ < disk_budget_ + 256 * mib) throw std::runtime_error("Insufficient free volume space");
    marker_ = folder / "pregeneration-active";
    if (!fs::create_directory(marker_))
        throw std::runtime_error("An interrupted operation marker exists. Check its world and named ticking area.");
    area_ = std::format("eo8_{:x}_{:x}", std::random_device{}(), std::random_device{}());
    try {
        std::ofstream out(marker_ / "operation.json", std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << json{{"world", world_}, {"seed", seed_}, {"dimension", "overworld"}, {"area", area_}};
        out.close();
    } catch (...) {
        std::error_code ignored;
        fs::remove(marker_ / "operation.json", ignored);
        fs::remove(marker_, ignored);
        throw;
    }
    completed_ = 0;
    recovered_ = 0;
    cpu_.reset();
    last_cpu_.reset();
    area_live_ = paused_ = false;
    running_ = true;
    state_ = "waiting_for_headroom";
}

void Pregeneration::clear_area(endstone::Server &server) {
    if (!area_live_) return;
    level(server);
    if (!server.dispatchCommand(server.getCommandSender(), "tickingarea remove " + area_))
        throw std::runtime_error("Could not remove the named ticking area. See the interrupted operation marker.");
    area_live_ = false;
}

void Pregeneration::finish(endstone::Server &server, std::string_view state) {
    if (!running_) return;
    running_ = false;
    paused_ = false;
    state_ = "cleanup_required";
    clear_area(server);
    std::error_code ec;
    fs::remove(marker_ / "operation.json", ec);
    fs::remove(marker_, ec);
    last_cpu_.reset();
    cpu_.reset();
    last_sample_ = {};
    state_ = state;
}

void Pregeneration::pause(endstone::Server &server) {
    if (!running_) return;
    clear_area(server);
    paused_ = true;
    state_ = "paused";
}

void Pregeneration::resume() {
    if (!running_ || !paused_) return;
    paused_ = false;
    recovered_ = 0;
    last_cpu_.reset();
    state_ = "waiting_for_headroom";
}

void Pregeneration::stop(endstone::Server &server) { finish(server, "canceled"); }

void Pregeneration::tick(endstone::Server &server) {
    if (!running_ || paused_) return;
    const auto now = Clock::now();
    auto *dimension = level(server)->getDimension("overworld");
    if (!dimension) throw std::runtime_error("Overworld unavailable");
    const auto available = fs::space(volume_).available;
    if (available == std::uintmax_t(-1) || available < 256 * mib || (available < initial_space_ && initial_space_ - available >= disk_budget_)) {
        finish(server, "disk_limit");
        return;
    }
    const auto measured = resources().cpu_time_s;
    const auto gap = std::chrono::duration<double>(now - last_sample_).count();
    if (measured && last_cpu_ && *measured >= *last_cpu_ && gap > 0 && gap <= 5)
        cpu_ = 100.0 * (*measured - *last_cpu_) / gap;
    else
        cpu_.reset();
    last_cpu_ = measured;
    last_sample_ = now;
    const auto mspt = reading(server.getCurrentMillisecondsPerTick());
    const auto tps = reading(server.getCurrentTicksPerSecond());
    if (!server.getOnlinePlayers().empty() || !mspt || *mspt > mspt_limit_ || !tps || *tps < 19 ||
        !cpu_ || *cpu_ > cpu_limit_) {
        recovered_ = 0;
        clear_area(server);
        state_ = "waiting_for_headroom";
        return;
    }
    if (recovered_ < 3) { ++recovered_; return; }
    const int chunk_x = x_ + completed_ % width_;
    const int chunk_z = z_ + completed_ / width_;
    if (!area_live_) {
        const auto command = std::format("tickingarea add {} 64 {} {} 64 {} {} true",
            chunk_x * 16, chunk_z * 16, chunk_x * 16 + 15, chunk_z * 16 + 15, area_);
        if (!server.dispatchCommand(server.getCommandSender(), command))
            throw std::runtime_error("Server rejected the temporary ticking area");
        area_live_ = true;
        requested_ = now;
        state_ = "waiting_for_loaded_chunk";
        return;
    }
    const auto loaded = dimension->getLoadedChunks();
    if (std::ranges::any_of(loaded, [&](const auto &chunk) {
        return chunk->getX() == chunk_x && chunk->getZ() == chunk_z;
    })) {
        clear_area(server);
        ++completed_;
        if (completed_ == width_ * depth_) finish(server, "loaded_targets_observed");
    } else if (now - requested_ >= std::chrono::seconds(45)) {
        finish(server, "chunk_timeout");
    }
}

nlohmann::json Pregeneration::status() const {
    return {{"schema_version", 1}, {"experimental", true}, {"state", state_},
            {"world", world_.empty() ? json(nullptr) : json(world_)}, {"dimension", "overworld"},
            {"loaded_targets_observed", completed_}, {"targets", width_ * depth_},
            {"cpu_percent_one_core", cpu_ ? json(*cpu_) : json(nullptr)},
            {"durable_generation_verified", nullptr}};
}
} // namespace eo
