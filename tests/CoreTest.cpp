#include "optimizer/Analysis.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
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
    check(doc["schema_version"] == 2 && !config.extended_resources && !config.incidents, "Version 2 defaults");
    auto legacy = doc;
    legacy["schema_version"] = 1;
    legacy["telemetry"]["sample_interval_ticks"] = 18;
    legacy["analysis"]["extended_resources"] = true;
    check(Config::parse(legacy).interval == 18 && !Config::parse(legacy).extended_resources, "Version 1 migration");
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
    std::ofstream(config_file) << "{";
    rejects([&] { Config::load(config_file); });

    check(runtime_support("0.11.16", "26.65", "0.11", true) == Support::Supported, "Windows baseline");
    check(runtime_support("0.11.16", "1.26.65", "0.11", false) == Support::Partial, "Linux candidate");
    check(runtime_support("0.11.16", "26.650", "0.11", true) == Support::Unsupported, "Exact comparison");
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
                         history.storage_bytes()}), "Queue report");
    check(!worker.submit({}) && worker.drain() == "sample" && !worker.busy(), "Drain report worker");
    const auto result = nlohmann::json::parse(std::ifstream(temp / "sample/report.json"));
    check(result["samples"].size() == 2 && result["samples"][0]["tps"].is_null() &&
          result["individual_ticks"].is_null() && result["dropped_samples"] == 1, "Report schema");
    check(std::filesystem::exists(temp / "sample/samples.csv") &&
          std::filesystem::exists(temp / "sample/summary.md"), "Report formats");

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
