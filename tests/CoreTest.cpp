#include "optimizer/Analysis.hpp"
#include "optimizer/Advisor.hpp"
#include "optimizer/CapabilityLayer.hpp"
#include "optimizer/NativeObserverExtension.hpp"
#include "optimizer/EntityAnalysis.hpp"
#include "optimizer/Topology.hpp"

#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>
#include <stdexcept>
#include <thread>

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
    phase2["general"]["profile"] = "performance";
    check(Config::parse(phase2).profile == "performance", "Profile accepted without a configuration schema bump");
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
    const auto exploratory = performance_properties("view-distance=22\ntick-distance=8\n");
    const auto performance = tuning_plan(exploratory, {}, "performance");
    check(performance.at("recommendations").size() == 1 &&
          performance.at("recommendations").at(0).at("property") == "view-distance",
          "Performance review preserves simulation distance");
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
    check(runtime_support("0.11.18", "1.26.71", "0.11", true) == Support::Experimental, "Stage 1 pairing");
    check(runtime_support("0.11.18", "1.26.70", "0.11", true) == Support::Unsupported, "Cross-pair rejection");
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
          std::filesystem::exists(temp / "sample/summary.md"), "Report formats");

    RateLimit limiter;
    Clock::time_point now;
    check(limiter.allow("test", now) == 0 && !limiter.allow("test", now) &&
          limiter.allow("different", now) == 0 &&
          limiter.allow("test", now + std::chrono::seconds(30)) == 1, "Diagnostic grouping");
    check(valid_command({}) && valid_command({"benchmark", "start"}) && !valid_command({"benchmark"}) &&
          !valid_command({"debug", "maybe"}) && !valid_command({"status", "extra"}), "Command arguments");
    check(allowed(false, false) && !allowed(true, false) && allowed(true, true), "Operator permissions");

    // CapabilityLayer & fail-closed ExtensionRegistry tests
    check(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 empty vector");
    check(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 abc vector");
    {
        RuntimeFingerprint raw_host;
        raw_host.executable_basename = "bedrock_server.exe";
        raw_host.executable_sha256 = "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0";
        const auto verified = verify_runtime_fingerprint(raw_host, "0.11.18", "1.26.71.1", "0.11", true);
        check(verified.pinned_match && !verified.matched_profile.empty(), "Pinned 0.11.18 Win64 fingerprint accepted");
        check(!verify_runtime_fingerprint(raw_host, "0.11.18", "26.70", "0.11", true).pinned_match,
              "Known executable digest does not authorize a different reported Bedrock version");
        check(!verify_runtime_fingerprint(raw_host, "0.11.18", "26.71", "0.12", true).pinned_match,
              "Known executable digest does not authorize a different API version");
        const auto mismatch_os = verify_runtime_fingerprint(raw_host, "0.11.18", "1.26.71.1", "0.11", false);
        check(!mismatch_os.pinned_match, "Win64 digest rejected on Linux");
        RuntimeFingerprint bad_host = raw_host;
        bad_host.executable_sha256 = "0000000000000000000000000000000000000000000000000000000000000000";
        const auto unverified = verify_runtime_fingerprint(bad_host, "0.11.18", "1.26.71.1", "0.11", true);
        check(!unverified.pinned_match, "Unknown digest rejected fail-closed");

        const auto caps = evaluate_capabilities(verified, 0);
        const auto cj = capability_layer_json(verified, caps, 0);
        check(cj["extension_abi_version"] == kExtensionAbiVersion && cj["pinned_match"] == true &&
              cj["capabilities"].size() == 10, "Capability layer JSON schema");
        bool hooks_unavailable = false, origin_unavailable = false;
        for (const auto &c : caps) {
            if (c.id == "engine_acceleration_hooks" && c.state == CapabilityState::Unavailable) hooks_unavailable = true;
            if (c.id == "terrain_origin_witness" && c.state == CapabilityState::Unavailable) origin_unavailable = true;
        }
        check(hooks_unavailable && origin_unavailable, "Unverified engine capabilities stay unavailable");

        static int init_calls = 0, shutdown_calls = 0;
        init_calls = 0;
        shutdown_calls = 0;
        EngineExtensionInterface ext{};
        ext.abi_version = kExtensionAbiVersion;
        ext.id = "test_research_ext";
        ext.version = "0.0.1";
        ext.required_endstone = "0.11.18";
        ext.required_bds_sha256 = "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0";
        ext.capabilities_mask = static_cast<std::uint64_t>(ExtensionCapabilityBit::StartupInstrumentation);
        ext.init = [](const RuntimeFingerprint &) { ++init_calls; return true; };
        ext.shutdown = []() { ++shutdown_calls; };
        ext.status_json = []() { return std::string("ok"); };

        ExtensionRegistry reg;
        check(reg.try_register(nullptr, verified, true) == ExtensionRejectReason::NullDescriptor, "Reject null descriptor");
        check(reg.try_register(&ext, verified, false) == ExtensionRejectReason::OptInRequired, "Require explicit opt-in");
        check(reg.try_register(&ext, unverified, true) == ExtensionRejectReason::UnverifiedHostBinary, "Reject unverified host");
        auto inconsistent_host = verified;
        inconsistent_host.api_version = "0.12";
        check(reg.try_register(&ext, inconsistent_host, true) == ExtensionRejectReason::UnverifiedHostBinary,
              "Reject stale fingerprint approval after an API mismatch");
        ext.abi_version = kExtensionAbiVersion + 1;
        check(reg.try_register(&ext, verified, true) == ExtensionRejectReason::AbiMismatch, "Reject ABI mismatch");
        ext.abi_version = kExtensionAbiVersion;
        ext.required_endstone = "0.11.17";
        check(reg.try_register(&ext, verified, true) == ExtensionRejectReason::EndstoneVersionMismatch, "Reject Endstone mismatch");
        ext.required_endstone = "0.11.18";
        ext.required_bds_sha256 = "1111111111111111111111111111111111111111111111111111111111111111";
        check(reg.try_register(&ext, verified, true) == ExtensionRejectReason::BdsDigestMismatch, "Reject BDS digest mismatch");
        ext.required_bds_sha256 = "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0";
        check(reg.try_register(&ext, verified, true) == ExtensionRejectReason::None && reg.has_active(), "Register matching extension");
        check(reg.try_register(&ext, verified, true) == ExtensionRejectReason::AlreadyRegistered, "Reject duplicate registration");
        check(init_calls == 1 && reg.status()["active"] == true, "Init invoked once");
        reg.shutdown_all();
        reg.shutdown_all();
        check(shutdown_calls == 1 && !reg.has_active(), "Idempotent shutdown");

        // Runtime module digest verification tests
        RuntimeFingerprint rt_host = verified;
        rt_host.runtime_module_basename = "endstone_runtime.dll";
        rt_host.runtime_module_sha256 = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        ext.required_runtime_sha256 = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
        check(reg.try_register(&ext, verified, true) == ExtensionRejectReason::RuntimeModuleMismatch,
              "Reject missing runtime module digest when required");
        check(reg.try_register(&ext, rt_host, true) == ExtensionRejectReason::RuntimeModuleMismatch,
              "Reject mismatched runtime module digest");
        ext.required_runtime_sha256 = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        check(reg.try_register(&ext, rt_host, true) == ExtensionRejectReason::None && reg.has_active(),
              "Accept matching host and runtime module digest");
        reg.shutdown_all();

        // Init failure rollback test
        EngineExtensionInterface failing = ext;
        failing.init = [](const RuntimeFingerprint &) { return false; };
        check(reg.try_register(&failing, rt_host, true) == ExtensionRejectReason::InitFailed && !reg.has_active(),
              "Init failure leaves registry inactive");
        check(reg.status()["last_reject_reason"] == "init_failed", "Last reject reason records init_failed");

        // Thread-safe concurrent status reads during register/shutdown
        {
            std::atomic<bool> stop{false};
            std::vector<std::thread> readers;
            for (int i = 0; i < 4; ++i) {
                readers.emplace_back([&] {
                    while (!stop.load(std::memory_order_relaxed)) {
                        const auto st = reg.status();
                        (void)st["active"];
                        (void)reg.active_capabilities();
                    }
                });
            }
            for (int iter = 0; iter < 50; ++iter) {
                (void)reg.try_register(&ext, rt_host, true);
                reg.shutdown_all();
            }
            stop.store(true, std::memory_order_relaxed);
            for (auto &t : readers) t.join();
            check(!reg.has_active(), "Concurrent register/shutdown/status leaves registry clean");
        }

        // First functional opt-in native boundary observer extension lifecycle test
        {
            native_observer_mark_enable();
            const auto *obs = native_observer_extension_descriptor(rt_host);
            check(obs != nullptr && obs->capabilities_mask == static_cast<std::uint64_t>(ExtensionCapabilityBit::StartupInstrumentation),
                  "Observer sets ONLY StartupInstrumentation (never EngineAcceleration)");
            check(reg.try_register(obs, rt_host, false) == ExtensionRejectReason::OptInRequired,
                  "Observer requires explicit opt-in");
            check(reg.try_register(obs, rt_host, true) == ExtensionRejectReason::None,
                  "Observer registers on verified pinned runtime");
            check(native_observer_should_refresh_chunks(), "Observer refreshes chunks on first observation");
            native_observer_record_sample({{"overworld", 49, 25}}, 12.5, true);
            check(!native_observer_should_refresh_chunks(), "Observer skips O(N) chunk enumeration between cadences");
            native_observer_record_sample({{"overworld", 52, 26}}, 3.2, false);
            const auto st = native_observer_status_json();
            check(st["active"] == true && st["tick_observations"] == 2 && st["chunk_count_refreshes"] == 1 &&
                  st["last_observer_overhead_us"] == 3.2 && st["engine_acceleration"] == false &&
                  st["dimensions"].size() == 1 && st["dimensions"][0]["loaded_chunks"] == 52,
                  "Observer records live boundary observations and never claims acceleration");
            check(current_thread_cpu_counter() > 0, "Native thread CPU counter returns non-zero");
            reg.shutdown_all();
            check(native_observer_status_json()["active"] == false, "Observer shuts down cleanly");
        }

        // Async fingerprint caching returns identical values
        {
            auto f1 = std::async(std::launch::async, [] { return host_executable_fingerprint(); });
            auto f2 = std::async(std::launch::async, [] { return host_executable_fingerprint(); });
            const auto r1 = f1.get();
            const auto r2 = f2.get();
            check(r1.executable_sha256 == r2.executable_sha256 && r1.executable_sha256.has_value(),
                  "Cached async host executable fingerprint matches across threads");
        }
    }
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
