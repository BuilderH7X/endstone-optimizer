#include "optimizer/Analysis.hpp"

#include <endstone/plugin/plugin.h>
#include <endstone/plugin/plugin_manager.h>
#include <endstone/scheduler/scheduler.h>
#include <endstone/scheduler/task.h>
#include <format>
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
        started_ = Clock::now();
        stamp_ = std::chrono::system_clock::now().time_since_epoch().count();
        getLogger().info("========================================");
        getLogger().info("Endstone Optimizer v" OPTIMIZER_VERSION " | More add-ons. Less lag.");
        getLogger().info("[RUNTIME-001] {}", compatibility());
        if (support_ != Support::Supported)
            getLogger().warning("[COMPATIBILITY-002] Runtime outside the verified telemetry baseline");
        getLogger().info("[HOOKS-001] Experimental native hooks disabled");
        try {
            configure_sampler(config_);
            getLogger().info("[TELEMETRY-001] Sampled telemetry {}", task_ ? "active" : "disabled");
        } catch (const std::exception &) {
            getLogger().error("[TELEMETRY-005] Scheduler initialization failed");
        }
        getLogger().info("[CORE-001] Endstone Optimizer enabled");
        getLogger().info("========================================");
    }

    void onDisable() override {
        if (task_) task_->cancel();
        task_.reset();
        if (reload_task_) reload_task_->cancel();
        reload_task_.reset();
        if (pending_config_.valid()) pending_config_.wait();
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
                           action == "profile" || action == "spikes" || action == "addons" || action == "hotspots";
        if (!allowed(admin, sender.hasPermission(admin_permission))) {
            send("You do not have permission to run this action.");
            return true;
        }
        finish_report(false);
        if (action == "help") {
            send("/eo help | status | version | tps | stats | modules | compatibility | ticks [histogram] | memory");
            if (sender.hasPermission(admin_permission))
                send("/eo benchmark start|stop|status | report [html] | debug on|off | reload | profile status | spikes | hotspots | addons");
        } else if (action == "compatibility") {
            send(compatibility());
            send("Exact binary identity unavailable through the SDK. Native hook eligibility disabled.");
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
                send(std::format("Safe profile | active modules 0 | telemetry {} | benchmark {} | diagnostics {}",
                                 task_ ? "active" : "disabled", benchmark_status(),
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
        } else if (action == "report") {
            send(queue_report(history_, "history", args.size() == 2));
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
        if (task_) task_->cancel();
        task_ = std::move(replacement);
        history_ = std::move(next);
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
        s.sample_us = elapsed_us(begin);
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
        const auto id = std::format("{}-{}-{}", kind, stamp_, ++reports_);
        try {
            worker_.submit({getDataFolder() / "reports" / id,
                {{"schema_version", 1}, {"kind", kind}, {"plugin", OPTIMIZER_VERSION}, {"endstone", endstone_},
                 {"bedrock", bedrock_}, {"api", api_}, {"os", os_name}, {"architecture", architecture},
                 {"interval_ticks", config_.interval}, {"profile", "safe"}, {"native_hooks", false},
                 {"analysis_schema_version", 2}, {"incidents", incidents_.records()}},
                 history.copy(), history.dropped(), history.storage_bytes(), html});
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
    Support support_ = Support::Unknown;
    std::string endstone_, bedrock_, api_;
    Clock::time_point started_{};
    std::int64_t stamp_{};
    unsigned reports_{};
    RateLimit limiter_;
    History history_{16};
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
        .usages("/eo [action: string] [option: string]").permissions("endstoneoptimizer.read");
    permission("endstoneoptimizer.read").default_(endstone::PermissionDefault::True);
    permission(admin_permission).default_(endstone::PermissionDefault::Operator);
}
