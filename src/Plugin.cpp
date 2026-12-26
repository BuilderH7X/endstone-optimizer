#include "optimizer/AddonEngine.hpp"
#include "optimizer/Analysis.hpp"
#include "optimizer/Advisor.hpp"
#include "optimizer/AutotuningEngine.hpp"
#include "optimizer/CapabilityLayer.hpp"
#include "optimizer/ManagerIpc.hpp"
#include "optimizer/NativeDiagnostics.hpp"
#include "optimizer/NativeObserverExtension.hpp"
#include "optimizer/WorkerPool.hpp"
#include "optimizer/WorldPreparation.hpp"
#include "optimizer/EntityAnalysis.hpp"
#include "optimizer/Topology.hpp"
#include "optimizer/WorkloadGovernor.hpp"

#include <endstone/command/console_command_sender.h>
#include <endstone/event/chunk/chunk_load_event.h>
#include <endstone/event/server/plugin_disable_event.h>
#include <endstone/event/server/plugin_enable_event.h>
#include <endstone/level/chunk.h>
#include <endstone/level/dimension.h>
#include <endstone/level/level.h>
#include <endstone/plugin/plugin.h>
#include <endstone/plugin/plugin_manager.h>
#include <endstone/scheduler/scheduler.h>
#include <endstone/scheduler/task.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <deque>
#include <format>
#include <fstream>
#include <unordered_map>
#include <thread>

namespace {
using namespace eo;
constexpr auto admin_permission = "endstoneoptimizer.admin";
#if defined(_WIN32)
constexpr auto os_name = "Windows";
#else
constexpr auto os_name = "Linux";
#endif
#if defined(_M_X64) || defined(__x86_64__)
constexpr auto architecture = "x86-64";
constexpr bool x64 = true;
#else
constexpr auto architecture = "unknown";
constexpr bool x64 = false;
#endif
#ifdef _WIN32
constexpr bool windows_x64 = x64;
#else
constexpr bool windows_x64 = false;
#endif

double elapsed_us(Clock::time_point start) {
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}

std::string display(Number n) { return n ? std::format("{:.3f}", *n) : "unavailable"; }

class Optimizer : public endstone::Plugin {
public:
    void onLoad() override { load_config(); }

    void onEnable() override {
        auto &server = getServer();
        endstone_ = server.getVersion();
        bedrock_ = server.getMinecraftVersion();
        api_ = getDescription().getAPIVersion();
        support_ = runtime_support(endstone_, bedrock_, api_, windows_x64);
        try {
            topology_ = cpu_topology();
        } catch (const std::exception &) {
            getLogger().warning("[RUNTIME-002] CPU topology unavailable");
        }
        started_ = Clock::now();
        stamp_ = std::chrono::system_clock::now().time_since_epoch().count();
        getLogger().info("========================================");
        getLogger().info("Endstone Optimizer v" OPTIMIZER_VERSION " | Native monitoring and reviewed tuning");
        getLogger().info("[RUNTIME-001] {}", compatibility());
        if (support_ != Support::Supported)
            getLogger().warning("[COMPATIBILITY-002] Runtime outside the verified telemetry baseline");
        getLogger().info("[HOOKS-001] Experimental native hooks disabled");
        try {
            pending_fingerprint_ = std::async(std::launch::async, [] { return host_executable_fingerprint(); });
        } catch (const std::exception &) {
            getLogger().warning("[RUNTIME-003] Asynchronous host fingerprint check unavailable");
        }
        try {
            registerEvent(&Optimizer::on_plugin_enable, *this);
            registerEvent(&Optimizer::on_plugin_disable, *this);
        } catch (const std::exception &) {
            getLogger().warning("[ADDON-001] Plugin lifecycle event hooks unavailable; cache uses generation fallback");
        }
        try {
            registerEvent(&Optimizer::on_chunk_load, *this);
        } catch (const std::exception &) {
            getLogger().warning("[PREGEN-004] ChunkLoadEvent hook unavailable; world preparation relies on loaded-chunk scan fallback");
        }
        world_prep_.set_storage_folder(getDataFolder());
        world_prep_.register_policies(addon_engine_.policies());
        world_prep_.apply_config(config_.world_preparation);
        apply_addon_engine_config(config_);
        entity_governor_.register_policies(addon_engine_.policies());
        apply_governor_config(config_);
        autotuning_.register_policies(addon_engine_.policies());
        apply_autotuning_config(config_);
        native_diagnostics_.register_policies(addon_engine_.policies());
        apply_stage5_config(config_);
        native_observer_mark_enable();
        try {
            if (std::filesystem::is_regular_file("server.properties")) {
                (void)autotuning_.verify_pending_after_restart(read_bounded("server.properties", 1024 * 1024));
            }
        } catch (const std::exception &) {}
        capture_plugin_snapshots();
        try {
            configure_sampler(config_);
            getLogger().info("[TELEMETRY-001] Sampled telemetry {}", task_ ? "active" : "disabled");
        } catch (const std::exception &) {
            getLogger().error("[TELEMETRY-005] Scheduler initialization failed");
        }
        try {
            if (ipc_server_.start_from_env(OPTIMIZER_VERSION, [this] { return ipc_ready_info(); })) {
                ipc_task_ = server.getScheduler().runTaskTimer(*this, [this] {
                    (void)ipc_server_.drain_requests([this](const ipc::Request &req) {
                        return handle_ipc_request(req);
                    });
                }, 4, 4);
                getLogger().info("[IPC-001] Manager local IPC listener active (protocol v{})", ipc::kProtocolVersion);
            }
        } catch (const std::exception &err) {
            getLogger().warning("[IPC-002] Manager IPC initialization failed: {}", err.what());
        }
        getLogger().info("[CORE-001] Endstone Optimizer enabled");
        getLogger().info("========================================");
    }

    void onDisable() override {
        if (ipc_task_) {
            ipc_task_->cancel();
            ipc_task_.reset();
        }
        ipc_server_.stop();
        if (world_prep_task_) {
            world_prep_task_->cancel();
            world_prep_task_.reset();
        }
        try {
            if (world_prep_.active()) {
                world_prep_.cancel(make_world_prep_dispatcher(), "Server shutdown");
                clear_world_prep_marker();
            }
        } catch (const std::exception &error) {
            getLogger().warning("[PREGEN-001] {}", error.what());
        }
        if (task_) task_->cancel();
        task_.reset();
        if (reload_task_) reload_task_->cancel();
        reload_task_.reset();
        if (pending_config_.valid()) pending_config_.wait();
        poll_fingerprint(true);
        worker_pool_.shutdown(true);
        extensions_.shutdown_all();
        addon_engine_.profiler().commit_history(elapsed_uptime_s());
        addon_engine_.clear_caches();
        if (benchmark_.stop()) getLogger().info("[BENCHMARK-004] Active recording canceled during shutdown");
        finish_report(true);
        getLogger().info("[CORE-002] Endstone Optimizer stopped");
    }

    bool onCommand(endstone::CommandSender &sender, const endstone::Command &,
                   const std::vector<std::string> &args) override {
        auto send = [&sender](std::string_view message) { sender.sendMessage("{}", message); };
        if (!valid_command(args)) {
            send("Invalid arguments. Run /eo help.");
            return true;
        }
        const auto action = args.empty() ? std::string_view("help") : std::string_view(args[0]);
        const bool admin = action == "benchmark" || action == "debug" || action == "report" || action == "reload" ||
                           action == "profile" || action == "spikes" || action == "addons" || action == "hotspots" ||
                           action == "optimize" || action == "entities" || action == "advisor" || action == "tune" ||
                           action == "pregenerate" || action == "governor" || action == "diagnostics" || action == "workers";
        if (!allowed(admin, sender.hasPermission(admin_permission))) {
            send("You do not have permission to run this action.");
            return true;
        }
        finish_report(false);
        poll_fingerprint(false);
        if (action == "help") {
            send("/eo help | status | version | tps | stats | modules | compatibility | ticks [histogram] | memory");
            if (sender.hasPermission(admin_permission))
                send("/eo benchmark start|stop|status | report [html|optimization] | debug on|off | reload | profile status | spikes | hotspots | addons");
            if (sender.hasPermission(admin_permission))
                send("Experimental diagnostics: /eo optimize status|modules|validation|conflicts | entities stats|types|dimensions|density");
            if (sender.hasPermission(admin_permission))
                send("/eo hardware | advisor status|analyze|export | tune recommend | pregenerate status|plan|preview|start confirm|pause|resume|cancel|progress|areas|retries|recovery|history|about");
        } else if (action == "hardware") {
            send(topology_.dump());
        } else if (action == "pregenerate") {
            send(world_prep_command(args));
        } else if (action == "advisor") {
            if (args[1] == "export") {
                send(queue_report(history_, "advisor"));
            } else if (args[1] == "status") {
                send(std::format("Profile {} | adaptive diagnostics {} | samples {}",
                     config_.profile, !config_.adaptive ? "off" : budget_.throttled() ? "throttled" : "normal", history_.size()));
            } else {
                const auto result = advice(history_.copy());
                send(std::format("Advisor {} | bottleneck {}", result.at("state").get<std::string>(),
                                 result.at("bottleneck").get<std::string>()));
                for (const auto &finding : result.at("findings"))
                    send(std::format("{} | {}", finding.at("confidence").get<std::string>(),
                                                finding.at("recommendation").get<std::string>()));
            }
        } else if (action == "tune") {
            handle_tune_command(sender, args);
        } else if (action == "compatibility") {
            send(compatibility());
            if (host_fingerprint_) {
                const auto digest = host_fingerprint_->executable_sha256
                    ? host_fingerprint_->executable_sha256->substr(0, 12) + "..."
                    : std::string("unavailable");
                send(std::format("Host fingerprint: {} ({}) | pinned match {} | Native hook eligibility disabled.",
                                 host_fingerprint_->executable_basename, digest,
                                 host_fingerprint_->pinned_match ? "yes" : "no"));
            } else {
                send("Host binary fingerprint pending (asynchronous startup check). Native hook eligibility disabled.");
            }
        } else if (action == "version") {
            send("Endstone Optimizer v" OPTIMIZER_VERSION);
            send(compatibility());
        } else if (action == "modules") {
            for (const auto &module : modules)
                send(std::format("{} v{}: unavailable | {}", module.id, module.version, module.description));
        } else if (action == "tps" || action == "stats" || action == "status") {
            show_performance(sender);
            if (action != "tps")
                send(std::format("History samples {} | overwritten {} | report queue {}", history_.size(),
                                 history_.dropped(), worker_.busy() ? 1 : 0));
            if (action == "status") {
                send("Endstone Optimizer v" OPTIMIZER_VERSION);
                send(compatibility());
                const auto label = config_.profile == "safe" ? "Safe" : config_.profile == "balanced" ? "Balanced" : "Extreme";
                send(std::format("{} profile | active modules 0 | telemetry {} | benchmark {} | diagnostics {}",
                                 label, task_ ? "active" : "disabled", benchmark_status(),
                                 config_.diagnostics ? "enabled" : "disabled"));
            }
        } else if (action == "debug") {
            config_.debug = args[1] == "on";
            send(config_.debug ? "Verbose diagnostics enabled for this session." : "Verbose diagnostics disabled.");
        } else if (action == "reload") {
            if (benchmark_.active()) {
                send("Stop benchmark recording before reloading.");
            } else {
                send(queue_reload());
            }
        } else if (action == "ticks") {
            send("Completed-tick series unavailable from the pinned Endstone API.");
            if (args.size() == 2)
                send("Use /eo report html for rolling sampled MSPT windows or report.json for sampled histograms.");
            show_performance(sender);
        } else if (action == "spikes") {
            if (const auto *incident = incidents_.last())
                send(std::format("Incident {} | {} | {} ms | cause unknown", incident->id, incident->trigger,
                                 display(incident->observation.mspt)));
            else send(config_.incidents ? "No sampled incidents in the current session." : "Incident detection disabled.");
        } else if (action == "memory") {
            const auto *s = history_.last();
            send(std::format("Process working set bytes {} | private commit bytes {} | peak RSS bytes {}",
                 display(s ? s->resident_bytes : std::nullopt), display(s ? s->private_bytes : std::nullopt),
                 display(s ? s->peak_resident_bytes : std::nullopt)));
        } else if (action == "threads") {
            send("Use a locally captured Spark profile with the offline analyzer for observed thread stacks.");
        } else if (action == "profile") {
            const auto *spark = getServer().getPluginManager().getPlugin("spark");
            send(spark && spark->isEnabled() ? "Spark enabled. Use a local-only Spark capture or the benchmark harness."
                                             : "Spark unavailable. Ordinary telemetry remains available.");
            send("The official script profiler and offline analyzer are documented in docs/profiling.md.");
        } else if (action == "hotspots") {
            send("Import local profiles and inventory with benchmarks/tools/analyze.py. See docs/profiling.md.");
        } else if (action == "addons") {
            handle_addons_command(sender, args);
        } else if (action == "entities") {
            if (args[1] == "queries") {
                send("Use the isolated benchmark runner for query counters and the offline profile analyzer for hotspots.");
            } else if (args[1] == "hotspots") {
                const auto hs = entity_governor_.hotspots_json();
                if (hs.empty()) send("No multi-window spatial hotspots detected.");
                else for (const auto &h : hs)
                    send(std::format("[{}] {} ({},{}) | {} entities | {}",
                                     h["severity"].get<std::string>(), h["dimension"].get<std::string>(),
                                     h["region_x"].get<int>(), h["region_z"].get<int>(),
                                     h["entity_count"].get<std::size_t>(), h["state"].get<std::string>()));
            } else if (args[1] == "history") {
                const auto h = entity_governor_.history_json();
                send(std::format("Entity workload snapshots retained: {} | governor mode: {}",
                                 h.size(), name(entity_governor_.mode())));
            } else if (args[1] == "export") {
                send(queue_report(history_, "workload", false));
            } else if (entity_history_.empty()) {
                send("Entity observations unavailable. Enable entity_analysis.enabled and reload.");
            } else {
                const auto &entry = entity_history_.back();
                const auto *field = args[1] == "types" ? "types" : args[1] == "dimensions" ? "dimensions" :
                                    args[1] == "density" ? "density" : "loaded_entities";
                const auto line = entry.contains(field) ? entry.at(field).dump() : std::string("unavailable");
                const auto prefix = entry.value("complete", false) ? "Sampled loaded actors" : "Partial actor observation";
                send(std::format("{} | {} | {}", prefix, field, line.substr(0, 360)));
            }
        } else if (action == "governor") {
            handle_governor_command(sender, args);
        } else if (action == "diagnostics") {
            handle_diagnostics_command(sender, args);
        } else if (action == "workers") {
            handle_workers_command(sender, args);
        } else if (action == "optimize") {
            const auto state = optimization_report();
            if (args[1] == "modules") {
                for (const auto &module : state["modules"])
                    send(std::format("{} | {}", module["id"].get<std::string>(), module["state"].get<std::string>()));
            } else if (args[1] == "info") {
                for (const auto &module : state["modules"]) {
                    if (module["id"] == args[2]) {
                        send(module.dump());
                        return true;
                    }
                }
                send("Unknown module. Run /eo optimize modules.");
            } else if (args[1] == "enable" || args[1] == "disable") {
                send(std::format("Engine activation unavailable: {}. Manage entity observation through config.json.",
                                 state.at("engine_activation_gate").get<std::string>()));
            } else if (args[1] == "validation" || args[1] == "conflicts") {
                send(state.at(args[1] == "validation" ? "validation" : "native_hook_conflicts").dump());
            } else {
                send("Active engine modules 0. Use /eo optimize modules or /eo report optimization for the capability record.");
            }
        } else if (action == "ai" || action == "collision" || action == "pathfinding" || action == "cache") {
            send("Verified engine counters unavailable from this SDK. Consult scoped research and local profiles.");
        } else if (action == "report") {
            send(queue_report(history_, args.size() == 2 && args[1] == "optimization" ? "optimization" : "history",
                              args.size() == 2));
        } else if (args[1] == "status") {
            send(benchmark_status());
        } else if (args[1] == "start") {
            if (pending_config_.valid()) send("Wait for the configuration reload to finish.");
            else if (!task_ || !config_.benchmark) send("Benchmark recording is disabled in configuration.");
            else if (!benchmark_.start(config_.capacity)) send("Benchmark recording is already active.");
            else {
                send("Benchmark recording started.");
                getLogger().info("[BENCHMARK-001] Benchmark recording started");
            }
        } else if (worker_.busy()) {
            send("Report worker busy. Retry benchmark stop after export finishes.");
        } else if (auto completed = benchmark_.stop()) {
            send(queue_report(*completed, "benchmark"));
        } else {
            send("No active benchmark recording.");
        }
        return true;
    }

private:
    static std::string normalize_dimension_name(std::string_view raw) {
        std::string lower;
        lower.reserve(raw.size());
        for (unsigned char ch : raw) {
            lower.push_back(static_cast<char>(std::tolower(ch)));
        }
        if (lower == "overworld") return "overworld";
        if (lower == "nether") return "nether";
        if (lower == "theend" || lower == "the_end" || lower == "the end") return "the_end";
        return lower;
    }

    void on_chunk_load(endstone::ChunkLoadEvent &event) {
        if (!world_prep_.active()) return;
        const auto &chunk = event.getChunk();
        world_prep_.on_chunk_load(normalize_dimension_name(chunk.getDimension().getName()),
                                  chunk.getX(), chunk.getZ());
    }

    CommandDispatcher make_world_prep_dispatcher() {
        return [this](const std::string &cmd) -> bool {
            auto &server = getServer();
            if (!server.isPrimaryThread()) return false;
            return server.dispatchCommand(server.getCommandSender(), cmd);
        };
    }

    void clear_world_prep_marker() {
        const auto marker = getDataFolder() / "pregeneration-active";
        std::error_code ec;
        std::filesystem::remove(marker / "operation.json", ec);
        std::filesystem::remove(marker, ec);
    }

    std::filesystem::path resolve_world_volume(const std::string &world_name) const {
        const auto directory = std::filesystem::path(std::u8string(world_name.begin(), world_name.end()));
        if (directory != directory.filename() || directory.empty() || directory == "." || directory == "..")
            throw std::runtime_error("Expected a world name under the BDS worlds directory");
        return std::filesystem::canonical(std::filesystem::path("worlds") / directory);
    }

    void finish_world_prep_tick() {
        try {
            auto &server = getServer();
            WorldPrepTickInput in;
            in.now = Clock::now();
            in.runtime_capable = x64 && (support_ == Support::Supported || support_ == Support::Partial);
            if (const auto *lvl = server.getLevel()) {
                in.active_world = lvl->getName();
                in.active_seed = lvl->getSeed();
            }
            in.online_players = server.getOnlinePlayers().size();
            in.mspt = reading(server.getCurrentMillisecondsPerTick());
            in.tps = reading(server.getCurrentTicksPerSecond());
            const auto gap = world_prep_last_sample_ == Clock::time_point{}
                ? 0.0 : std::chrono::duration<double>(in.now - world_prep_last_sample_).count();
            const bool refresh_heavy = world_prep_last_sample_ == Clock::time_point{} || gap >= 1.0;
            if (refresh_heavy) {
                const auto measured = resources().cpu_time_s;
                if (measured && world_prep_last_cpu_ && *measured >= *world_prep_last_cpu_ && gap > 0 && gap <= 5) {
                    world_prep_cpu_ = 100.0 * (*measured - *world_prep_last_cpu_) / gap;
                } else {
                    world_prep_cpu_.reset();
                }
                world_prep_last_cpu_ = measured;
                world_prep_last_sample_ = in.now;

                const auto mem = system_memory();
                if (mem.at("available_bytes").is_number() && mem.at("physical_bytes").is_number() &&
                    mem.at("physical_bytes").get<double>() > 0) {
                    world_prep_cached_mem_ratio_ = mem.at("available_bytes").get<double>() /
                                                   mem.at("physical_bytes").get<double>();
                } else {
                    world_prep_cached_mem_ratio_.reset();
                }
                if (!world_prep_volume_.empty()) {
                    std::error_code ec;
                    const auto sp = std::filesystem::space(world_prep_volume_, ec);
                    world_prep_cached_disk_bytes_ = ec ? std::uintmax_t(-1) : sp.available;
                }
                if (const auto &plan = world_prep_.current_plan(); plan && !world_prep_.active_slots().empty()) {
                    if (auto *lvl = server.getLevel()) {
                        if (auto *dim = lvl->getDimension(std::string(name(plan->spec.dimension)))) {
                            const auto loaded = dim->getLoadedChunks();
                            in.observed_loaded_chunks.reserve(loaded.size());
                            for (const auto &chunk : loaded) {
                                if (chunk) in.observed_loaded_chunks.emplace_back(chunk->getX(), chunk->getZ());
                            }
                        }
                    }
                }
            }
            in.cpu_pct_one_core = world_prep_cpu_;
            in.available_memory_ratio = world_prep_cached_mem_ratio_;
            in.available_disk_bytes = world_prep_cached_disk_bytes_;
            world_prep_.tick(in, make_world_prep_dispatcher());
        } catch (const std::exception &error) {
            getLogger().warning("[PREGEN-002] {}", error.what());
            try {
                world_prep_.cancel(make_world_prep_dispatcher(), error.what());
            } catch (const std::exception &cleanup) {
                getLogger().warning("[PREGEN-001] {}", cleanup.what());
            }
        }
        if (!world_prep_.active()) {
            if (world_prep_task_) {
                world_prep_task_->cancel();
                world_prep_task_.reset();
            }
            clear_world_prep_marker();
            world_prep_last_cpu_.reset();
            world_prep_cpu_.reset();
            world_prep_cached_mem_ratio_.reset();
            world_prep_cached_disk_bytes_ = std::uintmax_t(-1);
            world_prep_last_sample_ = {};
            getLogger().info("[PREGEN-003] {}", world_prep_.status_json().dump());
        }
    }

    std::string world_prep_command(const std::vector<std::string> &args) {
        try {
            auto &server = getServer();
            const std::string_view action = args.size() >= 2 ? std::string_view(args[1]) : std::string_view("status");
            const std::string_view sub = args.size() >= 3 ? std::string_view(args[2]) : std::string_view{};
            const auto *lvl = server.getLevel();
            const std::string active_world = lvl ? lvl->getName() : std::string{};
            const std::int64_t active_seed = lvl ? lvl->getSeed() : 0;
            const bool runtime_ok = x64 && (support_ == Support::Supported || support_ == Support::Partial);

            if (action == "about") return WorldPreparationManager::about_json().dump();
            if (action == "status") return world_prep_.status_json().dump();
            if (action == "progress") return world_prep_.progress_json().dump();
            if (action == "areas") return world_prep_.areas_json().dump();
            if (action == "retries") return world_prep_.retries_json().dump();
            if (action == "history") return world_prep_.history_json().dump();
            if (action == "recovery") {
                if (sub == "clear") {
                    world_prep_.clear_recovery();
                    clear_world_prep_marker();
                    return nlohmann::json{{"recovery_cleared", true}}.dump();
                }
                if (sub == "confirm") {
                    return world_prep_.recovery_json(active_world, active_seed, runtime_ok).dump();
                }
                return world_prep_.recovery_json(active_world, active_seed, runtime_ok).dump();
            }
            if (action == "plan" || action == "preview") {
                const auto doc = nlohmann::json::parse(read_bounded(getDataFolder() / "pregeneration.json", 65536));
                const auto spec = parse_world_prep_plan_spec(doc);
                const auto plan = world_prep_.plan_operation(spec);
                return plan.preview_json().dump();
            }
            if (action == "start") {
                if (!runtime_ok)
                    return "World preparation requires the verified SDK and loader version.";
                const auto doc = nlohmann::json::parse(read_bounded(getDataFolder() / "pregeneration.json", 65536));
                const auto spec = parse_world_prep_plan_spec(doc);
                const auto plan = build_world_prep_plan(spec);
                const auto volume = resolve_world_volume(plan.spec.world);
                std::error_code ec;
                const auto avail = std::filesystem::space(volume, ec);
                const auto avail_bytes = ec ? std::uintmax_t(-1) : avail.available;
                const auto marker = getDataFolder() / "pregeneration-active";
                if (std::filesystem::exists(marker, ec) && !ec) {
                    return "World preparation operation rejected: an interrupted pregeneration-active marker exists. "
                           "Inspect /eo pregenerate recovery and clear with /eo pregenerate recovery clear.";
                }
                world_prep_.start(plan, active_world, active_seed, server.getOnlinePlayers().size(),
                                  avail_bytes, runtime_ok, Clock::now());
                world_prep_volume_ = volume;
                world_prep_last_cpu_.reset();
                world_prep_cpu_.reset();
                world_prep_cached_mem_ratio_.reset();
                world_prep_cached_disk_bytes_ = avail_bytes;
                world_prep_last_sample_ = {};
                std::filesystem::create_directory(marker);
                try {
                    std::ofstream out(marker / "operation.json", std::ios::binary | std::ios::trunc);
                    out.exceptions(std::ios::failbit | std::ios::badbit);
                    out << nlohmann::json{{"world", plan.spec.world}, {"seed", plan.spec.seed},
                                          {"dimension", std::string(name(plan.spec.dimension))},
                                          {"plan_hash", plan.plan_hash}};
                    out.close();
                    world_prep_task_ = server.getScheduler().runTaskTimer(
                        *this, [this] { finish_world_prep_tick(); }, 5, 5);
                } catch (...) {
                    world_prep_.cancel(make_world_prep_dispatcher(), "Scheduler startup failed");
                    clear_world_prep_marker();
                    throw;
                }
                return world_prep_.status_json().dump();
            }
            if (action == "pause") {
                world_prep_.pause(make_world_prep_dispatcher());
                return world_prep_.status_json().dump();
            }
            if (action == "resume") {
                world_prep_.resume();
                return world_prep_.status_json().dump();
            }
            if (action == "cancel") {
                world_prep_.cancel(make_world_prep_dispatcher());
                if (world_prep_task_) {
                    world_prep_task_->cancel();
                    world_prep_task_.reset();
                }
                clear_world_prep_marker();
                return world_prep_.status_json().dump();
            }
            return world_prep_.status_json().dump();
        } catch (const std::exception &error) {
            return std::format("World preparation operation rejected: {}", error.what());
        }
    }

    nlohmann::json make_tuning_plan() const {
        if (!x64 || (support_ != Support::Supported && support_ != Support::Partial))
            return {{"schema_version", 1}, {"error", "Tuning requires the pinned BDS and Endstone version."}};
        try {
            return tuning_plan(performance_properties(read_bounded("server.properties", 1024 * 1024)),
                               topology_, config_.profile);
        } catch (const std::exception &error) {
            return {{"schema_version", 1}, {"error", error.what()}};
        }
    }

    nlohmann::json advice(const std::vector<Sample> &samples) const {
        const auto now = std::chrono::duration<double>(Clock::now() - started_).count();
        auto result = performance_advice(samples, now, config_.interval, config_.overhead_us, topology_);
        result["profile"] = config_.profile;
        auto memory = system_memory();
        if (memory.at("available_bytes").is_number() && memory.at("physical_bytes").is_number() &&
            memory.at("physical_bytes").get<double>() > 0 &&
            memory.at("available_bytes").get<double>() <= .1 * memory.at("physical_bytes").get<double>()) {
            result["findings"].push_back({{"observation", "low_system_memory_headroom"},
                {"confidence", "high for available memory, unverified impact"},
                {"recommendation", "Compare process private commit and residency with the same workload after idle recovery."}});
            if (result.at("bottleneck") == "unknown") result["bottleneck"] = "possible_memory_pressure";
        }
        result["evidence"]["system_memory"] = std::move(memory);
        result["adaptive_diagnostics"] = {{"enabled", config_.adaptive}, {"throttled", budget_.throttled()},
                                          {"skipped_entity_scans", skipped_scans_}};
        if (!entity_history_.empty()) {
            const auto &entry = entity_history_.back();
            result["last_entity_observation"] = {{"age_seconds", now - entry.at("uptime_s").get<double>()},
                {"actors", entry.at("loaded_entities")}, {"complete", entry.at("complete")}};
        }
        const auto wp_status = world_prep_.status_json();
        result["world_preparation"] = wp_status;
        result["pregeneration"] = wp_status;
        return result;
    }

    nlohmann::json optimization_report() const {
        auto result = module_status(config_.enabled && config_.telemetry && config_.entity_observation,
                                    config_.entity_shadow, entity_validation_);
        result["optimizer"] = OPTIMIZER_VERSION;
        result["runtime"] = {{"endstone", endstone_}, {"bedrock", bedrock_}, {"api", api_},
                             {"compatibility", name(support_)}, {"native_binary_identity", nullptr}};
        result["configuration"]["snapshot_limit"] = config_.entity_limit;
        result["configuration"]["interval_seconds"] = config_.entity_interval_seconds;
        result["optimized_engine_operations"] = nullptr;
        result["parallel"] = {{"schema_version", 1}, {"topology", topology_}, {"optimizer_workers", 0},
                              {"engine_worker_budget", nullptr}};
        result["evidence"] = {{"schema_version", 1}, {"measurement_category", "sampled_runtime_monitoring"},
                              {"runtime_build_id", nullptr}, {"stock_engine_workers_observed", nullptr}};
        if (host_fingerprint_) {
            const auto mask = extensions_.active_capabilities();
            result["capability_layer"] = capability_layer_json(
                *host_fingerprint_, evaluate_capabilities(*host_fingerprint_, mask), mask);
        } else {
            RuntimeFingerprint pending;
            pending.endstone_version = endstone_;
            pending.bedrock_version = bedrock_;
            pending.api_version = api_;
            pending.windows_x64 = windows_x64;
            pending.verification_note = "Asynchronous host fingerprint check pending.";
            result["capability_layer"] = capability_layer_json(pending, evaluate_capabilities(pending, 0), 0);
        }
        result["entity_snapshots_overwritten"] = entity_history_dropped_;
        return result;
    }

    void observe_entities(const Sample &sample) {
        if (!config_.entity_observation || entity_validation_.faulted || sample.uptime_s < next_entity_sample_)
            return;
        next_entity_sample_ = sample.uptime_s + config_.entity_interval_seconds;
        if (config_.adaptive && budget_.throttled()) {
            ++skipped_scans_;
            return;
        }
        const auto begin = Clock::now();
        try {
            auto &server = getServer();
            if (!server.isPrimaryThread()) throw std::runtime_error("Wrong thread for actor scan");
            auto *level = server.getLevel();
            if (!level) return;
            auto actors = level->getActors();
            const auto actor_limit = std::min(actors.size(), static_cast<std::size_t>(config_.entity_limit));
            using Counts = std::map<std::string, std::size_t>;
            Counts dimensions, types;
            struct CellKey {
                const endstone::Dimension *dim;
                int x;
                int z;
                bool operator==(const CellKey &) const = default;
            };
            struct CellHash {
                std::size_t operator()(const CellKey &k) const noexcept {
                    std::size_t h = std::hash<const void *>{}(k.dim);
                    const std::uint64_t xz = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.x)) << 32) |
                                             static_cast<std::uint32_t>(k.z);
                    h ^= std::hash<std::uint64_t>{}(xz) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
                    return h;
                }
            };
            std::unordered_map<CellKey, std::size_t, CellHash> cells;
            cells.reserve(actor_limit / 4 + 1);
            std::unordered_map<const endstone::Dimension *, std::string> dimension_names;
            std::vector<ActorSample> actor_samples;
            const bool feed_governor = entity_governor_.should_sample(sample.uptime_s, config_.entity_governor.spatial_interval_seconds);
            if (feed_governor) actor_samples.reserve(actor_limit);
            std::size_t custom = 0, vanilla = 0, omitted = 0, peak_cell = 0;
            for (std::size_t i = 0; i < actor_limit; ++i) {
                const auto *actor = actors[i];
                if (!actor) continue;
                auto *dimension = &actor->getDimension();
                auto [it, inserted] = dimension_names.try_emplace(dimension);
                if (inserted) it->second = dimension->getName();
                ++dimensions[it->second];
                const auto type = actor->getType().substr(0, 128);
                if (type.starts_with("minecraft:")) ++vanilla;
                else if (type.find(':') != std::string::npos) ++custom;
                if (types.size() < 128 || types.contains(type)) ++types[type];
                else ++omitted;
                const auto position = actor->getLocation();
                const double x = position.getX(), z = position.getZ();
                if (std::abs(x) <= 32'000'000 && std::abs(z) <= 32'000'000) {
                    const CellKey bucket{dimension, static_cast<int>(std::floor(x / 16)),
                                         static_cast<int>(std::floor(z / 16))};
                    peak_cell = std::max(peak_cell, ++cells[bucket]);
                }
                if (feed_governor) {
                    const auto vel = actor->getVelocity();
                    const double vx = vel.getX(), vy = vel.getY(), vz = vel.getZ();
                    ActorSample as;
                    as.runtime_id = actor->getRuntimeId();
                    as.type = type;
                    as.dimension = it->second;
                    as.x = x;
                    as.z = z;
                    as.speed_sq = vx * vx + vy * vy + vz * vz;
                    as.is_player = (type == "minecraft:player");
                    as.is_item = (actor->asItem() != nullptr);
                    as.is_mob = (actor->asMob() != nullptr);
                    as.valid = actor->isValid() && !actor->isDead();
                    actor_samples.push_back(std::move(as));
                }
            }
            const auto grouped_us = elapsed_us(begin);
            if (feed_governor) {
                std::uint64_t pending_tasks = 0;
                const auto psnap = addon_engine_.profiler().snapshot(sample.uptime_s);
                for (const auto &sp : psnap.scheduler_pressure) pending_tasks += sp.sync_pending + sp.async_pending;
                entity_governor_.observe(actor_samples, actors.size(), sample, pending_tasks, grouped_us, &addon_engine_.policies());
                addon_engine_.profiler().record("EndstoneOptimizer", "entity_governor_observe", elapsed_us(begin) - grouped_us, true, false);
            }
            Number reference_us, single_scan_us;
            if (config_.entity_shadow && actor_limit == actors.size()) {
                const auto dimensions_in_world = level->getDimensions();
                std::unordered_map<const endstone::Dimension *, std::vector<std::size_t>> grouped;
                std::vector<std::vector<std::size_t>> original(dimensions_in_world.size());
                const auto single = [&] {
                    const auto start = Clock::now();
                    for (const auto *actor : level->getActors())
                        if (actor) grouped[&actor->getDimension()].push_back(actor->getRuntimeId());
                    single_scan_us = elapsed_us(start);
                };
                const auto repeated = [&] {
                    const auto start = Clock::now();
                    for (std::size_t i = 0; i < dimensions_in_world.size(); ++i)
                        for (const auto *actor : dimensions_in_world[i]->getActors())
                            if (actor) original[i].push_back(actor->getRuntimeId());
                    reference_us = elapsed_us(start);
                };
                if (entity_validation_.attempts % 2 == 0) {
                    single();
                    repeated();
                } else {
                    repeated();
                    single();
                }
                for (std::size_t i = 0; i < original.size(); ++i) {
                    if (!entity_validation_.compare(original[i], grouped[dimensions_in_world[i]])) {
                        warn("ENTITY-002", "Actor observation validation mismatch; observation paused until reload", begin);
                        break;
                    }
                }
            }
            nlohmann::json entry = {{"timestamp_ms", sample.timestamp_ms}, {"uptime_s", sample.uptime_s},
                {"loaded_entities", actors.size()}, {"processed", actor_limit}, {"complete", actor_limit == actors.size()},
                {"dimensions", std::move(dimensions)}, {"types", std::move(types)}, {"omitted_type_observations", omitted},
                {"minecraft_namespace", vanilla}, {"other_namespace", custom},
                {"density", {{"cell_width_blocks", 16}, {"occupied_cells", cells.size()}, {"highest_count", peak_cell}}},
                {"observation_us", grouped_us}, {"repeated_scan_us", reference_us ? nlohmann::json(*reference_us) : nullptr},
                {"single_scan_us", single_scan_us ? nlohmann::json(*single_scan_us) : nullptr},
                {"engine_query_count", nullptr}, {"collision_checks", nullptr}, {"ai_goals", nullptr}};
            if (entity_history_.size() == 120) {
                entity_history_.pop_front();
                ++entity_history_dropped_;
            }
            entity_history_.push_back(std::move(entry));
        } catch (const std::exception &) {
            entity_validation_.faulted = true;
            warn("ENTITY-001", "Actor observation failed; observation paused until reload", begin);
        }
    }

    bool load_config() {
        try {
            config_ = Config::load(getDataFolder() / "config.json");
            getLogger().info("[CONFIG-001] Configuration loaded");
            return true;
        } catch (const std::exception &) {
            getLogger().warning("[CONFIG-002] Configuration rejected: check schema, field types, ranges and permissions");
            return false;
        }
    }

    std::string_view queue_reload() {
        if (pending_config_.valid()) return "A configuration reload is already pending.";
        try {
            const auto path = getDataFolder() / "config.json";
            reload_task_ = getServer().getScheduler().runTaskTimer(*this, [this] { finish_reload(); }, 1, 1);
            pending_config_ = std::async(std::launch::async, [path] { return Config::load(path); });
        } catch (const std::exception &) {
            if (reload_task_) reload_task_->cancel();
            reload_task_.reset();
            getLogger().error("[CONFIG-003] Could not schedule configuration reload");
            return "Could not schedule configuration reload.";
        }
        return "Configuration reload queued. Check the server console for the result.";
    }

    void finish_reload() {
        if (!pending_config_.valid() ||
            pending_config_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        reload_task_->cancel();
        reload_task_.reset();
        try {
            auto config = pending_config_.get();
            configure_sampler(config);
            config_ = std::move(config);
            getLogger().info("[CONFIG-001] Configuration reloaded");
        } catch (const std::exception &) {
            getLogger().warning("[CONFIG-002] Configuration rejected: check schema, ranges and permissions");
        }
    }

    void configure_sampler(const Config &config) {
        History next(config.capacity);
        std::shared_ptr<endstone::Task> replacement;
        if (config.enabled && config.telemetry)
            replacement = getServer().getScheduler().runTaskTimer(*this, [this] { sample(); },
                                                                  config.interval, config.interval);
        if (world_prep_task_) {
            world_prep_task_->cancel();
            world_prep_task_.reset();
        }
        try {
            if (world_prep_.active()) {
                world_prep_.cancel(make_world_prep_dispatcher(), "Configuration reload");
                clear_world_prep_marker();
            }
        } catch (const std::exception &error) {
            getLogger().warning("[PREGEN-001] {}", error.what());
        }
        world_prep_.apply_config(config.world_preparation);
        if (task_) task_->cancel();
        task_ = std::move(replacement);
        history_ = std::move(next);
        entity_history_.clear();
        entity_history_dropped_ = 0;
        entity_validation_ = {};
        next_entity_sample_ = 0;
        budget_ = {};
        skipped_scans_ = 0;
        incidents_ = IncidentDetector(config.spike_mspt, config.slow_mspt, config.consecutive_slow, config.incident_cooldown);
        apply_addon_engine_config(config);
        apply_governor_config(config);
        apply_autotuning_config(config);
        apply_stage5_config(config);
        next_addon_sample_ = 0;
    }

    void apply_stage5_config(const Config &config) {
        NativeDiagnosticsConfig nd;
        nd.enabled = config.enabled && config.native_diagnostics.enabled;
        nd.interval_seconds = config.native_diagnostics.interval_seconds;
        nd.experimental_observer = config.native_diagnostics.experimental_observer;
        nd.max_history = static_cast<std::size_t>(std::clamp(config.native_diagnostics.max_history, 8, 240));
        native_diagnostics_.apply_config(nd, &addon_engine_.policies());

        const std::size_t budget = config.workers.max_workers > 0
            ? static_cast<std::size_t>(std::min(config.workers.max_workers, 8))
            : recommended_worker_count(topology_);
        const bool pool_on = config.enabled && config.workers.enabled && budget > 0;
        worker_pool_.start(budget, static_cast<std::size_t>(std::clamp(config.workers.max_queue, 8, 512)), pool_on);
        addon_engine_.policies().set_policy_mode("optimizer-internal-workers",
                                                   pool_on ? PolicyMode::Enabled : PolicyMode::Disabled);
        addon_engine_.policies().set_runtime_active("optimizer-internal-workers", pool_on,
                                                    pool_on ? "enabled_active" : "disabled_sync_fallback");
    }

    void handle_diagnostics_command(endstone::CommandSender &sender, const std::vector<std::string> &args) {
        auto send = [&sender](std::string_view message) { sender.sendMessage("{}", message); };
        if (args.size() == 1 || args[1] == "process") {
            const auto p = native_diagnostics_.process_json();
            if (!p.value("available", false)) {
                send("Native process diagnostics snapshot not yet collected.");
                return;
            }
            send(std::format("Process: threads={} ({}) | cpu_s={} ({}) | rss={} B ({}) | self={:.1f} us",
                             p["thread_count"].dump(), p["thread_source"].get<std::string>(),
                             p["cpu_time_s"].dump(), p["cpu_source"].get<std::string>(),
                             p["rss_bytes"].dump(), p["memory_source"].get<std::string>(),
                             p["collection_us"].get<double>()));
            return;
        }
        if (args[1] == "hardware") {
            send(hardware_profile().dump());
            return;
        }
        if (args[1] == "capabilities") {
            const auto fp = host_fingerprint_.value_or(RuntimeFingerprint{"", std::nullopt, "", std::nullopt,
                                                                          endstone_, bedrock_, api_, windows_x64, false, "", ""});
            const auto mask = extensions_.active_capabilities();
            for (const auto &c : evaluate_capabilities(fp, mask)) {
                send(std::format("{} [{}] impl={} sup={} en={} | fallback={}",
                                 c.id, name(c.state), c.implemented ? "y" : "n",
                                 c.supported ? "y" : "n", c.enabled ? "y" : "n", c.fallback_behavior));
            }
            return;
        }
        if (args[1] == "native") {
            send(native_observer_status_json().dump());
            return;
        }
        if (args[1] == "incidents") {
            const auto incs = native_diagnostics_.incidents_json();
            if (incs.empty()) send("No native diagnostic incidents recorded.");
            else for (const auto &inc : incs)
                send(std::format("[{}] {} ({}) | {}",
                                 inc["state"].get<std::string>(), inc["id"].get<std::string>(),
                                 inc["severity"].get<std::string>(), inc["explanation"].get<std::string>()));
        }
    }

    void handle_workers_command(endstone::CommandSender &sender, const std::vector<std::string> &args) {
        auto send = [&sender](std::string_view message) { sender.sendMessage("{}", message); };
        if (args.size() == 3 && args[1] == "mode") {
            config_.workers.enabled = (args[2] == "on");
            apply_stage5_config(config_);
            send(std::format("Optimizer internal workers {} (NOT Bedrock engine threads).",
                             config_.workers.enabled ? "enabled" : "disabled (synchronous fallback)"));
            return;
        }
        const auto st = worker_pool_.stats();
        if (args.size() == 2 && args[1] == "budget") {
            send(std::format("Recommended worker budget={} | active={} | hard_max={} (reserves cores for BDS/OS)",
                             recommended_worker_count(topology_), st.worker_count, WorkerPool::kHardMaxWorkers));
            return;
        }
        send(std::format("Workers (Optimizer-only): running={} count={} queue={}/{} peak={} | done={} fail={} cancel={} rej={} sync_fb={}",
                         st.running ? "yes" : "no", st.worker_count, st.queue_depth, st.max_queue_size,
                         st.peak_queue_depth, st.completed, st.failed, st.cancelled, st.rejected, st.sync_fallbacks));
    }

    void apply_autotuning_config(const Config &config) {
        AutotuningConfig ac;
        ac.mode = parse_autotuning_mode(config.autotuning.mode).value_or(AutotuningMode::Advisory);
        ac.profile = parse_tuning_profile(config.autotuning.profile).value_or(TuningProfile::Conservative);
        ac.allow_gameplay_changes = config.autotuning.allow_gameplay_changes;
        ac.max_history = static_cast<std::size_t>(std::clamp(config.autotuning.max_history, 4, 64));
        autotuning_.apply_config(ac, &addon_engine_.policies());
    }

    WorkloadContext current_workload_context() const {
        WorkloadContext wc;
        const auto samples = history_.copy();
        wc.sample_count = samples.size();
        if (!samples.empty()) {
            wc.sample_period_s = std::max(0.0, samples.back().uptime_s - samples.front().uptime_s);
            double sum_mspt = 0.0, sum_tps = 0.0;
            std::size_t nm = 0, nt = 0;
            for (const auto &s : samples) {
                if (s.mspt) { sum_mspt += *s.mspt; ++nm; }
                if (s.tps) { sum_tps += *s.tps; ++nt; }
            }
            if (nm) wc.mean_mspt = sum_mspt / static_cast<double>(nm);
            if (nt) wc.mean_tps = sum_tps / static_cast<double>(nt);
            wc.players = static_cast<double>(samples.back().players);
        }
        const auto gstat = entity_governor_.status_json();
        wc.observed_entities = gstat.value("observed_entities", std::size_t{0});
        const auto gassess = entity_governor_.assess_workload();
        wc.entity_assessment = gassess.value("classification", std::string("insufficient_evidence"));
        const auto asnap = addon_engine_.profiler().snapshot(elapsed_uptime_s());
        for (const auto &sp : asnap.scheduler_pressure) wc.addon_pending_tasks += sp.sync_pending + sp.async_pending;
        wc.addon_pressure_detected = wc.addon_pending_tasks >= 10 || !detect_hotspots(asnap).empty();
        const auto mem = system_memory();
        if (mem["available_bytes"].is_number_unsigned() && mem["physical_bytes"].is_number_unsigned() &&
            mem["physical_bytes"].get<std::uint64_t>() > 0) {
            wc.low_memory_headroom = mem["available_bytes"].get<std::uint64_t>() * 10ULL <=
                                     mem["physical_bytes"].get<std::uint64_t>();
        }
        const auto st = storage_info();
        wc.low_storage_space = st.value("low_space_warning", false);
        return wc;
    }

    void handle_tune_command(endstone::CommandSender &sender, const std::vector<std::string> &args) {
        auto send = [&sender](std::string_view message) { sender.sendMessage("{}", message); };
        if (args.size() == 2 && args[1] == "recommend") {
            const auto plan = make_tuning_plan();
            if (plan.contains("error")) send(plan.at("error").get<std::string>());
            else if (plan.at("recommendations").empty()) send("No supported configuration proposal for the current profile and settings.");
            else for (const auto &change : plan.at("recommendations")) send(change.dump());
            return;
        }
        if (args.size() == 1 || args[1] == "status") {
            const auto st = autotuning_.status_json();
            send(std::format("Autotuning mode={} | profile={} | automatic={} | pending_restart={} | rollback={}",
                             st["mode"].get<std::string>(), st["profile"].get<std::string>(),
                             st["automatic_mode_available"].get<bool>() ? "yes" : "unavailable",
                             st["has_pending_restart"].get<bool>() ? "yes" : "no",
                             st["rollback_available"].get<bool>() ? "yes" : "no"));
            return;
        }
        if (args[1] == "hardware") {
            send(hardware_profile().dump());
            return;
        }
        if (args[1] == "properties") {
            Properties cur;
            try { cur = performance_properties(read_bounded("server.properties", 1024 * 1024)); } catch (const std::exception &) {}
            for (const auto &p : property_registry_json(cur)) {
                send(std::format("{} | {} | restart={} | gameplay={}",
                                 p["id"].get<std::string>(), p["category"].get<std::string>(),
                                 p["restart_required"].get<bool>() ? "yes" : "no",
                                 p["gameplay_impact"].get<bool>() ? "yes" : "no"));
            }
            return;
        }
        if (args[1] == "profiles") {
            send("Profiles: conservative (default), balanced, performance (gameplay tradeoffs), custom (validated overrides).");
            return;
        }
        if (args[1] == "profile" && args.size() == 3) {
            if (const auto prof = parse_tuning_profile(args[2])) {
                autotuning_.set_profile(*prof, &addon_engine_.policies());
                config_.autotuning.profile = std::string(name(*prof));
                send(std::format("Selected profile {} (NOT applied; run /eo tune plan and /eo tune preview).", name(*prof)));
            }
            return;
        }
        if (args[1] == "mode" && args.size() == 3) {
            if (const auto m = parse_autotuning_mode(args[2])) {
                std::string msg;
                const bool ok = autotuning_.set_mode(*m, msg, &addon_engine_.policies());
                if (ok) config_.autotuning.mode = std::string(name(*m));
                send(msg);
            }
            return;
        }
        if (args[1] == "plan") {
            try {
                const auto text = read_bounded("server.properties", 1024 * 1024);
                const auto fp = host_fingerprint_.value_or(RuntimeFingerprint{"", std::nullopt, "", std::nullopt,
                                                                              endstone_, bedrock_, api_, windows_x64, false, "", ""});
                const auto plan = autotuning_.generate_plan(text, hardware_profile(), fp, current_workload_context());
                send(std::format("Plan #{} [{}] workload={} | changes={} | gameplay={} | restart={}",
                                 plan.plan_id, name(plan.profile), plan.workload_class,
                                 plan.changes.size(), plan.has_gameplay_changes ? "yes" : "no",
                                 plan.requires_restart ? "yes" : "no"));
                send(plan.summary);
                for (const auto &w : plan.warnings) send("Warning: " + w);
            } catch (const std::exception &ex) {
                send(std::format("Plan generation failed: {}", ex.what()));
            }
            return;
        }
        if (args[1] == "preview") {
            if (!autotuning_.last_plan()) {
                send("No plan generated yet. Run /eo tune plan first.");
                return;
            }
            send(autotuning_.preview_plan(*autotuning_.last_plan()).dump());
            return;
        }
        if (args[1] == "apply") {
            if (!autotuning_.last_plan()) {
                send("No plan generated yet. Run /eo tune plan first.");
                return;
            }
            const bool approved = (autotuning_.mode() == AutotuningMode::Assisted);
            const auto res = autotuning_.apply_plan(*autotuning_.last_plan(), "server.properties",
                                                    getDataFolder() / "tuning-backups",
                                                    approved, config_.autotuning.allow_gameplay_changes);
            send(std::format("[{}] {}", name(res.status), res.message));
            return;
        }
        if (args[1] == "rollback") {
            const auto res = autotuning_.rollback_last("server.properties");
            send(std::format("[{}] {}", name(res.status), res.message));
            return;
        }
        if (args[1] == "history") {
            const auto h = autotuning_.history_json();
            send(std::format("Tuning history entries: {} | rollback available: {}",
                             h.size(), autotuning_.status_json()["rollback_available"].get<bool>() ? "yes" : "no"));
        }
    }

    void apply_governor_config(const Config &config) {
        EntityGovernorConfig gc;
        gc.mode = parse_governor_mode(config.entity_governor.mode).value_or(GovernorMode::Monitoring);
        gc.entity_warning_threshold = static_cast<std::size_t>(std::max(100, config.entity_governor.entity_warning_threshold));
        gc.region_density_threshold = static_cast<std::size_t>(std::max(16, config.entity_governor.region_density_threshold));
        gc.region_size_chunks = config.entity_governor.region_size_chunks;
        gc.max_tracked_regions = static_cast<std::size_t>(std::max(16, config.entity_governor.max_tracked_regions));
        gc.max_history = static_cast<std::size_t>(std::max(8, config.entity_governor.max_history));
        gc.spatial_interval_seconds = config.entity_governor.spatial_interval_seconds;
        gc.collection_budget_us = config.entity_governor.collection_budget_us;
        gc.recovery_seconds = config.entity_governor.recovery_seconds;
        gc.slow_mspt_threshold = config.slow_mspt;
        entity_governor_.apply_config(gc, &addon_engine_.policies());
    }

    void handle_governor_command(endstone::CommandSender &sender, const std::vector<std::string> &args) {
        auto send = [&sender](std::string_view message) { sender.sendMessage("{}", message); };
        if (args.size() == 1 || args[1] == "status") {
            const auto st = entity_governor_.status_json();
            send(std::format("Governor mode={} | stride={}x{} | observed={}/{} | hotspots={} | incidents={}",
                             st["mode"].get<std::string>(), st["sampling_stride"].get<std::uint32_t>(),
                             st["degraded_sampling"].get<bool>() ? " (degraded)" : "",
                             st["observed_entities"].get<std::size_t>(), st["total_in_level"].get<std::size_t>(),
                             st["active_hotspots"].get<std::size_t>(), st["active_incidents"].get<std::size_t>()));
            return;
        }
        if (args[1] == "mode" && args.size() == 3) {
            if (const auto m = parse_governor_mode(args[2])) {
                entity_governor_.set_mode(*m, &addon_engine_.policies());
                config_.entity_governor.mode = args[2];
                send(std::format("Entity governor mode set to {} (gameplay/entities untouched).", args[2]));
            }
            return;
        }
        if (args[1] == "assess") {
            const auto a = entity_governor_.assess_workload();
            send(std::format("[{}] {} | {} (confidence: {}, causation: false)",
                             a["severity"].get<std::string>(), a["classification"].get<std::string>(),
                             a["explanation"].get<std::string>(), a["confidence"].get<std::string>()));
            return;
        }
        if (args[1] == "policies") {
            for (const auto &p : addon_engine_.policies().status_json()["policies"]) {
                const auto id = p["id"].get<std::string>();
                if (id.find("entity") != std::string::npos || id.find("spatial") != std::string::npos) {
                    send(std::format("{} | cfg={} | runtime={} | active={}",
                                     id, p["configured_mode"].get<std::string>(),
                                     p["runtime_state"].get<std::string>(), p["active"].get<bool>() ? "yes" : "no"));
                }
            }
            return;
        }
        if (args[1] == "incidents") {
            const auto incs = entity_governor_.incidents_json();
            if (incs.empty()) send("No entity workload incidents recorded.");
            else for (const auto &inc : incs)
                send(std::format("#{} [{}] {} @ {} ({})",
                                 inc["incident_id"].get<std::uint64_t>(), inc["state"].get<std::string>(),
                                 inc["trigger"].get<std::string>(), inc["location"].get<std::string>(),
                                 inc["severity"].get<std::string>()));
        }
    }

    double elapsed_uptime_s() const {
        return std::chrono::duration<double>(Clock::now() - started_).count();
    }

    void on_plugin_enable(endstone::PluginEnableEvent &) {
        addon_engine_.on_plugin_lifecycle_change();
        capture_plugin_snapshots();
    }

    void on_plugin_disable(endstone::PluginDisableEvent &) {
        addon_engine_.on_plugin_lifecycle_change();
        capture_plugin_snapshots();
    }

    void apply_addon_engine_config(const Config &config) {
        AddonEngineConfig ae;
        ae.enabled = config.enabled && config.addon_engine.enabled;
        ae.profiling_mode = parse_profiling_mode(config.addon_engine.profiling_mode).value_or(ProfilingMode::Basic);
        ae.metadata_cache = config.addon_engine.metadata_cache;
        ae.dependency_cache = config.addon_engine.dependency_cache;
        ae.adaptive_backoff = config.addon_engine.adaptive_backoff;
        ae.sample_interval_ticks = config.addon_engine.sample_interval_ticks;
        ae.max_history_snapshots = static_cast<std::size_t>(std::max(4, config.addon_engine.max_history_snapshots));
        ae.overhead_budget_us = config.addon_engine.overhead_budget_us;
        for (const auto &[k, v] : config.addon_engine.overrides) {
            AddonOverride ov;
            ov.profile_enabled = v.profile_enabled;
            ov.exclude_from_profiling = v.exclude_from_profiling;
            if (v.policy_mode) ov.policy_mode = parse_policy_mode(*v.policy_mode);
            ae.overrides.emplace(k, std::move(ov));
        }
        addon_engine_.apply_config(ae);
    }

    void capture_plugin_snapshots() {
        try {
            auto &server = getServer();
            if (!server.isPrimaryThread()) return;
            std::vector<PluginSnapshot> snaps;
            const auto plugins = server.getPluginManager().getPlugins();
            snaps.reserve(plugins.size());
            for (const auto *p : plugins) {
                if (!p) continue;
                const auto &d = p->getDescription();
                PluginSnapshot s;
                s.name = d.getName();
                s.version = d.getVersion();
                s.api_version = d.getAPIVersion();
                s.description = d.getDescription();
                s.authors = d.getAuthors();
                s.website = d.getWebsite();
                s.data_folder = p->getDataFolder().string();
                s.enabled = p->isEnabled();
                s.loaded = true;
                s.depend = d.getDepend();
                s.soft_depend = d.getSoftDepend();
                s.provides = d.getProvides();
                s.load_before = d.getLoadBefore();
                s.command_count = d.getCommands().size();
                s.permission_count = d.getPermissions().size();
                snaps.push_back(std::move(s));
            }
            addon_engine_.update_plugins(std::move(snaps));
        } catch (const std::exception &) {
            getLogger().warning("[ADDON-002] Could not snapshot loaded plugins");
        }
    }

    void observe_addon_pressure(const Sample &s) {
        if (!config_.addon_engine.enabled || addon_engine_.profiler().mode() == ProfilingMode::Off) return;
        if (s.uptime_s < next_addon_sample_) return;
        const auto start = Clock::now();
        next_addon_sample_ = s.uptime_s + std::max(1.0, config_.addon_engine.sample_interval_ticks / 20.0);
        try {
            auto &server = getServer();
            if (!server.isPrimaryThread()) return;
            std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> counts;
            for (const auto *task : server.getScheduler().getPendingTasks()) {
                if (!task) continue;
                const auto *owner = task->getOwner();
                const std::string owner_name = owner ? owner->getName() : std::string("unknown");
                if (task->isSync()) ++counts[owner_name].first;
                else ++counts[owner_name].second;
            }
            std::vector<SchedulerPressureEntry> entries;
            entries.reserve(counts.size());
            for (const auto &[id, pair] : counts)
                entries.push_back({id, pair.first, pair.second});
            addon_engine_.profiler().record_scheduler_pressure(entries);
        } catch (const std::exception &) {
            // Leave scheduler pressure empty if unavailable on this runtime.
        }
        const double self_us = elapsed_us(start);
        addon_engine_.profiler().record("EndstoneOptimizer", "addon_pressure_poll", self_us, true, false);
        addon_engine_.profiler().observe_pressure(s.mspt.value_or(0.0), config_.slow_mspt, self_us);
        addon_engine_.record_correlation_point({s.uptime_s, self_us, s.mspt, s.tps,
                                                static_cast<double>(s.players),
                                                s.cpu_pct_one_core, s.resident_bytes});
    }

    void handle_addons_command(endstone::CommandSender &sender, const std::vector<std::string> &args) {
        auto send = [&sender](std::string_view message) { sender.sendMessage("{}", message); };
        const double uptime = elapsed_uptime_s();
        if (args.size() == 1 || args[1] == "list") {
            capture_plugin_snapshots();
            const auto audit = addon_engine_.audit_current(api_, std::filesystem::current_path());
            send(std::format("Add-ons: {} plugins, {} packs | assessment: {}",
                             audit["plugins"].size(), audit["packs"].size(),
                             audit["compatibility_assessment"].get<std::string>()));
            for (const auto &p : audit["plugins"]) {
                send(std::format("  [plugin] {} v{} ({}, api {})",
                                 p["name"].get<std::string>(), p["version"].get<std::string>(),
                                 p["status"].get<std::string>(), p["api_version"].get<std::string>()));
            }
            send("Use /eo addons audit | hotspots | policies | history | profile status | export");
            return;
        }
        if (args[1] == "audit") {
            const auto t0 = Clock::now();
            capture_plugin_snapshots();
            const auto audit = addon_engine_.audit_current(api_, std::filesystem::current_path());
            addon_engine_.profiler().record("EndstoneOptimizer", "addon_audit", elapsed_us(t0), true, false);
            send(std::format("Audit: {} | findings: {}",
                             audit["compatibility_assessment"].get<std::string>(), audit["findings"].size()));
            for (const auto &f : audit["findings"]) {
                send(std::format("  [{}] {} | {} | {}",
                                 f["severity"].get<std::string>(), f["category"].get<std::string>(),
                                 f["subject"].get<std::string>(), f["issue"].get<std::string>()));
            }
            return;
        }
        if (args[1] == "hotspots") {
            const auto snap = addon_engine_.profiler().snapshot(uptime);
            const auto hs = detect_hotspots(snap);
            if (hs.empty()) {
                send("No confirmed multi-sample hotspots in the current profiling session.");
                return;
            }
            for (const auto &h : hs) {
                send(std::format("[{}] {} / {} | {} | scope: {}",
                                 name(h.severity), h.addon_id, h.category,
                                 h.confidence, name(h.attribution_scope)));
            }
            return;
        }
        if (args[1] == "policies") {
            const auto st = addon_engine_.policies().status_json();
            for (const auto &p : st["policies"]) {
                send(std::format("{} | cfg={} | runtime={} | active={}",
                                 p["id"].get<std::string>(), p["configured_mode"].get<std::string>(),
                                 p["runtime_state"].get<std::string>(), p["active"].get<bool>() ? "yes" : "no"));
            }
            return;
        }
        if (args[1] == "history") {
            send(std::format("Committed profiling snapshots: {} | current session #{} ({} mode)",
                             addon_engine_.profiler().history().size(),
                             addon_engine_.profiler().snapshot(uptime).session_id,
                             name(addon_engine_.profiler().mode())));
            return;
        }
        if (args[1] == "export") {
            send(queue_report(history_, "addons", false));
            return;
        }
        if (args[1] == "profile" && args.size() == 3) {
            if (args[2] == "status") {
                const auto snap = addon_engine_.profiler().snapshot(uptime);
                send(std::format("Profiler mode={} | stride={}x | skipped={} | self={:.1f} us | summaries={}",
                                 name(snap.mode), snap.sampling_stride, snap.skipped_by_stride,
                                 snap.profiler_self_us, snap.summaries.size()));
            } else if (const auto parsed = parse_profiling_mode(args[2])) {
                addon_engine_.profiler().commit_history(uptime);
                addon_engine_.profiler().set_mode(*parsed);
                addon_engine_.profiler().reset_session(uptime);
                config_.addon_engine.profiling_mode = args[2];
                apply_addon_engine_config(config_);
                send(std::format("Add-on profiling mode set to {} (session reset; previous snapshot saved).", args[2]));
            }
            return;
        }
        if (args[1] == "policy" && args.size() == 3) {
            for (const auto &p : addon_engine_.policies().entries()) {
                if (p.id == args[2]) {
                    send(std::format("{} | {} | safety={} | runtime={} | rollback: {}",
                                     p.id, p.description, p.safety_level,
                                     p.runtime_state, p.rollback_instructions));
                    return;
                }
            }
            send("Unknown policy id. Run /eo addons policies.");
        }
    }

    std::string compatibility() const {
        return std::format("Endstone {} | Bedrock {} | API {} | {} {} | {}",
                           endstone_, bedrock_, api_, os_name, architecture, name(support_));
    }
    std::string benchmark_status() const {
        if (const auto *history = benchmark_.samples()) return std::format("recording, {} samples", history->size());
        return config_.benchmark ? "idle" : "disabled";
    }

    void warn(std::string_view code, std::string_view message, Clock::time_point now) {
        if (!config_.diagnostics || config_.level == "error") return;
        if (auto suppressed = limiter_.allow(code, now))
            getLogger().warning("[{}] {} ({} similar messages suppressed)", code, message, *suppressed);
    }

    void sample() {
        const auto begin = Clock::now();
        auto &server = getServer();
        Sample s;
        s.uptime_s = std::chrono::duration<double>(begin - started_).count();
        s.timestamp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        s.tps = reading(server.getCurrentTicksPerSecond());
        s.average_tps = reading(server.getAverageTicksPerSecond());
        s.mspt = reading(server.getCurrentMillisecondsPerTick());
        s.average_mspt = reading(server.getAverageMillisecondsPerTick());
        s.tick_usage = reading(server.getCurrentTickUsage());
        s.average_tick_usage = reading(server.getAverageTickUsage());
        s.players = server.getOnlinePlayers().size();
        const auto resource = resources(config_.extended_resources);
        s.cpu_time_s = resource.cpu_time_s;
        s.resident_bytes = resource.resident_bytes;
        if (config_.extended_resources) {
            s.private_bytes = resource.private_bytes;
            s.peak_resident_bytes = resource.peak_resident_bytes;
            s.read_bytes = resource.read_bytes;
            s.write_bytes = resource.write_bytes;
            const auto *previous = history_.last();
            if (previous && previous->cpu_time_s && s.cpu_time_s && s.uptime_s > previous->uptime_s) {
                s.cpu_pct_one_core = reading(100 * (*s.cpu_time_s - *previous->cpu_time_s) / (s.uptime_s - previous->uptime_s));
                static const auto cores = std::thread::hardware_concurrency();
                if (s.cpu_pct_one_core && cores) s.cpu_pct_host = *s.cpu_pct_one_core / cores;
            }
        }
        if (config_.adaptive && config_.entity_observation)
            budget_.observe(s, std::clamp(config_.interval / 5.0, 3.0, 10.0));
        s.sample_us = elapsed_us(begin);
        observe_entities(s);
        const auto statistics = Clock::now();
        auto &saved = history_.push(s);
        const auto diagnostics = Clock::now();
        saved.statistics_us = elapsed_us(statistics);
        if (config_.incidents && incidents_.observe(saved))
            warn("SPIKES-001", "Sampled MSPT incident retained; consult the report timeline", begin);
        if (!s.mspt) warn("TELEMETRY-004", "Invalid MSPT sample", begin);
        if (s.mspt && *s.mspt >= config_.slow_mspt)
            warn("TELEMETRY-006", "Sample above the MSPT threshold", begin);
        if (elapsed_us(begin) >= config_.overhead_us)
            warn("TELEMETRY-008", "Sampling exceeded the monitoring overhead threshold", begin);
        if (config_.diagnostics && config_.debug && config_.level == "info") {
            if (auto suppressed = limiter_.allow("TELEMETRY-009", begin))
                getLogger().info("[TELEMETRY-009] Collected {} samples ({} messages suppressed)", history_.size(), *suppressed);
        }
        finish_report(false);
        poll_fingerprint(false);
        saved.diagnostics_us = elapsed_us(diagnostics);
        saved.callback_us = elapsed_us(begin);
        if (native_diagnostics_.should_collect(s.uptime_s)) {
            const auto wst = worker_pool_.stats();
            (void)native_diagnostics_.collect(s.uptime_s, &wst);
        }
        if (extensions_.has_active()) {
            const auto obs_t0 = Clock::now();
            try {
                auto *level = getServer().getLevel();
                if (level) {
                    const bool refresh = native_observer_should_refresh_chunks();
                    std::vector<DimensionSnapshot> dims;
                    for (auto *d : level->getDimensions()) {
                        if (!d) continue;
                        DimensionSnapshot ds;
                        ds.name = d->getName();
                        if (refresh) ds.loaded_chunks = d->getLoadedChunks().size();
                        dims.push_back(std::move(ds));
                    }
                    native_observer_record_sample(dims, elapsed_us(obs_t0), refresh, s.uptime_s);
                }
            } catch (const std::exception &) {
                native_observer_record_failure(false);
            }
        }
        addon_engine_.profiler().record("EndstoneOptimizer", "telemetry_sample", saved.callback_us, true, false);
        observe_addon_pressure(s);
        benchmark_.append(saved);
        if (ipc_server_.is_client_connected()) {
            ipc_server_.publish_event("snapshot", ipc_snapshot_json());
        }
    }

    void show_performance(endstone::CommandSender &sender) {
        const auto *s = history_.last();
        if (!s) {
            sender.sendMessage("Sampled server telemetry unavailable.");
            return;
        }
        sender.sendMessage(std::format("Sampled TPS {} | average TPS {} | MSPT {} | average MSPT {} | players {}",
                           display(s->tps), display(s->average_tps), display(s->mspt), display(s->average_mspt), s->players));
        sender.sendMessage(std::format("Tick budget usage {}% | callback {} us | optimizer uptime {:.1f} s",
                           display(s->tick_usage ? Number(*s->tick_usage * 100) : std::nullopt),
                           display(s->callback_us), s->uptime_s));
    }

    std::string queue_report(const History &history, const char *kind, bool html = false) {
        if (worker_.busy()) return "Report worker busy. Retry after export finishes.";
        if (!history.size()) return "No samples to report.";
        const auto id = std::format("{}-{}-{}", kind, stamp_, ++reports_);
        try {
            auto samples = history.copy();
            nlohmann::json metadata = {{"schema_version", 1}, {"kind", kind}, {"plugin", OPTIMIZER_VERSION}, {"endstone", endstone_},
                 {"bedrock", bedrock_}, {"api", api_}, {"os", os_name}, {"architecture", architecture},
                 {"interval_ticks", config_.interval}, {"profile", config_.profile}, {"native_hooks", false},
                 {"analysis_schema_version", 2}, {"incidents", incidents_.records()},
                 {"optimization", optimization_report()}, {"entity_observations", entity_history_},
                 {"addon_intelligence", addon_engine_.summary_json(elapsed_uptime_s(), api_)},
                 {"workload_intelligence", entity_governor_.export_json()},
                 {"autotuning", autotuning_.export_json()},
                 {"native_diagnostics", {{"status", native_diagnostics_.status_json()},
                                         {"process", native_diagnostics_.process_json()},
                                         {"incidents", native_diagnostics_.incidents_json()},
                                         {"observer", native_observer_status_json()}}},
                 {"workers", worker_pool_.status_json()}};
            if (std::string_view(kind) == "advisor") {
                metadata["advisor"] = advice(samples);
                metadata["tuning"] = make_tuning_plan();
            }
            worker_.submit({getDataFolder() / "reports" / id, std::move(metadata), std::move(samples),
                            history.dropped(), history.storage_bytes(), html});
        } catch (const std::exception &) {
            getLogger().error("[BENCHMARK-005] Could not schedule report export");
            return "Could not schedule report export.";
        }
        return "Report queued: " + id;
    }

    void poll_fingerprint(bool wait) {
        if (!pending_fingerprint_.valid()) return;
        if (!wait && pending_fingerprint_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        try {
            host_fingerprint_ = verify_runtime_fingerprint(
                pending_fingerprint_.get(), endstone_, bedrock_, api_, windows_x64);
            if (!wait) {
                getLogger().info("[RUNTIME-003] Host fingerprint ready (pinned match: {})",
                                 host_fingerprint_->pinned_match ? "yes" : "no");
                if (config_.native_diagnostics.experimental_observer && host_fingerprint_->pinned_match && !extensions_.has_active()) {
                    const auto *desc = native_observer_extension_descriptor(*host_fingerprint_);
                    const auto rr = extensions_.try_register(desc, *host_fingerprint_, true);
                    getLogger().info("[OBSERVER-001] eo_native_boundary_observer registration: {}", name(rr));
                }
            }
        } catch (const std::exception &) {
            getLogger().warning("[RUNTIME-003] Host fingerprint check failed; native extensions remain closed");
        }
    }

    void finish_report(bool wait) {
        try {
            if (auto id = wait ? worker_.drain() : worker_.poll())
                getLogger().info("[BENCHMARK-003] Report ready: {}", *id);
        } catch (const std::exception &) {
            getLogger().error("[BENCHMARK-005] Report export failed");
        }
    }

    Config config_;
    nlohmann::json topology_;
    Support support_ = Support::Unknown;
    std::string endstone_, bedrock_, api_;
    Clock::time_point started_{};
    std::int64_t stamp_{};
    unsigned reports_{};
    RateLimit limiter_;
    History history_{16};
    nlohmann::json ipc_ready_info() const {
        return {
            {"optimizer_version", OPTIMIZER_VERSION},
            {"protocol_version", ipc::kProtocolVersion},
            {"endstone", endstone_},
            {"bedrock", bedrock_},
            {"api", api_},
            {"os", os_name},
            {"arch", architecture},
            {"support", name(support_)},
            {"gate_a_status", "unsupported"},
            {"gate_b_status", "open"},
            {"bedrock_engine_multithreading", false},
            {"durable_generation_verified", nullptr},
            {"capabilities", nlohmann::json::array({
                "snapshot", "addons", "workload", "autotune", "diagnostics",
                "workers", "worldprep", "reports", "config"
            })},
        };
    }

    nlohmann::json ipc_snapshot_json() const {
        const auto *s = history_.last();
        const auto fp = host_fingerprint_.value_or(RuntimeFingerprint{
            "", std::nullopt, "", std::nullopt, endstone_, bedrock_, api_, windows_x64, false, "", ""});
        const auto caps = evaluate_capabilities(fp, extensions_.active_capabilities());
        nlohmann::json tel = {
            {"available", s != nullptr},
            {"tps", (s && s->tps) ? nlohmann::json(*s->tps) : nlohmann::json(nullptr)},
            {"average_tps", (s && s->average_tps) ? nlohmann::json(*s->average_tps) : nlohmann::json(nullptr)},
            {"mspt", (s && s->mspt) ? nlohmann::json(*s->mspt) : nlohmann::json(nullptr)},
            {"average_mspt", (s && s->average_mspt) ? nlohmann::json(*s->average_mspt) : nlohmann::json(nullptr)},
            {"players", s ? nlohmann::json(s->players) : nlohmann::json(nullptr)},
            {"uptime_s", s ? nlohmann::json(s->uptime_s) : nlohmann::json(elapsed_uptime_s())},
            {"cpu_pct_one_core", (s && s->cpu_pct_one_core) ? nlohmann::json(*s->cpu_pct_one_core) : nlohmann::json(nullptr)},
            {"resident_bytes", (s && s->resident_bytes) ? nlohmann::json(*s->resident_bytes) : nlohmann::json(nullptr)},
            {"history_samples", history_.size()},
            {"history_dropped", history_.dropped()},
        };
        const auto *lvl = getServer().getLevel();
        return {
            {"schema_version", 1},
            {"optimizer_version", OPTIMIZER_VERSION},
            {"runtime", {
                {"endstone", endstone_},
                {"bedrock", bedrock_},
                {"api", api_},
                {"os", os_name},
                {"arch", architecture},
                {"support", name(support_)},
                {"world", lvl ? nlohmann::json(lvl->getName()) : nlohmann::json(nullptr)},
                {"pinned_match", fp.pinned_match},
                {"executable_sha256", fp.executable_sha256 ? nlohmann::json(*fp.executable_sha256) : nlohmann::json(nullptr)},
            }},
            {"telemetry", std::move(tel)},
            {"policies", addon_engine_.policies().status_json()},
            {"addons", addon_engine_.summary_json(elapsed_uptime_s(), api_)},
            {"workload", entity_governor_.status_json()},
            {"autotuning", autotuning_.status_json()},
            {"native_diagnostics", {
                {"status", native_diagnostics_.status_json()},
                {"process", native_diagnostics_.process_json()},
                {"incidents", native_diagnostics_.incidents_json()},
                {"observer", native_observer_status_json()},
            }},
            {"workers", worker_pool_.status_json()},
            {"world_preparation", world_prep_.status_json()},
            {"capabilities", capability_layer_json(fp, caps, extensions_.active_capabilities())},
            {"gate_a_status", "unsupported"},
            {"gate_b_status", "open"},
            {"bedrock_engine_multithreading", false},
            {"durable_generation_verified", nullptr},
            {"ipc", ipc_server_.status_json()},
        };
    }

    ipc::Response handle_ipc_request(const ipc::Request &req) {
        ipc::Response res;
        res.id = req.id;
        const auto &a = req.action;
        const auto &p = req.params;
        auto ok = [&](nlohmann::json payload, std::string code = "ok") {
            res.ok = true;
            res.code = std::move(code);
            res.payload = std::move(payload);
            return res;
        };
        auto fail = [&](std::string code, std::string message) {
            res.ok = false;
            res.code = std::move(code);
            res.payload = {{"error", std::move(message)}};
            return res;
        };
        if (a == "ping") return ok({{"pong", true}, {"optimizer_version", OPTIMIZER_VERSION}});
        if (a == "snapshot.get") return ok(ipc_snapshot_json());

        // Stage 2: Add-on Performance Engine
        if (a == "addons.set_mode") {
            const auto mode_str = p.value("mode", std::string{});
            const auto m = parse_profiling_mode(mode_str);
            if (!m) return fail("invalid_param", "Invalid profiling mode (off, basic, detailed, adaptive)");
            addon_engine_.profiler().set_mode(*m);
            config_.addon_engine.profiling_mode = std::string(name(*m));
            return ok({{"profiling_mode", name(*m)}});
        }
        if (a == "addons.audit") return ok(addon_engine_.audit_current(api_));
        if (a == "addons.hotspots") return ok(hotspots_json(detect_hotspots(addon_engine_.profiler().snapshot(elapsed_uptime_s()))));
        if (a == "addons.history") {
            nlohmann::json items = nlohmann::json::array();
            for (const auto &h : addon_engine_.profiler().history()) items.push_back(profiler_snapshot_json(h));
            return ok({{"entries", std::move(items)}});
        }
        if (a == "addons.policies") return ok(addon_engine_.policies().status_json());
        if (a == "addons.set_policy") {
            const auto id = p.value("id", std::string{});
            const auto mode_str = p.value("mode", std::string{});
            const auto m = parse_policy_mode(mode_str);
            if (id.empty() || !m) return fail("invalid_param", "Requires valid policy id and mode");
            if (!addon_engine_.policies().set_policy_mode(id, *m)) return fail("not_found", "Unknown policy id");
            return ok({{"id", id}, {"mode", name(*m)}});
        }

        // Stage 3: Workload & Entities
        if (a == "workload.status") return ok(entity_governor_.status_json());
        if (a == "workload.set_mode") {
            const auto m = parse_governor_mode(p.value("mode", std::string{}));
            if (!m) return fail("invalid_param", "Invalid governor mode");
            entity_governor_.set_mode(*m, &addon_engine_.policies());
            config_.entity_governor.mode = std::string(name(*m));
            return ok({{"mode", name(*m)}});
        }
        if (a == "workload.assess") return ok(entity_governor_.export_json());
        if (a == "workload.hotspots") return ok({{"hotspots", entity_governor_.hotspots_json()}});
        if (a == "workload.history") return ok({{"entries", entity_governor_.history_json()}});
        if (a == "workload.incidents") return ok({{"incidents", entity_governor_.incidents_json()}});

        // Stage 4: Autotuning
        if (a == "autotune.status") return ok(autotuning_.status_json());
        if (a == "autotune.hardware") return ok(hardware_profile());
        if (a == "autotune.properties") return ok(autotuning_.export_json());
        if (a == "autotune.set_profile") {
            const auto prof = parse_tuning_profile(p.value("profile", std::string{}));
            if (!prof) return fail("invalid_param", "Invalid tuning profile");
            autotuning_.set_profile(*prof, &addon_engine_.policies());
            config_.autotuning.profile = std::string(name(*prof));
            return ok({{"profile", name(*prof)}});
        }
        if (a == "autotune.set_mode") {
            const auto m = parse_autotuning_mode(p.value("mode", std::string{}));
            if (!m) return fail("invalid_param", "Invalid autotuning mode");
            std::string msg;
            if (!autotuning_.set_mode(*m, msg, &addon_engine_.policies())) return fail("rejected", msg);
            config_.autotuning.mode = std::string(name(*m));
            return ok({{"mode", name(*m)}, {"message", msg}});
        }
        if (a == "autotune.plan") {
            const auto text = read_bounded("server.properties", 1024 * 1024);
            const auto fp = host_fingerprint_.value_or(RuntimeFingerprint{
                "", std::nullopt, "", std::nullopt, endstone_, bedrock_, api_, windows_x64, false, "", ""});
            const auto plan = autotuning_.generate_plan(text, hardware_profile(), fp, current_workload_context());
            return ok(autotuning_.preview_plan(plan));
        }
        if (a == "autotune.preview") {
            if (!autotuning_.last_plan()) return fail("no_plan", "Generate a plan first");
            return ok(autotuning_.preview_plan(*autotuning_.last_plan()));
        }
        if (a == "autotune.apply") {
            if (!p.value("confirm", false)) return fail("confirmation_required", "Explicit confirm:true required");
            if (!autotuning_.last_plan()) return fail("no_plan", "Generate a plan first");
            const bool approved = (autotuning_.mode() == AutotuningMode::Assisted);
            const auto r = autotuning_.apply_plan(*autotuning_.last_plan(), "server.properties",
                                                  getDataFolder() / "tuning-backups",
                                                  approved, config_.autotuning.allow_gameplay_changes);
            return ok({{"status", name(r.status)}, {"message", r.message}, {"backup_path", r.backup_path}});
        }
        if (a == "autotune.rollback") {
            const auto r = autotuning_.rollback_last("server.properties");
            return ok({{"status", name(r.status)}, {"message", r.message}});
        }
        if (a == "autotune.history") return ok({{"entries", autotuning_.history_json()}});

        // Stage 5: Native Diagnostics & Workers
        if (a == "diagnostics.process") return ok(native_diagnostics_.process_json());
        if (a == "diagnostics.hardware") return ok(hardware_profile());
        if (a == "diagnostics.capabilities") {
            const auto fp = host_fingerprint_.value_or(RuntimeFingerprint{
                "", std::nullopt, "", std::nullopt, endstone_, bedrock_, api_, windows_x64, false, "", ""});
            return ok(capability_layer_json(fp, evaluate_capabilities(fp, extensions_.active_capabilities()),
                                            extensions_.active_capabilities()));
        }
        if (a == "diagnostics.native") return ok(native_observer_status_json());
        if (a == "diagnostics.incidents") return ok({{"incidents", native_diagnostics_.incidents_json()}});
        if (a == "workers.status") return ok(worker_pool_.status_json());
        if (a == "workers.set_enabled") {
            const bool en = p.value("enabled", true);
            config_.workers.enabled = en;
            apply_stage5_config(config_);
            return ok(worker_pool_.status_json());
        }

        // Stage 6/7: World Preparation
        if (a == "worldprep.status") return ok(world_prep_.status_json());
        if (a == "worldprep.progress") return ok(world_prep_.progress_json());
        if (a == "worldprep.areas") return ok(world_prep_.areas_json());
        if (a == "worldprep.retries") return ok(world_prep_.retries_json());
        if (a == "worldprep.history") return ok(world_prep_.history_json());
        if (a == "worldprep.about") return ok(WorldPreparationManager::about_json());
        if (a == "worldprep.recovery") {
            const auto *lvl = getServer().getLevel();
            const bool runtime_ok = x64 && (support_ == Support::Supported || support_ == Support::Partial);
            return ok(world_prep_.recovery_json(lvl ? lvl->getName() : std::string{}, lvl ? lvl->getSeed() : 0, runtime_ok));
        }
        if (a == "worldprep.recovery_clear") {
            if (!p.value("confirm", false)) return fail("confirmation_required", "Explicit confirm:true required");
            world_prep_.clear_recovery();
            clear_world_prep_marker();
            return ok({{"recovery_cleared", true}});
        }
        if (a == "worldprep.plan") {
            const auto doc = p.contains("plan") && p["plan"].is_object()
                ? p["plan"]
                : nlohmann::json::parse(read_bounded(getDataFolder() / "pregeneration.json", 65536));
            const auto plan = world_prep_.plan_operation(parse_world_prep_plan_spec(doc));
            return ok(plan.preview_json());
        }
        if (a == "worldprep.save_plan") {
            if (!p.contains("plan") || !p["plan"].is_object())
                return fail("invalid_param", "Requires plan JSON object");
            const auto spec = parse_world_prep_plan_spec(p["plan"]);
            const auto plan = build_world_prep_plan(spec);
            std::filesystem::create_directories(getDataFolder());
            const auto target = getDataFolder() / "pregeneration.json";
            const auto tmp = getDataFolder() / "pregeneration.json.eo.tmp";
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out << p["plan"].dump(2) << '\n';
            out.close();
            std::filesystem::rename(tmp, target);
            return ok(plan.preview_json());
        }
        if (a == "worldprep.start") {
            if (!p.value("confirm", false)) return fail("confirmation_required", "Explicit confirm:true required");
            const auto out = world_prep_command({"pregenerate", "start", "confirm"});
            if (out.starts_with("World preparation ")) return fail("rejected", out);
            return ok(nlohmann::json::parse(out));
        }
        if (a == "worldprep.pause") return ok(nlohmann::json::parse(world_prep_command({"pregenerate", "pause"})));
        if (a == "worldprep.resume") return ok(nlohmann::json::parse(world_prep_command({"pregenerate", "resume"})));
        if (a == "worldprep.cancel") return ok(nlohmann::json::parse(world_prep_command({"pregenerate", "cancel"})));

        // Reports & Config
        if (a == "reports.export") {
            const auto kind = p.value("kind", std::string("advisor"));
            if (kind != "advisor" && kind != "optimization" && kind != "workload" && kind != "history")
                return fail("invalid_param", "Unsupported report kind");
            const bool html = (kind == "history" || kind == "optimization");
            const auto msg = queue_report(history_, kind.c_str(), html);
            return ok({{"message", msg}});
        }
        if (a == "config.get") {
            const auto cfg_path = getDataFolder() / "config.json";
            if (!std::filesystem::exists(cfg_path)) return ok(Config::defaults());
            return ok(nlohmann::json::parse(read_bounded(cfg_path, 1024 * 1024), nullptr, false));
        }
        if (a == "config.validate") {
            if (!p.contains("config") || !p["config"].is_object())
                return fail("invalid_param", "Requires config object");
            (void)Config::parse(p["config"]);
            return ok({{"valid", true}});
        }
        if (a == "config.apply") {
            if (!p.value("confirm", false)) return fail("confirmation_required", "Explicit confirm:true required");
            if (!p.contains("config") || !p["config"].is_object())
                return fail("invalid_param", "Requires config object");
            auto next_cfg = Config::parse(p["config"]);
            const auto cfg_path = getDataFolder() / "config.json";
            const auto tmp = getDataFolder() / "config.json.eo.tmp";
            std::filesystem::create_directories(getDataFolder());
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out << p["config"].dump(2) << '\n';
            out.close();
            std::filesystem::rename(tmp, cfg_path);
            configure_sampler(next_cfg);
            config_ = std::move(next_cfg);
            return ok({{"applied", true}});
        }

        return fail("unknown_action", "Unsupported IPC action: " + a);
    }

    DiagnosticBudget budget_;
    ipc::ManagerIpcServer ipc_server_;
    std::shared_ptr<endstone::Task> ipc_task_;
    WorldPreparationManager world_prep_;
    std::shared_ptr<endstone::Task> world_prep_task_;
    std::filesystem::path world_prep_volume_;
    Number world_prep_last_cpu_, world_prep_cpu_;
    Number world_prep_cached_mem_ratio_;
    std::uintmax_t world_prep_cached_disk_bytes_ = std::uintmax_t(-1);
    Clock::time_point world_prep_last_sample_{};
    std::uint64_t skipped_scans_{};
    std::deque<nlohmann::json> entity_history_;
    EntityValidation entity_validation_;
    double next_entity_sample_{};
    std::uint64_t entity_history_dropped_{};
    IncidentDetector incidents_;
    Benchmark benchmark_;
    ReportWorker worker_;
    std::shared_ptr<endstone::Task> task_, reload_task_;
    std::future<Config> pending_config_;
    std::future<RuntimeFingerprint> pending_fingerprint_;
    std::optional<RuntimeFingerprint> host_fingerprint_;
    AddonEngine addon_engine_;
    EntityGovernor entity_governor_;
    AutotuningEngine autotuning_;
    ExtensionRegistry extensions_;
    WorkerPool worker_pool_;
    NativeDiagnostics native_diagnostics_;
    double next_addon_sample_{};
};
} // namespace

ENDSTONE_PLUGIN("optimizer", OPTIMIZER_VERSION, Optimizer)
{
    description = "Native Bedrock telemetry, incident detection and performance analysis";
    authors = {"BuilderH7X"};
    prefix = "EndstoneOptimizer";
    website = "https://github.com/BuilderH7X/endstone-optimizer";
    command("eo").description("Endstone Optimizer commands")
        .usages("/eo [action: string] [option: string] [module: string]").permissions("endstoneoptimizer.read");
    permission("endstoneoptimizer.read").default_(endstone::PermissionDefault::True);
    permission(admin_permission).default_(endstone::PermissionDefault::Operator);
}
