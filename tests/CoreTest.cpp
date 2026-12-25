#include "optimizer/Analysis.hpp"
#include "optimizer/Advisor.hpp"
#include "optimizer/EntityAnalysis.hpp"
#include "optimizer/Topology.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>
#include <stdexcept>

void check(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Function> void rejects(Function function) {
    try { function(); } catch (const std::exception &) { return; }
    throw std::runtime_error("Invalid input was accepted");
}

int main() try {
    using namespace eo;
    const auto topology = cpu_topology();
    check(topology["schema_version"] == 1 && topology["os_online_logical"].get<unsigned>() > 0,
          "OS topology returns a positive online CPU count");
    const auto logical = topology["startup_affinity_logical"];
    const auto physical = topology["startup_affinity_physical"];
    check(physical.is_null() || (logical.is_number_unsigned() && physical.get<unsigned>() <= logical.get<unsigned>()),
          "Affinity physical cores fit within logical CPUs");
    const auto temp = std::filesystem::temp_directory_path() /
        ("optimizer-test-" + std::to_string(Clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove_all(path, error); }
    } cleanup{temp};
    const auto config_file = temp / "config.json";
    auto config = Config::load(config_file);
    check(config.telemetry && config.enabled && !config.benchmark && config.interval == 20, "Safe defaults");
    auto doc = Config::defaults();
    check(doc["schema_version"] == 3 && !config.extended_resources && !config.incidents && !config.entity_observation,
          "Version 3 defaults");
    auto legacy = doc;
    legacy["schema_version"] = 1;
    legacy["telemetry"]["sample_interval_ticks"] = 18;
    legacy["analysis"]["extended_resources"] = true;
    check(Config::parse(legacy).interval == 18 && !Config::parse(legacy).extended_resources, "Version 1 migration");
    auto phase2 = doc;
    phase2["schema_version"] = 2;
    phase2["entity_analysis"]["enabled"] = true;
    check(!Config::parse(phase2).entity_observation, "Version 2 retains opt-out");
    auto entity_config = doc;
    entity_config["entity_analysis"]["enabled"] = true;
    check(Config::parse(entity_config).entity_observation, "Entity observation opt-in");
    entity_config["entity_analysis"]["max_entities"] = 8193;
    rejects([&] { Config::parse(entity_config); });
    check(!verified_binary("unknown", true), "Unknown BDS identity rejected");
    check(verified_binary("1dd638ca380b1f30156a814e7bf568932f04f977b504601817961f782609dc4e", true),
          "Pinned Windows identity");
    check(verified_binary("ae606d06f9803b4e56b6af7ae15fdc149736fb27096221a0ec082881e897b067", false),
          "Pinned Linux identity");
    check(!verified_binary("ae606d06f9803b4e56b6af7ae15fdc149736fb27096221a0ec082881e897b067", true),
          "A verified Linux digest does not identify a Windows target");
    const HookClaim owned[] = {{"test-target", "first"}};
    check(check_activation("second", true, true, true, "test-target", owned) == ActivationBlock::Conflict,
          "Reject declared target conflict");
    check(check_activation("first", true, true, true, "test-target", owned) == ActivationBlock::None,
          "Allow existing target owner in fixture");
    check(check_activation("first", true, false, true, "test-target", owned) == ActivationBlock::UnverifiedBinary,
          "Unverified identity closes activation gate");
    check(check_activation("first", true, true, false, "test-target", owned) == ActivationBlock::MissingDependency,
          "Reject missing capabilities");
    check(check_activation("first", true, true, true, {}, owned) == ActivationBlock::UnverifiedTarget,
          "Reject unknown target before activation");
    EntityValidation validation;
    std::vector<std::size_t> first_order{3, 1}, changed_order{1, 3}, changed_membership{2, 3};
    check(validation.compare(first_order, first_order), "Ordered match");
    check(!validation.compare(first_order, changed_order) && validation.reordered == 1, "Detect order change");
    check(!validation.compare(first_order, changed_membership) && validation.missing == 1 &&
          validation.unexpected == 1 && validation.faulted, "Detect membership change and fault");
    check(module_status(true, true, validation)["active_engine_modules"] == 0, "No engine activation");
    std::vector<EntityPoint> fixture = {{0, 0, -16, 0}, {1, 0, 0, 0}, {2, 1, 0, 0}, {3, 0, 16, 0}};
    check(research_radius_query(fixture, {0, 0, 0, 0}, 16, true).positions ==
          std::vector<std::size_t>{0, 1, 3}, "Cell boundaries, dimension and stable order");
    fixture[1] = {1, 1, -32, 0};
    fixture.erase(fixture.begin());
    fixture.push_back({4, 0, 0, 0});
    check(research_radius_query(fixture, {0, 0, 0, 0}, 16, true).positions ==
          std::vector<std::size_t>{2, 3}, "Move, transfer, removal and spawn in a new snapshot");
    std::mt19937 generator(12);
    std::uniform_int_distribution<int> position(-256, 256);
    for (std::uint64_t i = 0; i < 1000; ++i)
        fixture.push_back({i + 10, static_cast<int>(i % 3), double(position(generator)), double(position(generator))});
    for (int trial = 0; trial < 150; ++trial) {
        const EntityPoint centre{0, trial % 3, double(position(generator)), double(position(generator))};
        check(research_radius_query(fixture, centre, trial % 80, true).positions ==
              research_radius_query(fixture, centre, trial % 80, false).positions, "Random ordered grid equivalence");
    }
    fixture.resize(8193);
    check(research_radius_query(fixture, {0, 0, 0, 0}, 20, true).candidates == 0, "Grid input limit");
    check(!valid_command({"optimize", "info", "ai", "extra"}) && valid_command({"optimize", "info", "ai"}),
          "Optimization command argument bounds");
    auto advanced = doc;
    advanced["analysis"]["incidents"] = true;
    check(Config::parse(advanced).incidents, "Incident configuration");
    advanced["analysis"]["consecutive_slow"] = 0;
    rejects([&] { Config::parse(advanced); });
    Sample first, second, missing;
    first.mspt = 50;
    first.uptime_s = 1;
    second.mspt = 100;
    second.uptime_s = 5;
    missing.uptime_s = 6;
    const auto window = sampled_windows({first, second, missing})[0];
    check(window["count"] == 2 && window["mean"] == 75 && window["p50"] == 75 &&
          window["population_stddev"] == 25 && window["p999"].is_null(), "Sampled window statistics");
    check(window["histogram"][7] == 1 && window["counts_over_threshold"][2] == 1, "Sampled histogram thresholds");
    DiagnosticBudget budget;
    Sample pressure;
    pressure.mspt = 50;
    pressure.tps = 20;
    for (int i = 0; i < 15; ++i) {
        pressure.uptime_s = i;
        budget.observe(pressure, 2);
    }
    check(!budget.throttled(), "Brief load keeps diagnostics active");
    pressure.uptime_s = 15;
    budget.observe(pressure, 2);
    check(budget.throttled(), "Sustained load defers optional diagnostics");
    pressure.mspt = 35;
    for (int i = 16; i < 45; ++i) {
        pressure.uptime_s = i;
        budget.observe(pressure, 2);
    }
    check(budget.throttled(), "Recovery requires sustained headroom");
    pressure.uptime_s = 45;
    budget.observe(pressure, 2);
    check(!budget.throttled(), "Recovery resumes diagnostics");
    const std::string properties = "# keep this\r\nmax-threads = 2\r\nunknown-option=keep\r\ntick-distance=8\n";
    const auto parsed = performance_properties(properties);
    const auto plan = tuning_plan(parsed, {{"startup_affinity_logical", 12}}, "extreme");
    check(plan.at("recommendations").size() == 2, "Extreme recommendation evidence");
    check(reviewed_properties(properties, plan) ==
          "# keep this\r\nmax-threads = 0\r\nunknown-option=keep\r\ntick-distance=4\n", "Offline property preservation");
    rejects([&] { reviewed_properties("max-threads=4\ntick-distance=8\n", plan); });
    rejects([&] { performance_properties("max-threads=2\nmax-threads=4\n"); });
    check(performance_advice({}, 10, 20, 1000, {})["state"] == "stale_or_unavailable", "Missing advice evidence");

    std::vector<Sample> rising;
    for (int i = 0; i <= 120; ++i) {
        Sample observation;
        observation.uptime_s = i;
        observation.mspt = i < 60 ? 20 : 25;
        observation.tps = 20;
        rising.push_back(observation);
    }
    const auto signal = performance_advice(rising, 120, 20, 1000, {});
    check(signal.at("findings").at(0).at("observation") == "sampled_mspt_increase",
          "Advisor flags an observed increase across populated windows");
    rising.back().players = 1;
    check(performance_advice(rising, 120, 20, 1000, {}).at("findings").empty(),
          "Player count change excludes the short trend comparison");

    IncidentDetector detector(90, 40, 2, 10);
    check(!detector.observe(first), "One slow sample");
    check(detector.observe(second) && detector.last()->id == 1, "Spike recorded");
    missing.uptime_s = 8;
    check(!detector.observe(missing), "Missing sample resets streak");
    second.uptime_s = 14;
    check(!detector.observe(second), "Incident cooldown");
    second.uptime_s = 15;
    check(detector.observe(second) && detector.records().size() == 2, "Incident after cooldown");
    doc["future_setting"] = "preserved";
    doc["compatibility"]["experimental_hooks"] = true;
    doc["telemetry"]["sample_interval_ticks"] = 1;
    std::ofstream(config_file) << doc;
    check(Config::load(config_file).interval == 1, "Valid config");
    check(nlohmann::json::parse(std::ifstream(config_file)) == doc, "Config was rewritten");
    doc["telemetry"]["sample_interval_ticks"] = 4294967297ULL;
    rejects([&] { Config::parse(doc); });
    doc["telemetry"]["sample_interval_ticks"] = true;
    rejects([&] { Config::parse(doc); });
    std::filesystem::resize_file(config_file, 1024 * 1024 + 1);
    rejects([&] { Config::load(config_file); });
    std::ofstream(config_file) << "{";
    rejects([&] { Config::load(config_file); });

    check(runtime_support("0.11.17", "26.70", "0.11", true) == Support::Supported, "Windows baseline");
    check(runtime_support("0.11.17", "1.26.70", "0.11", false) == Support::Partial, "Linux candidate");
    check(runtime_support("0.11.17", "26.700", "0.11", true) == Support::Unsupported, "Exact comparison");
    check(runtime_support("", "26.65", "0.11", true) == Support::Unknown, "Missing version");
    check(std::size(modules) == 6, "Module count");
    for (const auto &module : modules)
        check(!module.active && module.support == Support::Unsupported, "Modules must remain unavailable");

    check(!reading(std::numeric_limits<double>::quiet_NaN()) && !reading(INFINITY) && !reading(-1), "Missing data");
    check(reading(0) == 0 && summarize({}).count == 0, "Zero and empty values");
    const auto stats = summarize({1., {}, 4., 7., INFINITY});
    check(stats.count == 3 && stats.mean == 4 && stats.min == 1 && stats.max == 7 && stats.median == 4, "Statistics");
    check(stats.p95 && std::abs(*stats.p95 - 6.7) < 1e-8, "Interpolated percentile");
    History history(2);
    Sample sample;
    sample.mspt = 1;
    sample.private_bytes = 512000000.0;
    history.push(sample);
    sample.mspt = 2;
    history.push(sample);
    sample.mspt = 3;
    history.push(sample);
    check(history.size() == 2 && history.dropped() == 1 && history.last()->mspt == 3 &&
          history.copy().front().mspt == 2, "History ring order");

    Benchmark bench;
    check(!bench.append(sample) && !bench.stop() && bench.start(2) && !bench.start(2), "Session start");
    check(bench.append(sample) && bench.stop()->size() == 1 && !bench.active(), "Session stop");
    ReportWorker worker;
    check(worker.submit({temp / "sample", {{"schema_version", 1}}, history.copy(), history.dropped(),
                         history.storage_bytes(), true}), "Queue report");
    check(!worker.submit({}) && worker.drain() == "sample" && !worker.busy(), "Drain report worker");
    std::ifstream exported(temp / "sample/report.json", std::ios::binary);
    const std::string bytes(std::istreambuf_iterator<char>{exported}, {});
    const auto result = nlohmann::json::parse(bytes);
    check(bytes == result.dump(2) + "\n", "Report keeps exact JSON encoding");
    rejects([&] { write_report({temp / "invalid", {{"text", std::string(1, char(0xff))}}, {}}); });
    check(!std::filesystem::exists(temp / "invalid/report.json") &&
          !std::filesystem::exists(temp / "invalid/report.json.tmp"), "Failed serialization stays unpublished");
    check(result["samples"].size() == 2 && result["samples"][0]["tps"].is_null() &&
          result["individual_ticks"].is_null() && result["dropped_samples"] == 1, "Report schema");
    check(std::filesystem::exists(temp / "sample/samples.csv") &&
          std::filesystem::exists(temp / "sample/summary.md") &&
          std::filesystem::exists(temp / "sample/index.html"), "Report formats");

    // Verify empty-sample and nested-metadata streamed JSON encoding parity + non-monotonic windows
    {
        write_report({temp / "empty", {{"schema_version", 1}, {"nested", {{"a", 1}, {"b", {2, 3}}}}}, {}, 0, 0, true});
        std::ifstream ef(temp / "empty/report.json", std::ios::binary);
        const std::string ebytes(std::istreambuf_iterator<char>{ef}, {});
        const auto eres = nlohmann::json::parse(ebytes);
        check(ebytes == eres.dump(2) + "\n", "Empty report keeps exact JSON encoding");
        check(eres["samples"].is_array() && eres["samples"].empty(), "Empty report samples array");
        const std::string html_from_json = telemetry_html(eres);
        const std::string html_direct = telemetry_html(eres, {});
        check(html_from_json == html_direct, "Direct HTML overload matches JSON HTML overload");
    }
    {
        Sample s1, s2;
        s1.uptime_s = 10; s1.mspt = 12.5; s1.tps = 20.0;
        s2.uptime_s = 5;  s2.mspt = 25.0; s2.tps = 19.5;
        const auto nm = sampled_windows({s1, s2})[0];
        check(nm["count"] == 2 && nm["mean"] == 18.75, "Non-monotonic sampled window fallback");
    }

    // Verify RateLimit bounded entry cap prevents unbounded memory growth
    {
        RateLimit bounded;
        Clock::time_point t0;
        for (int i = 0; i < 128; ++i)
            check(bounded.allow("code-" + std::to_string(i), t0) == 0, "RateLimit accepts up to cap");
        check(!bounded.allow("overflow-code", t0), "RateLimit rejects above active cap");
        check(bounded.allow("overflow-code", t0 + std::chrono::seconds(31)) == 0,
              "RateLimit evicts expired entries");
    }

    // Verify Config::load works with a relative filename (empty parent_path)
    {
        const auto old_cwd = std::filesystem::current_path();
        std::filesystem::current_path(temp);
        struct RestoreCwd {
            std::filesystem::path p;
            ~RestoreCwd() { std::error_code ec; std::filesystem::current_path(p, ec); }
        } restore{old_cwd};
        const auto rel_cfg = Config::load("relative-config.json");
        check(rel_cfg.interval == 20, "Relative Config::load creates default file cleanly");
    }

    // Verify symlink rejection in read_bounded (best-effort if platform permits symlinks)
    {
        std::error_code ec;
        const auto target = temp / "sym-target.json";
        const auto link = temp / "sym-link.json";
        std::ofstream(target) << Config::defaults().dump(2);
        std::filesystem::create_symlink(target, link, ec);
        if (!ec) rejects([&] { (void)read_bounded(link, 1024 * 1024); });
    }

    RateLimit limiter;
    Clock::time_point now;
    check(limiter.allow("test", now) == 0 && !limiter.allow("test", now) &&
          limiter.allow("different", now) == 0 &&
          limiter.allow("test", now + std::chrono::seconds(30)) == 1, "Diagnostic grouping");
    check(valid_command({}) && valid_command({"benchmark", "start"}) && !valid_command({"benchmark"}) &&
          !valid_command({"debug", "maybe"}) && !valid_command({"status", "extra"}), "Command arguments");
    check(allowed(false, false) && !allowed(true, false) && allowed(true, true), "Operator permissions");
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
