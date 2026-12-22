#include "optimizer/Analysis.hpp"
#include "optimizer/Advisor.hpp"
#include "optimizer/CapabilityLayer.hpp"
#include "optimizer/NativeObserverExtension.hpp"
#include "optimizer/Pregeneration.hpp"
#include "optimizer/EntityAnalysis.hpp"
#include "optimizer/Topology.hpp"

#include <endstone/level/dimension.h>
#include <endstone/plugin/plugin.h>
#include <endstone/plugin/plugin_manager.h>
#include <endstone/scheduler/scheduler.h>
#include <endstone/scheduler/task.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <format>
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

bool env_flag_enabled(const char *name) {
#ifdef _WIN32
    char *value = nullptr;
    std::size_t len = 0;
    const bool ok = _dupenv_s(&value, &len, name) == 0 && value != nullptr;
    const bool enabled = ok && std::string_view(value) == "1";
    std::free(value);
    return enabled;
#else
    const char *value = std::getenv(name);
    return value != nullptr && std::string_view(value) == "1";
#endif
}

struct FingerprintResult {
    RuntimeFingerprint fingerprint;
    double elapsed_us = 0.0;
    bool ok = false;
};

std::string display(Number n) { return n ? std::format("{:.3f}", *n) : "unavailable"; }

class Optimizer : public endstone::Plugin {
public:
    void onLoad() override {
        startup_trace_ = env_flag_enabled("EO_STARTUP_TRACE");
        experimental_ext_opt_in_ = env_flag_enabled("EO_EXPERIMENTAL_EXTENSION");
        const auto start = startup_trace_ ? Clock::now() : Clock::time_point{};
        if (startup_trace_) getLogger().info("EO_STARTUP v1 plugin_load_begin");
        load_config();
        if (startup_trace_) getLogger().info("EO_STARTUP v1 plugin_load_end {:.0f}", elapsed_us(start));
    }

    void onEnable() override {
        const auto start = startup_trace_ ? Clock::now() : Clock::time_point{};
        if (startup_trace_) getLogger().info("EO_STARTUP v1 plugin_enable_begin");
        native_observer_mark_enable();
        auto &server = getServer();
        endstone_ = server.getVersion();
        bedrock_ = server.getMinecraftVersion();
        api_ = getDescription().getAPIVersion();
        support_ = runtime_support(endstone_, bedrock_, api_, windows_x64);
        if (endstone_ != OPTIMIZER_ENDSTONE_SDK) {
            support_ = Support::Unsupported;
            getLogger().warning("[COMPATIBILITY-003] Built for Endstone {}; loaded by {}; startup sampling disabled",
                                OPTIMIZER_ENDSTONE_SDK, endstone_);
        }
        fingerprint_.endstone_version = endstone_;
        fingerprint_.bedrock_version = bedrock_;
        fingerprint_.api_version = api_;
        fingerprint_.windows_x64 = windows_x64;
        fingerprint_.verification_note = "Host executable fingerprint pending background verification.";
        capabilities_ = evaluate_capabilities(fingerprint_, 0);
        try {
            const auto es = endstone_;
            const auto br = bedrock_;
            const auto ap = api_;
            pending_fingerprint_ = std::async(std::launch::async, [es, br, ap] {
                FingerprintResult res;
                const auto fp_start = Clock::now();
                try {
                    res.fingerprint = verify_runtime_fingerprint(host_executable_fingerprint(), es, br, ap, windows_x64);
                    res.ok = true;
                } catch (const std::exception &) {
                    res.fingerprint.verification_note = "Host fingerprint check failed; native extensions fail closed.";
                }
                res.elapsed_us = elapsed_us(fp_start);
                return res;
            });
        } catch (const std::exception &) {
            fingerprint_.verification_note = "Could not launch background fingerprint check; native extensions fail closed.";
        }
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
        getLogger().info("[CAPABILITY-001] Host binary fingerprint scheduled asynchronously");
        try {
            configure_sampler(config_);
            getLogger().info("[TELEMETRY-001] Sampled telemetry {}", task_ ? "active" : "disabled");
        } catch (const std::exception &) {
            getLogger().error("[TELEMETRY-005] Scheduler initialization failed");
        }
        getLogger().info("[CORE-001] Endstone Optimizer enabled");
        if (startup_trace_) getLogger().info("EO_STARTUP v1 plugin_enable_end {:.0f}", elapsed_us(start));
        getLogger().info("========================================");
    }

    void onDisable() override {
        if (pregeneration_task_) pregeneration_task_->cancel();
        try {
            pregeneration_.stop(getServer());
        } catch (const std::exception &error) {
            getLogger().warning("[PREGEN-001] {}", error.what());
        }
        if (task_) task_->cancel();
        task_.reset();
        if (reload_task_) reload_task_->cancel();
        reload_task_.reset();
        if (pending_config_.valid()) pending_config_.wait();
        finish_fingerprint(true);
        if (benchmark_.stop()) getLogger().info("[BENCHMARK-004] Active recording canceled during shutdown");
        finish_report(true);
        extensions_.shutdown_all();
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
                           action == "pregenerate";
        if (!allowed(admin, sender.hasPermission(admin_permission))) {
            send("You do not have permission to run this action.");
            return true;
        }
        finish_report(false);
        if (action == "help") {
            send("/eo help | status | version | tps | stats | modules | compatibility | ticks [histogram] | memory");
            if (sender.hasPermission(admin_permission))
                send("/eo benchmark start|stop|status | report [html|optimization] | debug on|off | reload | profile status | spikes | hotspots | addons");
            if (sender.hasPermission(admin_permission))
                send("Experimental diagnostics: /eo optimize status|modules|validation|conflicts | entities stats|types|dimensions|density");
            if (sender.hasPermission(admin_permission))
                send("/eo hardware | advisor status|analyze|export | tune recommend | pregenerate status");
        } else if (action == "hardware") {
            send(topology_.dump());
        } else if (action == "pregenerate") {
            send(pregeneration_command(args[1]));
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
            const auto plan = make_tuning_plan();
            if (plan.contains("error")) send(plan.at("error").get<std::string>());
            else if (plan.at("recommendations").empty()) send("No supported configuration proposal for the current profile and settings.");
            else for (const auto &change : plan.at("recommendations")) send(change.dump());
        } else if (action == "compatibility") {
            finish_fingerprint(false);
            send(compatibility());
            send(std::format("Host fingerprint: {} | {}",
                             fingerprint_.pinned_match ? "pinned_match" :
                             (pending_fingerprint_.valid() ? "pending" : "unverified"),
                             fingerprint_.verification_note));
            send(std::format("Extension registry: active={} | {}",
                             extensions_.has_active() ? "true" : "false",
                             extensions_.status().dump()));
            send("Native hook acceleration remains disabled (fail-closed) until verified ABI and gain.");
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
                const auto label = config_.profile == "safe" ? "Safe" :
                                   config_.profile == "balanced" ? "Balanced" :
                                   config_.profile == "performance" ? "Performance" : "Extreme";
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
        } else if (action == "hotspots" || action == "addons") {
            send("Import local profiles and inventory with benchmarks/tools/analyze.py. See docs/profiling.md.");
        } else if (action == "entities") {
            if (args[1] == "hotspots" || args[1] == "queries") {
                send("Use the isolated benchmark runner for query counters and the offline profile analyzer for hotspots.");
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
        } else if (action == "optimize") {
            finish_fingerprint(false);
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
                send(std::format("Active engine modules 0 | extensions_active={} | {}",
                                 extensions_.has_active() ? "true" : "false",
                                 extensions_.status().dump()));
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
    void finish_pregeneration_tick() {
        try {
            pregeneration_.tick(getServer());
        } catch (const std::exception &error) {
            getLogger().warning("[PREGEN-002] {}", error.what());
            try {
                pregeneration_.stop(getServer());
            } catch (const std::exception &cleanup) {
                getLogger().warning("[PREGEN-001] {}", cleanup.what());
            }
        }
        if (!pregeneration_.active()) {
            pregeneration_task_->cancel();
            pregeneration_task_.reset();
            getLogger().info("[PREGEN-003] {}", pregeneration_.status().dump());
        }
    }

    std::string pregeneration_command(std::string_view action) {
        try {
            auto &server = getServer();
            if (action == "start") {
                if (!x64 || (support_ != Support::Supported && support_ != Support::Partial))
                    return "Pregeneration requires the verified SDK and loader version.";
                pregeneration_.start(server, getDataFolder());
                try {
                    pregeneration_task_ = server.getScheduler().runTaskTimer(*this, [this] { finish_pregeneration_tick(); }, 20, 20);
                } catch (...) {
                    pregeneration_.stop(server);
                    throw;
                }
            } else if (action == "pause") pregeneration_.pause(server);
            else if (action == "resume") pregeneration_.resume();
            else if (action == "cancel") {
                pregeneration_.stop(server);
                if (pregeneration_task_) pregeneration_task_->cancel();
                pregeneration_task_.reset();
            }
            return pregeneration_.status().dump();
        } catch (const std::exception &error) {
            return std::format("Pregeneration operation rejected: {}", error.what());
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
        result["pregeneration"] = pregeneration_.status();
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
        result["entity_snapshots_overwritten"] = entity_history_dropped_;
        result["acceleration"] = {
            {"schema_version", 1}, {"active_profile", config_.profile},
            {"fastboot", {{"state", "research_only"}, {"runtime_startup_ms", nullptr}}},
            {"multicore", {{"state", "research_only"}, {"optimizer_workers", 0}}},
            {"world_preparation", pregeneration_.status()},
            {"ram_chunk_cache", {{"state", "unsupported"}, {"resident_chunks", nullptr},
                                  {"memory_bytes", nullptr}, {"evictions", nullptr}}},
            {"network", {{"state", "research_only"}}},
            {"diagnostic_budget", {{"enabled", config_.adaptive},
                                   {"entity_observation_suspended", task_ && config_.entity_observation &&
                                                                    config_.adaptive && budget_.throttled()},
                                   {"skipped_entity_scans", skipped_scans_}}},
        };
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
            std::map<std::tuple<std::string, int, int>, std::size_t> cells;
            std::unordered_map<const endstone::Dimension *, std::string> dimension_names;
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
                    const auto bucket = std::tuple(it->second, static_cast<int>(std::floor(x / 16)),
                                                    static_cast<int>(std::floor(z / 16)));
                    peak_cell = std::max(peak_cell, ++cells[bucket]);
                }
            }
            const auto grouped_us = elapsed_us(begin);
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
                {"dimensions", dimensions}, {"types", types}, {"omitted_type_observations", omitted},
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
        if (endstone_ == OPTIMIZER_ENDSTONE_SDK && config.enabled && config.telemetry)
            replacement = getServer().getScheduler().runTaskTimer(*this, [this] { sample(); },
                                                                  config.interval, config.interval);
        if (pregeneration_task_) pregeneration_task_->cancel();
        try {
            pregeneration_.stop(getServer());
        } catch (const std::exception &error) {
            getLogger().warning("[PREGEN-001] {}", error.what());
        }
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

    void finish_fingerprint(bool wait) {
        if (!pending_fingerprint_.valid()) return;
        if (!wait && pending_fingerprint_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        try {
            auto res = pending_fingerprint_.get();
            fingerprint_ = std::move(res.fingerprint);
            if (startup_trace_) {
                getLogger().info("EO_STARTUP v1 plugin_fingerprint_async {:.0f}", res.elapsed_us);
            }
            getLogger().info("[CAPABILITY-001] Host binary fingerprint: {} ({}) runtime={} ({})",
                             fingerprint_.pinned_match ? "pinned_match" : "unverified",
                             fingerprint_.executable_sha256 ? fingerprint_.executable_sha256->substr(0, 12) + "..." : "unavailable",
                             fingerprint_.runtime_module_basename.empty() ? "none" : fingerprint_.runtime_module_basename,
                             fingerprint_.runtime_module_sha256 ? fingerprint_.runtime_module_sha256->substr(0, 12) + "..." : "unavailable");
            if (!wait && experimental_ext_opt_in_ && fingerprint_.pinned_match && !extensions_.has_active()) {
                const auto *desc = native_observer_extension_descriptor(fingerprint_);
                const auto reason = extensions_.try_register(desc, fingerprint_, true);
                if (reason == ExtensionRejectReason::None) {
                    getLogger().info("[EXTENSION-001] Registered opt-in native boundary observer ({})", desc->id);
                } else {
                    getLogger().warning("[EXTENSION-002] Opt-in native observer rejected: {}", name(reason));
                }
            }
            capabilities_ = evaluate_capabilities(fingerprint_, extensions_.active_capabilities());
        } catch (const std::exception &) {
            fingerprint_.verification_note = "Host fingerprint future failed; native extensions fail closed.";
            capabilities_ = evaluate_capabilities(fingerprint_, 0);
        }
    }

    void sample() {
        const auto begin = Clock::now();
        finish_fingerprint(false);
        auto &server = getServer();
        if ((extensions_.active_capabilities() & static_cast<std::uint64_t>(ExtensionCapabilityBit::StartupInstrumentation)) != 0) {
            const auto obs_start = Clock::now();
            const bool refresh_chunks = native_observer_should_refresh_chunks();
            std::vector<DimensionSnapshot> dims;
            if (auto *level = server.getLevel()) {
                // Single-pass world actor grouping avoids N x EndstoneDimension::getActors() full scans.
                std::unordered_map<const endstone::Dimension *, std::size_t> actor_counts;
                for (const auto *actor : level->getActors()) {
                    if (actor) {
                        ++actor_counts[&actor->getDimension()];
                    }
                }
                const auto dimensions = level->getDimensions();
                dims.reserve(dimensions.size());
                for (auto *dim : dimensions) {
                    if (!dim) continue;
                    const std::string dim_name = dim->getName();
                    std::size_t chunk_count = 0;
                    if (refresh_chunks) {
                        chunk_count = dim->getLoadedChunks().size();
                        cached_dim_chunks_[dim_name] = chunk_count;
                    } else if (const auto it = cached_dim_chunks_.find(dim_name); it != cached_dim_chunks_.end()) {
                        chunk_count = it->second;
                    }
                    const auto ait = actor_counts.find(dim);
                    dims.push_back({dim_name, chunk_count, ait != actor_counts.end() ? ait->second : 0});
                }
            }
            native_observer_record_sample(dims, elapsed_us(obs_start), refresh_chunks);
        }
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
        saved.diagnostics_us = elapsed_us(diagnostics);
        saved.callback_us = elapsed_us(begin);
        benchmark_.append(saved);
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
        finish_fingerprint(false);
        const auto id = std::format("{}-{}-{}", kind, stamp_, ++reports_);
        try {
            const auto prepare_started = Clock::now();
            auto samples = history.copy();
            const auto snapshot_us = elapsed_us(prepare_started);
            nlohmann::json metadata = {{"schema_version", 1}, {"kind", kind}, {"plugin", OPTIMIZER_VERSION}, {"endstone", endstone_},
                 {"bedrock", bedrock_}, {"api", api_}, {"os", os_name}, {"architecture", architecture},
                 {"interval_ticks", config_.interval}, {"profile", config_.profile}, {"native_hooks", false},
                 {"analysis_schema_version", 2}, {"incidents", incidents_.records()},
                 {"optimization", optimization_report()}, {"entity_observations", entity_history_},
                 {"capability_layer", capability_layer_json(fingerprint_, capabilities_, extensions_.active_capabilities())},
                 {"extension_registry", extensions_.status()}};
            if (std::string_view(kind) == "advisor") {
                metadata["advisor"] = advice(samples);
                metadata["tuning"] = make_tuning_plan();
            }
            metadata["report_snapshot_us"] = snapshot_us;
            metadata["report_caller_prepare_us"] = elapsed_us(prepare_started);
            worker_.submit({getDataFolder() / "reports" / id, std::move(metadata), std::move(samples),
                            history.dropped(), history.storage_bytes(), html});
        } catch (const std::exception &) {
            getLogger().error("[BENCHMARK-005] Could not schedule report export");
            return "Could not schedule report export.";
        }
        return "Report queued: " + id;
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
    RuntimeFingerprint fingerprint_;
    std::vector<CapabilityEntry> capabilities_;
    ExtensionRegistry extensions_;
    Support support_ = Support::Unknown;
    bool startup_trace_ = false;
    bool experimental_ext_opt_in_ = false;
    std::future<FingerprintResult> pending_fingerprint_;
    std::unordered_map<std::string, std::size_t> cached_dim_chunks_;
    std::string endstone_, bedrock_, api_;
    Clock::time_point started_{};
    std::int64_t stamp_{};
    unsigned reports_{};
    RateLimit limiter_;
    History history_{16};
    DiagnosticBudget budget_;
    Pregeneration pregeneration_;
    std::shared_ptr<endstone::Task> pregeneration_task_;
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
