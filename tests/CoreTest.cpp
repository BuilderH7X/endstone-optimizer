#include "optimizer/AddonEngine.hpp"
#include "optimizer/Analysis.hpp"
#include "optimizer/Advisor.hpp"
#include "optimizer/AutotuningEngine.hpp"
#include "optimizer/ManagerIpc.hpp"
#include "optimizer/NativeDiagnostics.hpp"
#include "optimizer/NativeObserverExtension.hpp"
#include "optimizer/WorkerPool.hpp"
#include "optimizer/WorldPreparation.hpp"
#include "optimizer/WorkloadGovernor.hpp"
#include "optimizer/CapabilityLayer.hpp"
#include "optimizer/ChunkPlan.hpp"
#include "optimizer/EntityAnalysis.hpp"
#include "optimizer/Topology.hpp"

#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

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
    check(runtime_support("0.11.18", "26.71", "0.11", true) == Support::Supported, "Windows 0.11.18 baseline");
    check(runtime_support("0.11.18", "1.26.71.1", "0.11", false) == Support::Partial, "Linux 0.11.18 candidate");
    check(runtime_support("0.11.18", "26.72", "0.11", true) == Support::Unsupported, "Unverified 0.11.18 BDS rejected");
    {
        RuntimeFingerprint fp_0118;
        fp_0118.executable_sha256 = "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0";
        const auto verified = verify_runtime_fingerprint(fp_0118, "0.11.18", "26.71", "0.11", true);
        check(verified.pinned_match, "Pinned Win64 0.11.18 / BDS 26.71 fingerprint matches");
    }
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

    // Stage 1: Pure C++20 FIPS 180-4 SHA-256 vectors and file hashing
    check(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
          "SHA-256 empty string vector");
    check(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 abc vector");
    {
        const auto digest_file = temp / "sha-sample.bin";
        std::ofstream(digest_file, std::ios::binary) << "abc";
        check(sha256_file_hex(digest_file) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
              "SHA-256 file helper matches vector");
        check(!sha256_file_hex(temp / "does-not-exist.bin"), "SHA-256 missing file returns nullopt");
    }

    // Stage 1: CapabilityLayer fingerprint verification & honest capability matrix
    {
        RuntimeFingerprint raw;
        raw.executable_basename = "bedrock_server.exe";
        raw.executable_sha256 = "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0";
        raw.runtime_module_basename = "endstone_runtime.dll";
        raw.runtime_module_sha256 = "1111111111111111111111111111111111111111111111111111111111111111";

        const auto pinned_win18 = verify_runtime_fingerprint(raw, "0.11.18", "1.26.71.1", "0.11", true);
        check(pinned_win18.pinned_match, "0.11.18 Win64 pinned BDS SHA-256 matches");
        check(!verify_runtime_fingerprint(raw, "0.11.18", "1.26.71.1", "0.11", false).pinned_match,
              "Win64 digest rejected on Linux");
        check(!verify_runtime_fingerprint(raw, "0.11.17", "1.26.70.3", "0.11", true).pinned_match,
              "0.11.18 digest rejected for 0.11.17");

        RuntimeFingerprint raw17 = raw;
        raw17.executable_sha256 = "d3a63550e2a8c414941cfed0db71460ecf02b5abb62ce63d65eb9a44b6f684dd";
        check(verify_runtime_fingerprint(raw17, "0.11.17", "1.26.70.3", "0.11", true).pinned_match,
              "0.11.17 Win64 pinned BDS SHA-256 matches");

        RuntimeFingerprint raw17_linux = raw;
        raw17_linux.executable_sha256 = "99974bcda94f033a3b715e159a2b6b55da684a9fbe2eb9dfec1d4506f5ed46d7";
        check(verify_runtime_fingerprint(raw17_linux, "0.11.17", "1.26.70.3", "0.11", false).pinned_match,
              "0.11.17 Linux pinned BDS SHA-256 matches");

        RuntimeFingerprint raw18_linux = raw;
        raw18_linux.executable_sha256 = "e8acca93e468e523677c2958c9c93c1aab8e26e85c38a7cced9aa1c85514c765";
        check(verify_runtime_fingerprint(raw18_linux, "0.11.18", "1.26.71.1", "0.11", false).pinned_match,
              "0.11.18 Linux pinned BDS SHA-256 matches");

        const auto unverified = verify_runtime_fingerprint({}, "0.11.18", "1.26.71.1", "0.11", true);
        check(!unverified.pinned_match, "Empty fingerprint fails closed");

        const auto caps = evaluate_capabilities(pinned_win18, 0);
        const auto cap_json = capability_layer_json(pinned_win18, caps, 0);
        check(cap_json["extension_abi_version"] == kExtensionAbiVersion && cap_json["capabilities"].is_array(),
              "Capability layer JSON schema");
        bool saw_engine_unavailable = false;
        bool saw_planner_supported = false;
        for (const auto &c : caps) {
            if (c.id == "engine_acceleration_hooks") {
                saw_engine_unavailable = (c.state == CapabilityState::Unavailable && !c.enabled && !c.supported && !c.tested);
            }
            if (c.id == "offline_chunk_planner") {
                saw_planner_supported = (c.state == CapabilityState::Supported && c.enabled && c.supported && c.tested);
            }
        }
        check(saw_engine_unavailable && saw_planner_supported, "Honest capability matrix states");

        // ExtensionRegistry fail-closed tests
        static bool init_should_succeed = true;
        static int init_calls = 0;
        static int shutdown_calls = 0;
        init_should_succeed = true;
        init_calls = 0;
        shutdown_calls = 0;

        EngineExtensionInterface ext;
        ext.id = "test-ext";
        ext.version = "0.0.1";
        ext.required_endstone = "0.11.18";
        ext.required_bds_sha256 = "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0";
        ext.required_runtime_sha256 = "1111111111111111111111111111111111111111111111111111111111111111";
        ext.capabilities_mask = static_cast<std::uint64_t>(ExtensionCapabilityBit::StartupInstrumentation);
        ext.init = [](const RuntimeFingerprint &) { ++init_calls; return init_should_succeed; };
        ext.shutdown = [] { ++shutdown_calls; };
        ext.status_json = [] { return std::string("{\"ok\":true}"); };

        ExtensionRegistry registry;
        check(registry.try_register(nullptr, pinned_win18, true) == ExtensionRejectReason::NullDescriptor,
              "Reject null extension");
        EngineExtensionInterface bad_abi = ext;
        bad_abi.abi_version = kExtensionAbiVersion + 1;
        check(registry.try_register(&bad_abi, pinned_win18, true) == ExtensionRejectReason::AbiMismatch,
              "Reject ABI mismatch");
        check(registry.try_register(&ext, pinned_win18, false) == ExtensionRejectReason::OptInRequired,
              "Reject missing opt-in");
        check(registry.try_register(&ext, unverified, true) == ExtensionRejectReason::UnverifiedHostBinary,
              "Reject unverified host");
        EngineExtensionInterface bad_endstone = ext;
        bad_endstone.required_endstone = "0.11.17";
        check(registry.try_register(&bad_endstone, pinned_win18, true) == ExtensionRejectReason::EndstoneVersionMismatch,
              "Reject Endstone version mismatch");
        EngineExtensionInterface bad_digest = ext;
        bad_digest.required_bds_sha256 = "0000000000000000000000000000000000000000000000000000000000000000";
        check(registry.try_register(&bad_digest, pinned_win18, true) == ExtensionRejectReason::BdsDigestMismatch,
              "Reject BDS digest mismatch");
        EngineExtensionInterface bad_rt = ext;
        bad_rt.required_runtime_sha256 = "2222222222222222222222222222222222222222222222222222222222222222";
        check(registry.try_register(&bad_rt, pinned_win18, true) == ExtensionRejectReason::RuntimeModuleMismatch,
              "Reject runtime module digest mismatch");
        init_should_succeed = false;
        check(registry.try_register(&ext, pinned_win18, true) == ExtensionRejectReason::InitFailed,
              "Reject failed init");
        check(!registry.has_active() && registry.active_capabilities() == 0, "Failed init stays inactive");
        init_should_succeed = true;
        check(registry.try_register(&ext, pinned_win18, true) == ExtensionRejectReason::None,
              "Accept valid opted-in extension on pinned host");
        check(registry.has_active() && registry.active_capabilities() == ext.capabilities_mask,
              "Active extension exposes declared mask");
        check(registry.try_register(&ext, pinned_win18, true) == ExtensionRejectReason::AlreadyRegistered,
              "Reject duplicate extension registration");
        check(registry.status()["active"] == true && registry.status()["extension_id"] == "test-ext",
              "Extension status JSON reports active extension");
        registry.shutdown_all();
        check(!registry.has_active() && shutdown_calls == 1 && init_calls == 2,
              "Extension shutdown cleans up once");
    }

    // Stage 1: Deterministic offline ChunkPlan tests
    {
        const auto exact_circle = chunk_plan(-1, 0, "exact", 5, "circle");
        check(exact_circle["center_chunk"][0] == -1 && exact_circle["center_chunk"][1] == 0,
              "Negative block floor division maps -1 to chunk -1");
        check(exact_circle["requested_count"] == 5 && exact_circle["coordinates"].size() == 5,
              "Exact count returns exactly 5 chunks");
        check(exact_circle["coordinates"][0][0] == -1 && exact_circle["coordinates"][0][1] == 0,
              "Exact plan begins at center chunk");

        const auto radius_square = chunk_plan(16, 32, "radius", 1, "square");
        check(radius_square["center_chunk"][0] == 1 && radius_square["center_chunk"][1] == 2,
              "Positive block divides cleanly");
        check(radius_square["requested_count"] == 9, "Radius 1 square yields 9 chunks");

        rejects([&] { (void)chunk_plan(0, 0, "exact", 0, "circle"); });
        rejects([&] { (void)chunk_plan(0, 0, "radius", 65, "square"); });
        rejects([&] { (void)chunk_plan(0, 0, "invalid", 1, "circle"); });
        rejects([&] { (void)chunk_plan(0, 0, "exact", 1, "triangle"); });
        rejects([&] { (void)chunk_plan(16000000, 0, "radius", 1, "square"); });
    }

    // Stage 2: Add-on engine config & command validation
    {
        auto ae_doc = Config::defaults();
        ae_doc["addon_engine"]["profiling_mode"] = "adaptive";
        ae_doc["addon_engine"]["adaptive_backoff"] = true;
        ae_doc["addon_engine"]["overrides"]["noisy-pack"] = {{"exclude_from_profiling", true}, {"policy_mode", "monitoring_only"}};
        const auto parsed_ae = Config::parse(ae_doc);
        check(parsed_ae.addon_engine.profiling_mode == "adaptive" && parsed_ae.addon_engine.adaptive_backoff &&
              parsed_ae.addon_engine.overrides.contains("noisy-pack"), "Stage 2 addon_engine config parsing");

        auto bad_mode = ae_doc;
        bad_mode["addon_engine"]["profiling_mode"] = "turbo";
        rejects([&] { (void)Config::parse(bad_mode); });

        auto bad_interval = ae_doc;
        bad_interval["addon_engine"]["sample_interval_ticks"] = 5;
        rejects([&] { (void)Config::parse(bad_interval); });

        check(valid_command({"addons", "list"}) && valid_command({"addons", "audit"}) &&
              valid_command({"addons", "hotspots"}) && valid_command({"addons", "policies"}) &&
              valid_command({"addons", "history"}) && valid_command({"addons", "export"}) &&
              valid_command({"addons", "profile", "detailed"}) && valid_command({"addons", "profile", "status"}) &&
              valid_command({"addons", "policy", "addon-metadata-cache"}) &&
              !valid_command({"addons", "profile", "invalid"}) && !valid_command({"addons", "bogus"}),
              "Stage 2 /eo addons command validation");
    }

    // Stage 2: MetadataCache hits, mtime invalidation, lifecycle invalidation, bounded eviction & rollback
    {
        const auto srv = temp / "addon-srv";
        const auto bp = srv / "behavior_packs";
        const auto world = srv / "worlds" / "testworld";
        std::filesystem::create_directories(bp / "pack_a");
        std::filesystem::create_directories(bp / "pack_b");
        std::filesystem::create_directories(bp / "pack_bad");
        std::filesystem::create_directories(world);
        std::ofstream(bp / "pack_a" / "manifest.json") << nlohmann::json{
            {"format_version", 2},
            {"header", {{"name", "Pack A"}, {"uuid", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"}, {"version", {1, 0, 0}}}},
            {"modules", {{{"type", "script"}, {"entry", "scripts/main.js"}}}},
            {"dependencies", {{{"module_name", "@minecraft/server"}, {"version", "2.10.0"}}}},
        }.dump();
        std::ofstream(bp / "pack_b" / "manifest.json") << nlohmann::json{
            {"format_version", 2},
            {"header", {{"name", "Pack B"}, {"uuid", "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb"}, {"version", {1, 0, 0}}}},
            {"dependencies", {{{"uuid", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"}, {"version", {1, 0, 0}}}}},
        }.dump();
        std::ofstream(bp / "pack_bad" / "manifest.json") << "{broken json";
        std::ofstream(world / "world_behavior_packs.json") << nlohmann::json::array({
            {{"pack_id", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"}, {"version", {1, 0, 0}}},
        }).dump();

        MetadataCache tiny_cache(2); // bounded cap forces eviction on 3rd distinct manifest
        const auto evict_scan = tiny_cache.scan_packs(srv, world);
        check(evict_scan.size() == 3, "MetadataCache scans 3 pack manifests");
        check(tiny_cache.metadata_stats().misses == 3 && tiny_cache.metadata_stats().evictions == 1 &&
              tiny_cache.metadata_stats().entry_count == 2,
              "MetadataCache enforces bounded capacity eviction");

        MetadataCache cache(8);
        const auto first_scan = cache.scan_packs(srv, world);
        check(first_scan.size() == 3 && cache.metadata_stats().misses == 3,
              "MetadataCache populates working set");

        const auto second_scan = cache.scan_packs(srv, world);
        check(cache.metadata_stats().hits == 3, "MetadataCache serves repeated scans from cache");

        // Modify manifest size/mtime and verify automatic invalidation
        const auto old_time = std::filesystem::last_write_time(bp / "pack_a" / "manifest.json");
        std::ofstream(bp / "pack_a" / "manifest.json") << nlohmann::json{
            {"format_version", 2},
            {"header", {{"name", "Pack A Renamed"}, {"uuid", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"}, {"version", {1, 0, 0}}}},
            {"modules", {{{"type", "script"}, {"entry", "scripts/main.js"}}}},
            {"dependencies", {{{"module_name", "@minecraft/server"}, {"version", "2.11.0"}}}},
        }.dump();
        std::filesystem::last_write_time(bp / "pack_a" / "manifest.json", old_time + std::chrono::seconds(5));
        const auto third_scan = cache.scan_packs(srv, world);
        bool saw_renamed = false;
        bool saw_active_a = false;
        for (const auto &pr : third_scan) {
            if (pr.folder == "pack_a") {
                saw_renamed = (pr.name == "Pack A Renamed");
                saw_active_a = pr.active.value_or(false);
            }
        }
        check(saw_renamed && saw_active_a, "MetadataCache auto-invalidates on manifest edit and preserves active flag");

        // Plugin + pack dependency audit & cached parity
        PluginSnapshot p1;
        p1.name = "Alpha"; p1.version = "1.0.0"; p1.api_version = "0.11"; p1.enabled = true;
        p1.depend = {"Beta"};
        PluginSnapshot p2;
        p2.name = "Beta"; p2.version = "1.0.0"; p2.api_version = "0.10"; p2.enabled = false; p2.loaded = true;
        p2.depend = {"Alpha"};
        const auto uncached_audit = audit_addon_inventory({p1, p2}, third_scan, "0.11", "2.11.0");
        const auto cached_audit_1 = cache.audit_cached({p1, p2}, third_scan, "0.11", "2.11.0");
        const auto cached_audit_2 = cache.audit_cached({p1, p2}, third_scan, "0.11", "2.11.0");
        check(uncached_audit == cached_audit_1 && cached_audit_1 == cached_audit_2,
              "Cached dependency audit matches uncached audit verbatim");
        check(cache.dependency_stats().hits == 1, "Dependency cache hit recorded");
        check(uncached_audit["compatibility_assessment"] == "inconclusive",
              "Invalid manifest marks overall compatibility assessment inconclusive");
        cache.bump_generation();
        check(cache.dependency_stats().entry_count == 0, "Lifecycle bump invalidates dependency cache");

        // Rollback via disabling cache
        cache.set_enabled(false, false);
        check(cache.metadata_stats().entry_count == 0 && cache.dependency_stats().entry_count == 0,
              "Disabling caches clears stored entries immediately");
    }

    // Stage 2: AddonProfiler, HotspotDetector, WorkloadCorrelator, OptimizationPolicyEngine
    {
        AddonProfiler profiler(ProfilingMode::Detailed, 4, 100.0);
        AddonOverride ex;
        ex.exclude_from_profiling = true;
        profiler.set_exclusions({{"excluded-addon", ex}});
        check(!profiler.record("excluded-addon", "tick", 500.0), "Excluded add-on is skipped");

        for (int i = 1; i <= 10; ++i) {
            check(profiler.record("slow-addon", "event_boundary", static_cast<double>(i * 1000), true, i <= 3),
                  "Detailed mode records samples");
        }
        profiler.record("single-sample", "one_off", 50000.0, true, false);
        profiler.record_scheduler_pressure({{"task-heavy", 30, 25}});

        const auto snap = profiler.snapshot(10.0);
        check(snap.summaries.size() == 2, "Profiler tracked 2 non-excluded add-ons");
        const auto hs = detect_hotspots(snap, 5);
        bool saw_single = false, saw_slow_latency = false, saw_slow_err = false, saw_sched = false;
        for (const auto &h : hs) {
            if (h.addon_id == "single-sample") saw_single = true;
            if (h.finding_id == "latency:slow-addon:event_boundary") saw_slow_latency = true;
            if (h.finding_id == "errors:slow-addon:event_boundary") saw_slow_err = true;
            if (h.finding_id == "scheduler-pressure:task-heavy")
                saw_sched = (h.attribution_scope == AttributionScope::ObservedSchedulerPressure);
        }
        check(!saw_single && saw_slow_latency && saw_slow_err && saw_sched,
              "HotspotDetector ignores isolated sample and flags multi-sample latency, errors, and scheduler pressure");

        // Verify Off mode skips cleanly
        profiler.set_mode(ProfilingMode::Off);
        check(!profiler.record("off-addon", "tick", 100.0), "Off mode records nothing");

        // Verify adaptive backoff increases stride under pressure and recovers
        profiler.set_mode(ProfilingMode::Adaptive);
        profiler.set_adaptive_backoff(true);
        for (int i = 0; i < 3; ++i) profiler.observe_pressure(60.0, 50.0, 50.0);
        check(profiler.sampling_stride() == 2, "Adaptive profiler doubles stride under sustained pressure");
        for (int i = 0; i < 5; ++i) profiler.observe_pressure(10.0, 50.0, 10.0);
        check(profiler.sampling_stride() == 1, "Adaptive profiler restores stride after sustained headroom");

        // Session comparison regression detection
        ProfilerSnapshot before, after;
        before.session_id = 1; after.session_id = 2;
        before.summaries.push_back({"a", "cat", AttributionScope::DirectMeasured, 10, 10, 0, 1000, 100, 100, 120, 120, 120, 1000, 0, 1, true});
        after.summaries.push_back({"a", "cat", AttributionScope::DirectMeasured, 10, 10, 0, 2000, 200, 200, 240, 240, 240, 2000, 0, 1, true});
        const auto cmp = compare_profile_sessions(before, after);
        check(cmp["comparisons"][0]["regression"] == true, "Session comparison detects >=20% and >=50us regression");

        // Workload correlation (Pearson r, never proves causation)
        std::vector<CorrelationPoint> pts;
        for (int i = 1; i <= 6; ++i) {
            pts.push_back({static_cast<double>(i), static_cast<double>(i * 100),
                           static_cast<double>(i * 10), 20.0, static_cast<double>(i), std::nullopt, std::nullopt});
        }
        const auto corr = correlate_workloads(pts);
        check(corr["proves_causation"] == false &&
              std::abs(corr["pearson_r"]["mspt"].get<double>() - 1.0) < 1e-6 &&
              corr["pearson_r"]["tps"].is_null(),
              "WorkloadCorrelator computes Pearson r and returns null for zero-variance TPS");

        // OptimizationPolicyEngine defaults, rollback & inactive override reporting
        OptimizationPolicyEngine pol;
        AddonEngineConfig aec;
        aec.metadata_cache = false;
        aec.overrides["unloaded-plugin"] = {false, true, PolicyMode::MonitoringOnly};
        pol.apply_config(aec);
        const auto pol_json = pol.status_json({});
        bool rolled_back = false;
        for (const auto &p : pol_json["policies"]) {
            if (p["id"] == "addon-metadata-cache") rolled_back = (p["runtime_state"] == "disabled_rolled_back" && p["active"] == false);
        }
        check(rolled_back && pol_json["overrides"][0]["state"] == "inactive_override",
              "Policy engine confirms rollback state and tags unloaded overrides inactive");
    }

    // Stage 3: Entity classification, spatial bucketing, hotspots, correlation, assessment, governor & incidents
    {
        check(classify_entity("minecraft:player", true, false, false).category == EntityCategory::Player &&
              classify_entity("minecraft:player", true, false, false).source == ClassificationSource::EndstoneSdk,
              "Classify player via SDK");
        check(classify_entity("minecraft:item", false, true, false).category == EntityCategory::Item,
              "Classify item via SDK");
        check(classify_entity("minecraft:zombie", false, false, true).category == EntityCategory::Monster &&
              classify_entity("minecraft:cow", false, false, true).category == EntityCategory::Animal &&
              classify_entity("minecraft:villager_v2", false, false, true).category == EntityCategory::Villager &&
              classify_entity("minecraft:arrow", false, false, false).category == EntityCategory::Projectile &&
              classify_entity("minecraft:minecart", false, false, false).category == EntityCategory::Vehicle,
              "Classify known vanilla entity categories");
        const auto custom_cls = classify_entity("myaddon:custom_boss", false, false, true);
        check(custom_cls.category == EntityCategory::Custom &&
              custom_cls.source == ClassificationSource::CustomNamespace,
              "Preserve custom entity namespace");
        check(classify_entity("minecraft:unknown_future_mob", false, false, true).category == EntityCategory::MobOther,
              "Fallback unknown mob to MobOther");

        // Negative floor-division region bucketing (4 chunks = 64 blocks)
        check(region_coord(0.0, 4) == 0 && region_coord(63.9, 4) == 0 && region_coord(64.0, 4) == 1 &&
              region_coord(-0.1, 4) == -1 && region_coord(-64.0, 4) == -1 && region_coord(-64.1, 4) == -2,
              "Negative floor division for spatial region coords");

        // Config & command validation for entity_governor
        auto eg_doc = Config::defaults();
        eg_doc["entity_governor"]["mode"] = "adaptive";
        eg_doc["entity_governor"]["region_size_chunks"] = 8;
        const auto eg_cfg = Config::parse(eg_doc);
        check(eg_cfg.entity_governor.mode == "adaptive" && eg_cfg.entity_governor.region_size_chunks == 8,
              "Stage 3 entity_governor config parsing");
        eg_doc["entity_governor"]["mode"] = "auto_delete";
        rejects([&] { (void)Config::parse(eg_doc); });
        check(valid_command({"governor"}) && valid_command({"governor", "status"}) &&
              valid_command({"governor", "policies"}) && valid_command({"governor", "incidents"}) &&
              valid_command({"governor", "assess"}) && valid_command({"governor", "mode", "adaptive"}) &&
              valid_command({"entities", "history"}) && valid_command({"entities", "export"}) &&
              !valid_command({"governor", "mode", "purge"}),
              "Stage 3 /eo governor command validation");

        // Shared policy engine registration & rollback
        OptimizationPolicyEngine shared_pol;
        EntityGovernor gov;
        gov.register_policies(shared_pol);
        EntityGovernorConfig gc;
        gc.mode = GovernorMode::Adaptive;
        gc.entity_warning_threshold = 100;
        gc.region_density_threshold = 20;
        gc.region_size_chunks = 4;
        gc.max_tracked_regions = 16;
        gc.max_history = 12;
        gc.recovery_seconds = 10;
        gc.slow_mspt_threshold = 40.0;
        gov.apply_config(gc, &shared_pol);
        check(shared_pol.policy_mode("adaptive-entity-sampling") == PolicyMode::Enabled,
              "EntityGovernor registers into shared Stage 2 policy engine");

        // Deduplication, invalid skip, moving count, region tracking, multi-window hotspot & incident lifecycle
        std::vector<ActorSample> actors;
        for (int i = 0; i < 25; ++i) {
            actors.push_back({static_cast<std::uint64_t>(i + 1), "minecraft:cow", "overworld",
                              -10.0, -10.0, (i < 5 ? 1.0 : 0.0), false, false, true, true});
        }
        actors.push_back({1, "minecraft:cow", "overworld", -10.0, -10.0, 0.0, false, false, true, true}); // duplicate
        actors.push_back({999, "minecraft:cow", "overworld", 0.0, 0.0, 0.0, false, false, true, false});  // invalid

        Sample s;
        s.uptime_s = 1.0; s.mspt = 50.0; s.tps = 19.0; s.players = 1;
        const auto snap1 = gov.observe(actors, actors.size(), s, 0, 50.0, &shared_pol);
        check(snap1.observed_count == 25 && snap1.duplicates_skipped == 1 && snap1.invalid_skipped == 1 &&
              snap1.moving_count == 5 && snap1.peak_region_x == -1 && snap1.peak_region_z == -1 && snap1.complete,
              "EntitySnapshot deduplicates, skips invalid, tracks moving count & negative regions");

        // Feed 2 more high-pressure windows -> hotspot escalates (>=3 windows), stride doubles (3 checks), incident activates
        s.uptime_s = 5.0; s.mspt = 55.0;
        gov.observe(actors, actors.size(), s, 2, 50.0, &shared_pol);
        s.uptime_s = 10.0; s.mspt = 60.0;
        gov.observe(actors, actors.size(), s, 4, 50.0, &shared_pol);
        check(gov.sampling_stride() == 2, "Adaptive EntityGovernor doubles stride after 3 pressure checks");
        check(!gov.hotspots_json().empty() && gov.hotspots_json()[0]["state"] == "active",
              "Multi-window spatial hotspot detected");
        check(!gov.incidents_json().empty() && gov.incidents_json()[0]["state"] == "active",
              "Incident transitions from detected to active across windows");

        // Dismiss hotspot keeps underlying evidence
        const std::string hid = gov.hotspots_json()[0]["hotspot_id"].get<std::string>();
        check(gov.dismiss_hotspot(hid) && gov.hotspots_json()[0]["state"] == "dismissed",
              "Hotspot dismissal retains history entry");

        // Recovery hysteresis + cooldown restores stride to 1x and resolves incident
        std::vector<ActorSample> calm = {{100, "minecraft:pig", "nether", 10.0, 10.0, 0.0, false, false, true, true}};
        for (int i = 0; i < 6; ++i) {
            s.uptime_s = 25.0 + i * 5.0; s.mspt = 15.0; s.tps = 20.0;
            gov.observe(calm, calm.size(), s, 0, 20.0, &shared_pol);
        }
        check(gov.sampling_stride() == 1, "Adaptive EntityGovernor restores stride after cooldown and headroom");
        check(gov.incidents_json()[0]["state"] == "resolved", "Incident resolves cleanly after recovery windows");

        // Correlation & multi-factor assessment honesty
        const auto corr = gov.correlate();
        check(corr["proves_causation"] == false && corr["pearson_r"]["entities_vs_mspt"].is_number(),
              "Governor correlation computes Pearson r and never claims causation");
        const auto assess = gov.assess_workload();
        check(assess["proves_causation"] == false && assess.contains("classification") && assess.contains("confidence"),
              "Workload assessment returns classification, confidence, and proves_causation=false");

        // Disabled mode drops observations cleanly & rolls policy back
        gov.set_mode(GovernorMode::Disabled, &shared_pol);
        check(shared_pol.policy_mode("entity-workload-monitoring") == PolicyMode::Disabled,
              "Disabling governor updates shared policy engine");
        (void)gov.observe(calm, calm.size(), s, 0, 10.0, &shared_pol);
        check(gov.status_json()["dropped_observations"].get<std::uint64_t>() == 1,
              "Disabled governor skips ingestion and counts dropped observation");
    }

    // Stage 4: Hardware profile, property registry, autotuning profiles, atomic apply, race check & rollback
    {
        const auto hw = hardware_profile(temp);
        check(hw["schema_version"] == 1 && hw["storage"]["disk_benchmark_performed"] == false &&
              hw["storage"]["available"] == true && hw.contains("capacity_tier"),
              "Hardware profile includes read-only storage and privacy-safe capacity tier");

        const auto reg = tuning_property_registry();
        check(reg.size() >= 7 &&
              find_tuning_property("max-threads")->category == PropertyCategory::RestartRequired &&
              find_tuning_property("tick-distance")->gameplay_impact &&
              find_tuning_property("engine-internal-tick-threads")->category == PropertyCategory::Unsupported,
              "Tuning property registry classifies supported, gameplay-impacting, and unsupported settings");

        auto at_doc = Config::defaults();
        at_doc["autotuning"]["mode"] = "assisted";
        at_doc["autotuning"]["profile"] = "balanced";
        const auto at_cfg = Config::parse(at_doc);
        check(at_cfg.autotuning.mode == "assisted" && at_cfg.autotuning.profile == "balanced" &&
              !at_cfg.autotuning.allow_gameplay_changes, "Stage 4 autotuning config parsing");
        at_doc["autotuning"]["mode"] = "automatic";
        rejects([&] { (void)Config::parse(at_doc); });
        check(valid_command({"tune"}) && valid_command({"tune", "hardware"}) &&
              valid_command({"tune", "properties"}) && valid_command({"tune", "plan"}) &&
              valid_command({"tune", "preview"}) && valid_command({"tune", "apply"}) &&
              valid_command({"tune", "rollback"}) && valid_command({"tune", "history"}) &&
              valid_command({"tune", "profile", "balanced"}) && valid_command({"tune", "mode", "assisted"}) &&
              valid_command({"tune", "recommend"}),
              "Stage 4 /eo tune command validation");

        OptimizationPolicyEngine shared_pol;
        AutotuningEngine tuner;
        tuner.register_policies(shared_pol);
        std::string mode_msg;
        check(!tuner.set_mode(AutotuningMode::Automatic, mode_msg, &shared_pol),
              "Automatic mode honestly fails closed when no live-apply knobs exist");

        const auto props_file = temp / "server.properties";
        const auto backup_dir = temp / "tuning-backups";
        const std::string original = "# header comment\r\nmax-threads=2\r\ntick-distance=8\r\nview-distance=20\r\ncustom-key=keep-me\n";
        std::ofstream(props_file, std::ios::binary) << original;

        RuntimeFingerprint fp;
        fp.endstone_version = "0.11.17"; fp.bedrock_version = "1.26.70.3"; fp.api_version = "0.11";
        WorkloadContext wc;
        wc.sample_count = 10; wc.mean_mspt = 30.0; wc.mean_tps = 20.0; wc.addon_pressure_detected = true;

        // Balanced profile proposes max-threads=0 on a 12-logical-CPU host (no gameplay impact) and warns about add-on pressure
        nlohmann::json bench_hw = hw;
        bench_hw["cpu"]["startup_affinity_logical"] = 12;
        tuner.set_profile(TuningProfile::Balanced, &shared_pol);
        const auto balanced_plan = tuner.generate_plan(original, bench_hw, fp, wc);
        check(!balanced_plan.has_gameplay_changes && !balanced_plan.warnings.empty() &&
              balanced_plan.changes.size() == 1,
              "Balanced plan avoids gameplay changes and surfaces add-on warning");

        // Performance profile includes gameplay-affecting changes -> blocked without allow_gameplay_changes
        tuner.set_profile(TuningProfile::PerformanceOriented, &shared_pol);
        const auto perf_plan = tuner.generate_plan(original, bench_hw, fp, wc);
        check(perf_plan.has_gameplay_changes && perf_plan.requires_restart,
              "Performance profile flags gameplay impact and restart requirement");
        check(tuner.apply_plan(perf_plan, props_file, backup_dir, false, true).status == ApplyStatus::RejectedNotApproved,
              "Apply rejects unapproved plan");
        check(tuner.apply_plan(perf_plan, props_file, backup_dir, true, false).status == ApplyStatus::RejectedGameplayGate,
              "Apply blocks gameplay-affecting plan without explicit gameplay opt-in");

        // Apply approved balanced plan atomically with backup & verify comment/unknown-key preservation
        const auto apply_res = tuner.apply_plan(balanced_plan, props_file, backup_dir, true, false);
        check(apply_res.status == ApplyStatus::AppliedPendingRestart &&
              std::filesystem::exists(apply_res.backup_path),
              "Approved balanced plan applies atomically with backup and marks pending_restart");
        const auto after_text = read_bounded(props_file, 1024 * 1024);
        check(after_text.find("# header comment") != std::string::npos &&
              after_text.find("custom-key=keep-me") != std::string::npos &&
              after_text.find("max-threads=0") != std::string::npos,
              "Atomic apply preserves comments and unknown keys");

        // Verify pending restart detection
        const auto verified = tuner.verify_pending_after_restart(after_text);
        check(verified.size() == 1 && verified[0]["state"] == "verified_active",
              "Restart verifier transitions pending change to verified_active");

        // Rollback succeeds when unmodified, refuses to overwrite external edits
        const auto rb_res = tuner.rollback_last(props_file);
        check(rb_res.status == ApplyStatus::Reverted && read_bounded(props_file, 1024 * 1024) == original,
              "Rollback restores exact original server.properties bytes");

        // Concurrent modification detection before apply
        const auto stale_plan = tuner.generate_plan(original, hw, fp, wc);
        std::ofstream(props_file, std::ios::binary) << (original + "extra=1\n");
        check(tuner.apply_plan(stale_plan, props_file, backup_dir, true, true).status == ApplyStatus::RejectedConcurrentModification,
              "Apply rejects stale plan when file changed externally");
    }

    // Stage 5: Extended capabilities, NativeObserverExtension, NativeDiagnostics, WorkerPool & parallel parity
    {
        auto s5_doc = Config::defaults();
        s5_doc["native_diagnostics"]["enabled"] = true;
        s5_doc["workers"]["max_workers"] = 2;
        s5_doc["workers"]["max_queue"] = 32;
        const auto s5_cfg = Config::parse(s5_doc);
        check(s5_cfg.native_diagnostics.enabled && s5_cfg.workers.max_workers == 2 && s5_cfg.workers.max_queue == 32,
              "Stage 5 config parsing");
        s5_doc["workers"]["max_workers"] = 99;
        rejects([&] { (void)Config::parse(s5_doc); });
        check(valid_command({"diagnostics"}) && valid_command({"diagnostics", "capabilities"}) &&
              valid_command({"diagnostics", "process"}) && valid_command({"diagnostics", "native"}) &&
              valid_command({"diagnostics", "incidents"}) && valid_command({"workers"}) &&
              valid_command({"workers", "budget"}) && valid_command({"workers", "mode", "off"}) &&
              !valid_command({"workers", "mode", "turbo"}),
              "Stage 5 command validation");

        // Recommended worker count reserves cores for BDS/OS
        check(recommended_worker_count(nlohmann::json::object({{"startup_affinity_logical", 2}})) == 1 &&
              recommended_worker_count(nlohmann::json::object({{"startup_affinity_logical", 8}})) == 2 &&
              recommended_worker_count(nlohmann::json::object({{"startup_affinity_logical", 12}})) == 3 &&
              recommended_worker_count(nlohmann::json::object({{"startup_affinity_logical", 32}})) == 4,
              "Conservative hardware-aware worker budgeting");

        // NativeObserverExtension fail-closed & verified opt-in
        RuntimeFingerprint pinned;
        pinned.executable_basename = "bedrock_server.exe";
        pinned.executable_sha256 = "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0";
        pinned.endstone_version = "0.11.18";
        pinned.bedrock_version = "1.26.71.1";
        pinned.api_version = "0.11";
        pinned.windows_x64 = true;
        pinned = verify_runtime_fingerprint(pinned, "0.11.18", "1.26.71.1", "0.11", true);
        ExtensionRegistry reg;
        const auto *obs_desc = native_observer_extension_descriptor(pinned);
        check(reg.try_register(obs_desc, pinned, false) == ExtensionRejectReason::OptInRequired,
              "NativeObserver requires explicit opt-in");
        check(reg.try_register(obs_desc, pinned, true) == ExtensionRejectReason::None &&
              reg.has_active() &&
              reg.active_capabilities() == static_cast<std::uint64_t>(ExtensionCapabilityBit::StartupInstrumentation),
              "NativeObserver registers ONLY StartupInstrumentation (never EngineAcceleration)");
        native_observer_mark_enable();
        native_observer_record_sample({{"overworld", 10, 5}}, 12.5, true, 1.0);
        const auto obs_j = native_observer_status_json();
        check(obs_j["engine_acceleration"] == false && obs_j["tick_observations"] == 1,
              "NativeObserver records boundary sample honestly");
        reg.shutdown_all();
        check(!reg.has_active(), "NativeObserver shuts down cleanly");

        // NativeDiagnostics process collector & incident hysteresis
        NativeDiagnostics nd;
        OptimizationPolicyEngine pol;
        nd.register_policies(pol);
        NativeDiagnosticsConfig ndc;
        ndc.interval_seconds = 5;
        nd.apply_config(ndc, &pol);
        WorkerPoolStats fake_ws;
        fake_ws.max_queue_size = 10; fake_ws.queue_depth = 9; fake_ws.failed = 1;
        const auto p1 = nd.collect(1.0, &fake_ws);
        check(p1.thread_count.has_value() && p1.thread_source == "os_reported",
              "NativeDiagnostics collects OS-reported thread count");
        (void)nd.collect(10.0, &fake_ws);
        check(!nd.incidents_json().empty(), "Diagnostic incidents activate after sustained trigger");

        // WorkerPool concurrency, priority, cancellation, exception isolation, queue saturation, sync fallback
        WorkerPool pool;
        pool.start(0, 8, false); // synchronous fallback
        int sync_ran = 0;
        check(pool.submit([&] { ++sync_ran; }) == SubmitStatus::RanSynchronously && sync_ran == 1,
              "Disabled WorkerPool falls back synchronously");

        pool.start(2, 8, true);
        std::atomic<int> counter{0};
        CancelToken tok;
        tok.cancel();
        check(pool.submit([&] { counter.fetch_add(1); }, TaskPriority::Normal, tok) == SubmitStatus::Cancelled,
              "Pre-cancelled task is skipped");
        check(pool.submit([] { throw std::runtime_error("boom"); }) == SubmitStatus::Queued,
              "Throwing task is isolated inside worker");
        for (int i = 0; i < 40; ++i) {
            (void)pool.submit([&] { counter.fetch_add(1); }, (i % 3 == 0) ? TaskPriority::High : TaskPriority::Low);
        }
        pool.shutdown(false);
        const auto pst = pool.stats();
        check(pst.failed == 1 && pst.completed == static_cast<std::uint64_t>(counter.load()),
              "WorkerPool isolates exceptions and drains cleanly");

        // Repeated init/shutdown race sanity + multi-producer concurrency
        for (int round = 0; round < 3; ++round) {
            pool.start(2, 128, true);
            std::atomic<int> prod_sum{0};
            std::atomic<int> queued{0};
            std::vector<std::thread> producers;
            for (int t = 0; t < 4; ++t) {
                producers.emplace_back([&] {
                    for (int k = 0; k < 25; ++k) {
                        if (pool.submit([&] { prod_sum.fetch_add(1); }) == SubmitStatus::Queued) {
                            queued.fetch_add(1);
                        }
                    }
                });
            }
            for (auto &th : producers) th.join();
            pool.shutdown(false);
            check(queued.load() == 100 && prod_sum.load() == 100,
                  "Multi-producer WorkerPool executes every queued task without races");
        }

        // Exact sequential-vs-parallel parity: parallel_hash_files
        std::vector<std::filesystem::path> files;
        for (int i = 0; i < 8; ++i) {
            auto fp_path = temp / ("par_" + std::to_string(i) + ".bin");
            std::ofstream(fp_path, std::ios::binary) << std::string(4096, static_cast<char>('a' + i));
            files.push_back(std::move(fp_path));
        }
        WorkerPool seq_pool; seq_pool.start(0, 16, false);
        WorkerPool par_pool; par_pool.start(2, 16, true);
        const auto h_seq = parallel_hash_files(seq_pool, files);
        const auto h_par = parallel_hash_files(par_pool, files);
        check(h_seq == h_par && h_par[0].has_value(), "parallel_hash_files matches sequential SHA-256 verbatim");

        // Exact sequential-vs-parallel parity: parallel_analyze_actor_snapshot
        std::vector<ActorSample> big_actors;
        big_actors.reserve(4096);
        for (int i = 0; i < 4096; ++i) {
            big_actors.push_back({static_cast<std::uint64_t>(i + 1), (i % 2 == 0) ? "minecraft:cow" : "myaddon:npc",
                                  (i % 3 == 0) ? "overworld" : "nether",
                                  static_cast<double>(i % 128 - 64), static_cast<double>(i % 64 - 32),
                                  (i % 5 == 0) ? 1.0 : 0.0, false, false, true, (i % 100 != 0)});
        }
        const auto a_seq = parallel_analyze_actor_snapshot(seq_pool, big_actors, 4);
        const auto a_par = parallel_analyze_actor_snapshot(par_pool, big_actors, 4);
        check(!a_seq.used_parallel && a_par.used_parallel &&
              a_seq.observed_count == a_par.observed_count &&
              a_seq.invalid_skipped == a_par.invalid_skipped &&
              a_seq.moving_count == a_par.moving_count &&
              a_seq.by_category == a_par.by_category &&
              a_seq.by_dimension == a_par.by_dimension &&
              a_seq.regions == a_par.regions,
              "parallel_analyze_actor_snapshot matches sequential aggregation verbatim");
        par_pool.shutdown(false);
    }

    // ------------------------------------------------------------------
    // Stage 6: Chunkize-derived World Preparation & Recovery
    // ------------------------------------------------------------------
    {
        // Floor division & checked arithmetic.
        check(eo::floor_div(-1, 16) == -1 && eo::floor_div(-16, 16) == -1 &&
              eo::floor_div(-17, 16) == -2 && eo::floor_div(15, 16) == 0,
              "floor_div matches mathematical floor semantics");
        rejects([] { (void)eo::checked_add(std::numeric_limits<std::int64_t>::max(), 1, "test"); });
        rejects([] { (void)eo::checked_mul(std::numeric_limits<std::int64_t>::max(), 2, "test"); });

        // Outward spiral square, circle, negative coordinates, exclusion zone & legacy rectangle.
        eo::WorldPrepPlanSpec sq;
        sq.world = "test-world";
        sq.seed = 42;
        sq.dimension = eo::PrepDimension::Overworld;
        sq.shape = eo::PrepShape::Square;
        sq.center_chunk_x = -8;
        sq.center_chunk_z = -4;
        sq.radius_chunks = 6;
        sq.cell_chunks = 4;
        sq.edge_margin = 2;
        sq.exclude_zone = eo::ChunkBounds{-9, -5, -7, -3};
        const auto sq_plan = eo::build_world_prep_plan(sq);
        check(!sq_plan.cells.empty() && sq_plan.total_chunks > 0 && sq_plan.excluded_chunks_skipped > 0 &&
              sq_plan.effective_cell_chunks == 4 && sq_plan.plan_hash.size() == 64,
              "Spiral square plan with negative center and exclusion zone builds cleanly");
        check(sq_plan.preview_json().at("durable_generation_verified").is_null(),
              "Plan preview reports durable_generation_verified as null (Gate B open)");

        auto sq_copy = eo::build_world_prep_plan(sq);
        check(sq_copy.plan_hash == sq_plan.plan_hash, "Plan hash is deterministic");

        eo::WorldPrepPlanSpec ci = sq;
        ci.shape = eo::PrepShape::Circle;
        ci.exclude_zone.reset();
        const auto ci_plan = eo::build_world_prep_plan(ci);
        check(ci_plan.total_chunks <= eo::build_world_prep_plan(
            [&]{ auto s = sq; s.exclude_zone.reset(); return s; }()).total_chunks,
            "Circle plan never exceeds enclosing square chunk count");

        // Reject invalid dimensions, huge radii, bad slot names, and overflow.
        rejects([] {
            eo::parse_world_prep_plan_spec({{"world", "w"}, {"seed", 1}, {"dimension", "custom_dim"},
                                            {"radius_chunks", 4}});
        });
        rejects([] {
            eo::WorldPrepPlanSpec bad;
            bad.world = "w";
            bad.radius_chunks = 200000;
            (void)eo::build_world_prep_plan(bad);
        });
        check(!eo::is_valid_prep_slot_name("eo_prep10") &&
              !eo::is_valid_prep_slot_name("evil; say hi") &&
              eo::is_valid_prep_slot_name("eo_prep0") &&
              eo::is_valid_prep_slot_name("eo_prep9"),
              "Slot name validator strictly enforces eo_prep0..9");
        const auto add_ow = eo::build_add_tickingarea_command(eo::PrepDimension::Overworld, {-1, -1, 0, 0}, "eo_prep0");
        const auto add_ne = eo::build_add_tickingarea_command(eo::PrepDimension::Nether, {0, 0, 1, 1}, "eo_prep1");
        check(add_ow == "tickingarea add -16 64 -16 15 64 15 eo_prep0 true",
              "Overworld tickingarea command matches expected syntax");
        check(add_ne == "execute in nether run tickingarea add 0 64 0 31 64 31 eo_prep1 true",
              "Nether tickingarea command uses execute-in dimension wrapper");
        rejects([] {
            (void)eo::build_add_tickingarea_command(eo::PrepDimension::Overworld, {0, 0, 1, 1}, "bad_slot");
        });

        // Legacy rectangle JSON parsing.
        const auto legacy = eo::parse_world_prep_plan_spec({
            {"world", "eo-bench"}, {"seed", 4310926}, {"dimension", "overworld"},
            {"chunk_x", 80}, {"chunk_z", 80}, {"width", 2}, {"depth", 2},
            {"disk_budget_mib", 64}, {"cpu_percent_one_core", 500}, {"mspt_limit", 45}});
        const auto leg_plan = eo::build_world_prep_plan(legacy);
        check(legacy.rectangle_mode && leg_plan.total_chunks == 4 && leg_plan.cells.size() == 1,
              "Legacy rectangle pregeneration.json parses cleanly");

        // Adaptive PrepGovernor hysteresis & area_limit_reached clamp.
        eo::PrepGovernor gov(1, 6, 35.0, 45.0, 19.0, 500.0);
        check(gov.evaluate({20.0, 20.0, 100.0, 0.5, false}).target_areas == 1, "Governor waits for headroom hysteresis");
        (void)gov.evaluate({20.0, 20.0, 100.0, 0.5, false});
        check(gov.evaluate({20.0, 20.0, 100.0, 0.5, false}).target_areas == 2, "Governor ramps up after 3 headroom ticks");
        (void)gov.evaluate({20.0, 20.0, 100.0, 0.5, false});
        (void)gov.evaluate({20.0, 20.0, 100.0, 0.5, false});
        check(gov.evaluate({20.0, 20.0, 100.0, 0.5, false}).target_areas == 4, "Governor doubles while ramping");
        // Mild pressure hysteresis.
        check(gov.evaluate({38.0, 20.0, 100.0, 0.5, false}).target_areas == 4, "Mild pressure waits for hysteresis");
        check(gov.evaluate({38.0, 20.0, 100.0, 0.5, false}).target_areas == 3, "Mild pressure decrements after 2 ticks");
        // Severe pressure halves immediately.
        check(gov.evaluate({48.0, 18.0, 100.0, 0.5, false}).target_areas == 1, "Severe pressure halves target areas");
        // Low memory triggers pause.
        check(gov.evaluate({20.0, 20.0, 100.0, 0.05, false}).should_pause, "Low memory triggers safety pause");
        // Area limit reached clamps ceiling.
        gov.notify_area_limit_reached(2);
        check(gov.ceiling() == 2 && gov.target_areas() <= 2, "area_limit_reached clamps ceiling");

        // AtomicProgressStore round-trip, corruption, world mismatch, capability & plan hash mismatch.
        const auto tmp_dir = std::filesystem::temp_directory_path() / "eo_stage6_wp_test";
        std::filesystem::remove_all(tmp_dir);
        std::filesystem::create_directories(tmp_dir);
        const auto prog_file = tmp_dir / "world-preparation-progress.json";
        eo::AtomicProgressStore store(prog_file);
        eo::ProgressRecord rec;
        rec.plan_hash = leg_plan.plan_hash;
        rec.world = "eo-bench";
        rec.seed = 4310926;
        rec.state = eo::PrepState::Paused;
        rec.pause_reason = eo::PauseReason::UserPaused;
        rec.user_paused = true;
        rec.persistence_stage = eo::PersistenceStage::SaveRequested;
        rec.total_cells = 4;
        rec.completed_cells = 1;
        rec.completed_chunks = 4;
        rec.total_chunks = 16;
        rec.skipped_cells = {2};
        rec.retry_counts = {{2, 3}};
        store.save(rec);
        const auto loaded = store.load();
        check(loaded && loaded->user_paused && loaded->pause_reason == eo::PauseReason::UserPaused &&
              loaded->skipped_cells.size() == 1 && loaded->retry_counts.at(2) == 3,
              "AtomicProgressStore round-trips all fields accurately");
        check(store.evaluate_recovery("eo-bench", 4310926, true, leg_plan.plan_hash).state == eo::RecoveryState::SafeToResume,
              "Recovery SafeToResume on exact match");
        check(store.evaluate_recovery("other-world", 4310926, true, leg_plan.plan_hash).state == eo::RecoveryState::BlockedWorldMismatch,
              "Recovery BlockedWorldMismatch on world mismatch");
        check(store.evaluate_recovery("eo-bench", 999, true, leg_plan.plan_hash).state == eo::RecoveryState::BlockedWorldMismatch,
              "Recovery BlockedWorldMismatch on seed mismatch");
        check(store.evaluate_recovery("eo-bench", 4310926, false, leg_plan.plan_hash).state == eo::RecoveryState::BlockedCapability,
              "Recovery BlockedCapability when runtime incapable");
        check(store.evaluate_recovery("eo-bench", 4310926, true, "different_hash").state == eo::RecoveryState::AwaitingConfirmation,
              "Recovery AwaitingConfirmation on plan hash mismatch");
        {
            std::ofstream corrupt(prog_file, std::ios::binary | std::ios::trunc);
            corrupt << "{truncated json";
        }
        check(store.evaluate_recovery("eo-bench", 4310926, true, leg_plan.plan_hash).state == eo::RecoveryState::CorruptedProgress,
              "Recovery CorruptedProgress on truncated JSON");
        std::filesystem::remove_all(tmp_dir);

        // Manager lifecycle: manual pause MUST NOT be overridden by player-leave or MSPT recovery.
        const auto mgr_dir = std::filesystem::temp_directory_path() / "eo_stage6_mgr_test";
        std::filesystem::remove_all(mgr_dir);
        eo::OptimizationPolicyEngine policy_engine;
        eo::WorldPreparationManager mgr;
        mgr.set_storage_folder(mgr_dir);
        mgr.register_policies(policy_engine);
        check(policy_engine.policy_mode("world-prep-scheduler").has_value() &&
              policy_engine.policy_mode("world-prep-adaptive-governor").has_value(),
              "Stage 6 policies registered into shared OptimizationPolicyEngine");

        std::vector<std::string> dispatched;
        auto dispatch = [&](const std::string &cmd) { dispatched.push_back(cmd); return true; };

        auto t0 = eo::Clock::now();
        eo::WorldPrepPlanSpec mspec;
        mspec.world = "eo-bench";
        mspec.seed = 4310926;
        mspec.rectangle_mode = true;
        mspec.rect_min_chunk_x = 0;
        mspec.rect_min_chunk_z = 0;
        mspec.rect_width = 1;
        mspec.rect_depth = 1;
        mspec.settle_seconds = 1;
        mspec.cell_timeout_seconds = 10;
        mspec.max_retries = 2;
        mspec.resume_delay_seconds = 5;
        const auto mplan = mgr.plan_operation(mspec);
        const std::uintmax_t plenty_disk = 10ULL * 1024ULL * 1024ULL * 1024ULL;
        mgr.start(mplan, "eo-bench", 4310926, 0, plenty_disk, true, t0);
        // Single-operation guard rejects concurrent start.
        rejects([&] { mgr.start(mplan, "eo-bench", 4310926, 0, plenty_disk, true, t0); });

        // Manual pause must persist across player join/leave and healthy MSPT ticks.
        mgr.pause(dispatch, "manual hold");
        check(mgr.user_paused() && mgr.pause_reason() == eo::PauseReason::UserPaused, "Manual pause sets user_paused");
        eo::WorldPrepTickInput tin;
        tin.now = t0 + std::chrono::seconds(1);
        tin.active_world = "eo-bench";
        tin.active_seed = 4310926;
        tin.online_players = 1;
        tin.mspt = 15.0;
        tin.tps = 20.0;
        tin.available_disk_bytes = plenty_disk;
        mgr.tick(tin, dispatch);
        tin.now = t0 + std::chrono::seconds(30);
        tin.online_players = 0;
        mgr.tick(tin, dispatch);
        check(mgr.state() == eo::PrepState::Paused && mgr.user_paused(),
              "Auto-recovery NEVER overrides manual user pause");

        // Explicit resume -> dispatch slot -> chunk load -> settle -> complete (SaveRequested, Gate B open).
        mgr.resume();
        tin.now = t0 + std::chrono::seconds(31);
        mgr.tick(tin, dispatch);
        check(mgr.active_slots().size() == 1 && mgr.active_slots()[0].slot_name == "eo_prep0",
              "Manager dispatches eo_prep0 slot");
        check(mgr.on_chunk_load("overworld", 0, 0), "ChunkLoadEvent matches active slot");
        tin.now = t0 + std::chrono::seconds(32);
        mgr.tick(tin, dispatch);
        check(mgr.state() == eo::PrepState::Settling, "Observed chunk transitions to Settling");
        tin.now = t0 + std::chrono::seconds(34);
        mgr.tick(tin, dispatch);
        const auto st = mgr.status_json(tin.now);
        check(!mgr.active() && mgr.state() == eo::PrepState::Completed &&
              st.at("persistence_stage") == "save_requested" &&
              st.at("durable_generation_verified").is_null() &&
              !mgr.save_held_by_optimizer(),
              "Completed operation stops cleanly at save_requested with Gate B open");

        // Retry queue + skip after max_retries (2).
        mgr.start(mplan, "eo-bench", 4310926, 0, plenty_disk, true, t0);
        tin.now = t0;
        mgr.tick(tin, dispatch); // attempt 1
        tin.now = t0 + std::chrono::seconds(11);
        mgr.tick(tin, dispatch); // timeout -> retry 1
        tin.now = t0 + std::chrono::seconds(22);
        mgr.tick(tin, dispatch); // timeout -> retry 2
        tin.now = t0 + std::chrono::seconds(33);
        mgr.tick(tin, dispatch); // timeout -> skipped -> complete
        check(!mgr.active() && mgr.retries_json().at("skipped_cells").size() == 1,
              "Cell skipped cleanly after exceeding max_retries");

        // Player-online auto-pause & delayed auto-resume.
        mgr.start(mplan, "eo-bench", 4310926, 0, plenty_disk, true, t0);
        tin.now = t0 + std::chrono::seconds(1);
        tin.online_players = 2;
        mgr.tick(tin, dispatch);
        check(mgr.state() == eo::PrepState::Paused && mgr.pause_reason() == eo::PauseReason::PlayerOnline && !mgr.user_paused(),
              "Online players trigger PlayerOnline pause");
        tin.online_players = 0;
        tin.now = t0 + std::chrono::seconds(2);
        mgr.tick(tin, dispatch);
        check(mgr.state() == eo::PrepState::Paused, "Respects resume_delay_seconds before auto-resume");
        tin.now = t0 + std::chrono::seconds(8);
        mgr.tick(tin, dispatch);
        check(mgr.state() == eo::PrepState::Running, "Auto-resumes PlayerOnline pause after delay");
        mgr.cancel(dispatch, "test cleanup");
        check(!mgr.active() && mgr.active_slots().empty() && !mgr.save_held_by_optimizer(),
              "Cancel clears all slots and save-hold flag");

        // Config schema v3 world_preparation parsing & valid_command.
        auto wp_cfg_doc = eo::Config::defaults();
        check(wp_cfg_doc.contains("world_preparation"), "Config defaults contain world_preparation");
        wp_cfg_doc["world_preparation"]["max_areas"] = 6;
        wp_cfg_doc["world_preparation"]["auto_start"] = false;
        const auto parsed_wp = eo::Config::parse(wp_cfg_doc);
        check(parsed_wp.world_preparation.max_areas == 6 && !parsed_wp.world_preparation.auto_start,
              "Config parses world_preparation section accurately");
        check(eo::valid_command({"pregenerate", "plan"}) &&
              eo::valid_command({"pregenerate", "preview"}) &&
              eo::valid_command({"pregenerate", "progress"}) &&
              eo::valid_command({"pregenerate", "areas"}) &&
              eo::valid_command({"pregenerate", "retries"}) &&
              eo::valid_command({"pregenerate", "recovery", "clear"}) &&
              eo::valid_command({"pregenerate", "history"}) &&
              eo::valid_command({"pregenerate", "about"}) &&
              !eo::valid_command({"pregenerate", "bogus"}),
              "valid_command accepts Stage 6 world preparation commands and rejects unknown ones");
        check(eo::WorldPreparationManager::about_json().at("upstream_author") == "ozz (ozorical)",
              "About metadata attributes Chunkize upstream author");
        std::filesystem::remove_all(mgr_dir);
    }

    // ------------------------------------------------------------------
    // Stage 7: Validation & Reliability Hardening
    // ------------------------------------------------------------------
    {
        // 1. Independent brute-force reference check of spiral planner:
        //    zero duplicate chunks, zero missing in-bounds chunks, unique cell indices.
        auto verify_plan_coverage = [](const eo::WorldPrepPlanSpec &spec) {
            const auto plan = eo::build_world_prep_plan(spec);
            std::set<std::pair<std::int64_t, std::int64_t>> seen_chunks;
            std::set<std::uint64_t> seen_indices;
            std::uint64_t counted = 0;
            for (const auto &cell : plan.cells) {
                check(seen_indices.insert(cell.index).second, "Plan cell indices are unique");
                check(cell.chunk_count == cell.bounds.chunk_count(), "Cell chunk_count matches bounds");
                for (std::int64_t x = cell.bounds.min_x; x <= cell.bounds.max_x; ++x) {
                    for (std::int64_t z = cell.bounds.min_z; z <= cell.bounds.max_z; ++z) {
                        check(seen_chunks.insert({x, z}).second, "Zero duplicate chunks across spiral cells");
                        ++counted;
                    }
                }
            }
            check(counted == plan.total_chunks, "Independent chunk sum matches plan.total_chunks");
            if (spec.shape == eo::PrepShape::Square && !spec.exclude_zone) {
                for (std::int64_t x = plan.overall_bounds.min_x; x <= plan.overall_bounds.max_x; ++x) {
                    for (std::int64_t z = plan.overall_bounds.min_z; z <= plan.overall_bounds.max_z; ++z) {
                        check(seen_chunks.contains({x, z}), "Square plan covers every chunk in overall bounds");
                    }
                }
            }
            if (spec.shape == eo::PrepShape::Circle && !spec.exclude_zone) {
                const long double r2 = static_cast<long double>(spec.radius_chunks) * spec.radius_chunks;
                for (std::int64_t x = plan.overall_bounds.min_x; x <= plan.overall_bounds.max_x; ++x) {
                    for (std::int64_t z = plan.overall_bounds.min_z; z <= plan.overall_bounds.max_z; ++z) {
                        const long double dx = static_cast<long double>(x - spec.center_chunk_x);
                        const long double dz = static_cast<long double>(z - spec.center_chunk_z);
                        if (dx * dx + dz * dz <= r2) {
                            check(seen_chunks.contains({x, z}), "Circle plan covers every chunk inside radius");
                        }
                    }
                }
            }
            if (spec.exclude_zone) {
                for (std::int64_t x = spec.exclude_zone->min_x; x <= spec.exclude_zone->max_x; ++x) {
                    for (std::int64_t z = spec.exclude_zone->min_z; z <= spec.exclude_zone->max_z; ++z) {
                        check(!seen_chunks.contains({x, z}), "Exclusion zone contains zero generated chunks");
                    }
                }
            }
        };

        for (const auto shape : {eo::PrepShape::Square, eo::PrepShape::Circle}) {
            for (const std::int64_t rad : {std::int64_t{0}, std::int64_t{1}, std::int64_t{5}, std::int64_t{8}}) {
                eo::WorldPrepPlanSpec sp;
                sp.world = "ref-world";
                sp.seed = 77;
                sp.shape = shape;
                sp.center_chunk_x = -17;
                sp.center_chunk_z = -9;
                sp.radius_chunks = rad;
                sp.cell_chunks = 4;
                sp.edge_margin = 2;
                verify_plan_coverage(sp);
            }
        }
        eo::WorldPrepPlanSpec ex_sp;
        ex_sp.world = "ref-world";
        ex_sp.seed = 77;
        ex_sp.shape = eo::PrepShape::Square;
        ex_sp.center_chunk_x = -5;
        ex_sp.center_chunk_z = -3;
        ex_sp.radius_chunks = 7;
        ex_sp.cell_chunks = 4;
        ex_sp.edge_margin = 2;
        ex_sp.exclude_zone = eo::ChunkBounds{-6, -4, -4, -2};
        verify_plan_coverage(ex_sp);

        // 2. HIGH #1 fix: mid-cell pause (manual, PlayerOnline, PerformanceSafety) must re-queue interrupted cells.
        const auto pdir = std::filesystem::temp_directory_path() / "eo_stage7_pause_test";
        std::filesystem::remove_all(pdir);
        eo::WorldPreparationManager pmgr;
        pmgr.set_storage_folder(pdir);
        eo::WorldPrepPlanSpec pspec;
        pspec.world = "pause-world";
        pspec.seed = 1234;
        pspec.rectangle_mode = true;
        pspec.rect_min_chunk_x = 0;
        pspec.rect_min_chunk_z = 0;
        pspec.rect_width = 2;
        pspec.rect_depth = 1;
        pspec.cell_chunks = 1;
        pspec.edge_margin = 2;
        pspec.settle_seconds = 0;
        pspec.resume_delay_seconds = 1;
        const auto pplan = pmgr.plan_operation(pspec);
        check(pplan.cells.size() == 2, "Mid-cell pause test has 2 cells");
        const std::uintmax_t plenty = 10ULL * 1024ULL * 1024ULL * 1024ULL;
        std::vector<std::string> pcmds;
        auto pdisp = [&](const std::string &cmd) { pcmds.push_back(cmd); return true; };
        auto pt0 = eo::Clock::now();
        pmgr.start(pplan, "pause-world", 1234, 0, plenty, true, pt0);
        eo::WorldPrepTickInput pin;
        pin.now = pt0;
        pin.active_world = "pause-world";
        pin.active_seed = 1234;
        pin.mspt = 15.0;
        pin.tps = 20.0;
        pin.available_disk_bytes = plenty;
        pmgr.tick(pin, pdisp); // dispatches cell 0
        check(pmgr.active_slots().size() == 1, "Cell 0 dispatched before pause");
        const auto interrupted_cell = pmgr.active_slots()[0].cell_index;
        pmgr.pause(pdisp, "mid-cell manual pause");
        check(pmgr.retries_json().at("queued_retries").get<std::size_t>() == 1,
              "Interrupted cell re-queued on manual pause");
        pmgr.resume();
        pin.now = pt0 + std::chrono::seconds(1);
        pmgr.tick(pin, pdisp); // re-dispatches cell 0
        check(pmgr.active_slots().size() == 1 && pmgr.active_slots()[0].cell_index == interrupted_cell,
              "Interrupted cell is re-dispatched after resume");
        // Complete cell 0 and cell 1 and verify watermark reaches 2.
        const auto &b0 = pmgr.active_slots()[0].bounds;
        check(pmgr.on_chunk_load("overworld", b0.min_x, b0.min_z), "Observed re-dispatched cell 0");
        pin.now = pt0 + std::chrono::seconds(2);
        pmgr.tick(pin, pdisp); // completes cell 0, dispatches cell 1
        check(pmgr.active_slots().size() == 1, "Cell 1 dispatched after cell 0");
        check(pmgr.active_slots()[0].slot_name == "eo_prep1",
              "HIGH #6 fix: slot eo_prep0 removed this tick is NOT reused in the same tick");
        const auto &b1 = pmgr.active_slots()[0].bounds;
        check(pmgr.on_chunk_load("overworld", b1.min_x, b1.min_z), "Observed cell 1");
        pin.now = pt0 + std::chrono::seconds(3);
        pmgr.tick(pin, pdisp); // completes cell 1 -> Completed
        const auto pst = pmgr.status_json(pin.now);
        check(!pmgr.active() && pmgr.state() == eo::PrepState::Completed &&
              pst.at("completed_cells") == 2 && pst.at("watermark_index") == 2,
              "Mid-cell pause/resume completes all cells with watermark == total_cells");
        std::filesystem::remove_all(pdir);

        // 3. Ticking-area collision safety: failed add on first slot must NEVER emit remove for unowned slot.
        {
            eo::WorldPreparationManager cmgr;
            std::vector<std::string> ccmds;
            auto fail_add = [&](const std::string &cmd) {
                ccmds.push_back(cmd);
                return false;
            };
            cmgr.start(pplan, "pause-world", 1234, 0, plenty, true, pt0);
            cmgr.tick(pin, fail_add);
            check(!cmgr.active() && cmgr.state() == eo::PrepState::Failed && ccmds.size() == 1 &&
                  ccmds[0].starts_with("tickingarea add "),
                  "Failed tickingarea add does NOT dispatch remove for unowned slot");
            check(!cmgr.save_held_by_optimizer(), "save_held_by_optimizer stays false on failed start");
        }

        // 4. HIGH #3 fix: strict ProgressRecord::from_json() validation & dimension mismatch recovery.
        const std::string valid_hash(64, 'a');
        auto make_valid_rec = [&]() {
            return nlohmann::json{
                {"schema_version", 1}, {"plan_hash", valid_hash}, {"world", "w"}, {"seed", 1},
                {"dimension", "overworld"}, {"state", "paused"}, {"pause_reason", "user_paused"},
                {"user_paused", true}, {"persistence_stage", "save_requested"},
                {"watermark_index", 1}, {"total_cells", 4}, {"completed_cells", 1},
                {"completed_chunks", 4}, {"total_chunks", 16},
                {"skipped_cells", nlohmann::json::array()}, {"retry_counts", nlohmann::json::object()},
            };
        };
        rejects([&] { auto j = make_valid_rec(); j["retry_counts"] = nlohmann::json::object({{"-1", 1}}); (void)eo::ProgressRecord::from_json(j); });
        rejects([&] { auto j = make_valid_rec(); j["retry_counts"] = nlohmann::json::object({{"1abc", 1}}); (void)eo::ProgressRecord::from_json(j); });
        rejects([&] { auto j = make_valid_rec(); j["completed_cells"] = 5; (void)eo::ProgressRecord::from_json(j); });
        rejects([&] { auto j = make_valid_rec(); j["watermark_index"] = 5; (void)eo::ProgressRecord::from_json(j); });
        rejects([&] { auto j = make_valid_rec(); j["plan_hash"] = "short"; (void)eo::ProgressRecord::from_json(j); });
        rejects([&] { auto j = make_valid_rec(); j["schema_version"] = 99; (void)eo::ProgressRecord::from_json(j); });

        const auto ddir = std::filesystem::temp_directory_path() / "eo_stage7_dim_test";
        std::filesystem::remove_all(ddir);
        std::filesystem::create_directories(ddir);
        eo::AtomicProgressStore dstore(ddir / "world-preparation-progress.json");
        dstore.save(eo::ProgressRecord::from_json(make_valid_rec()));
        check(dstore.evaluate_recovery("w", 1, true, valid_hash, eo::PrepDimension::Nether).state ==
                  eo::RecoveryState::BlockedWorldMismatch,
              "Recovery blocks when persisted dimension differs from requested plan dimension");
        std::filesystem::remove_all(ddir);

        // 5. HIGH #2 fix: AsyncProgressWriter coalesces & strictly preserves latest snapshot ordering.
        const auto adir = std::filesystem::temp_directory_path() / "eo_stage7_async_test";
        std::filesystem::remove_all(adir);
        std::filesystem::create_directories(adir);
        {
            eo::AsyncProgressWriter writer;
            const auto apath = adir / "world-preparation-progress.json";
            writer.set_path(apath);
            for (std::uint64_t i = 1; i <= 50; ++i) {
                auto r = eo::ProgressRecord::from_json(make_valid_rec());
                r.total_cells = 50;
                r.completed_cells = i;
                r.watermark_index = i;
                writer.enqueue(std::move(r));
            }
            writer.flush();
            eo::AtomicProgressStore verify(apath);
            const auto final_rec = verify.load();
            check(final_rec && final_rec->completed_cells == 50 && final_rec->watermark_index == 50 &&
                  writer.last_error().empty(),
                  "AsyncProgressWriter guarantees latest snapshot wins with zero errors");
            writer.stop();
        }
        std::filesystem::remove_all(adir);

        // 6. Repeated WorkerPool concurrency stress (10 cycles x 4 producers x 100 tasks).
        {
            eo::WorkerPool pool;
            for (int cycle = 0; cycle < 10; ++cycle) {
                pool.start(4, 128, true);
                std::atomic<int> ran{0};
                std::vector<std::thread> producers;
                for (int p = 0; p < 4; ++p) {
                    producers.emplace_back([&, p] {
                        for (int t = 0; t < 100; ++t) {
                            eo::CancelToken tok;
                            if (t % 17 == 0) tok.cancel();
                            const auto prio = (t % 3 == 0) ? eo::TaskPriority::High :
                                              (t % 3 == 1) ? eo::TaskPriority::Normal : eo::TaskPriority::Low;
                            (void)pool.submit([&, p, t] {
                                if ((p + t) % 29 == 0) throw std::runtime_error("intentional task error");
                                ran.fetch_add(1, std::memory_order_relaxed);
                            }, prio, tok);
                        }
                    });
                }
                for (auto &th : producers) th.join();
                pool.shutdown(false);
                check(!pool.is_running(), "WorkerPool shuts down cleanly after stress cycle");
            }
            // Zero-worker synchronous fallback parity.
            pool.start(0, 16, false);
            int sync_ran = 0;
            const auto st = pool.submit([&] { ++sync_ran; }, eo::TaskPriority::Normal);
            check(st == eo::SubmitStatus::RanSynchronously && sync_ran == 1,
                  "Zero-worker WorkerPool executes tasks synchronously");
            pool.shutdown(true);
        }

        // 7. Config invalid reload & Stage 2-4 edge-case checks.
        {
            auto good = eo::Config::parse(eo::Config::defaults());
            rejects([&] {
                auto bad = eo::Config::defaults();
                bad["world_preparation"]["max_areas"] = 999;
                (void)eo::Config::parse(bad);
            });
            check(good.world_preparation.max_areas == 4, "Rejected invalid config leaves prior Config intact");

            eo::AddonProfiler empty_prof(eo::ProfilingMode::Detailed);
            const auto esnap = empty_prof.snapshot(1.0);
            check(esnap.summaries.empty(), "Empty AddonProfiler produces zero fabricated summaries");
            (void)empty_prof.record("test.addon", "tick", 42.0);
            const auto one_snap = empty_prof.snapshot(2.0);
            check(one_snap.summaries.size() == 1 && one_snap.summaries[0].executions == 1,
                  "Single-sample AddonProfiler reports valid summary without NaN");
        }
    }

    // ------------------------------------------------------------------
    // Stage 8: Secured Local ManagerIpc Protocol & Loopback Tests
    // ------------------------------------------------------------------
    {
        // RFC 4231 Test Case 2 (HMAC-SHA256)
        check(eo::ipc::hmac_sha256_hex("Jefe", "what do ya want for nothing?") ==
              "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",
              "HMAC-SHA256 matches RFC 4231 Test Case 2 vector");

        // Endpoint & hex validation (reject traversal & uppercase)
        check(eo::ipc::is_valid_endpoint("eo-test_123456"), "Valid IPC endpoint accepted");
        check(!eo::ipc::is_valid_endpoint("../evil"), "Path traversal endpoint rejected");
        check(!eo::ipc::is_valid_endpoint("a/b/c/d/e"), "Slash endpoint rejected");
        check(!eo::ipc::is_valid_endpoint("short"), "Short endpoint rejected");
        check(eo::ipc::is_lower_hex(std::string(64, 'a'), 64, 64) &&
              !eo::ipc::is_lower_hex(std::string(64, 'A'), 64, 64),
              "Lower-hex validator enforced");
        check(eo::ipc::constant_time_equal_hex(std::string(64, 'f'), std::string(64, 'f')) &&
              !eo::ipc::constant_time_equal_hex(std::string(64, 'f'), std::string(64, 'e')),
              "Constant-time proof compare accurate");

        // FrameDecoder fragmented, zero-length, and oversized rejection
        eo::ipc::FrameDecoder dec;
        const auto f1 = eo::ipc::encode_frame(R"({"type":"ping"})");
        std::string got;
        check(dec.push(std::string_view(f1).substr(0, 3), [&](std::string_view) { return false; }),
              "Partial header waits without error");
        check(dec.push(std::string_view(f1).substr(3), [&](std::string_view msg) { got = std::string(msg); return true; }),
              "Complete fragmented frame decoded");
        check(got == R"({"type":"ping"})", "Decoded payload exact");
        const std::string zero_hdr(4, '\0');
        check(!dec.push(zero_hdr, [&](std::string_view) { return true; }), "Zero-length frame rejected");
        dec.reset();
        const std::string huge_hdr = {'\x01', '\x00', '\x00', '\x00'};
        check(!dec.push(huge_hdr, [&](std::string_view) { return true; }), "Oversized frame rejected");
        check(eo::ipc::encode_frame(std::string(eo::ipc::kMaxMessageBytes + 1, 'x')).empty(),
              "encode_frame rejects oversized payload");

        // Real OS loopback IPC test (Named Pipe on Windows, AF_UNIX on Linux)
        eo::ipc::Config cfg;
        cfg.endpoint = "eo_stage8_test_" + eo::ipc::random_hex_nonce(16).substr(0, 12);
        cfg.secret_hex = eo::ipc::random_hex_nonce(32);
        cfg.session_id = eo::ipc::random_hex_nonce(16);
        cfg.server_id = "deadbeef01020304";
        cfg.optimizer_version = "1.2.0";
        eo::ipc::ManagerIpcServer srv;
        check(srv.start(cfg, [] { return nlohmann::json{{"gate_a", "unsupported"}, {"gate_b", "open"}}; }),
              "ManagerIpcServer started on OS local transport");

        const auto ep_path = eo::ipc::platform_endpoint_path(cfg.endpoint);
        auto connect_client = [&](auto fn) {
#ifdef _WIN32
            HANDLE h = INVALID_HANDLE_VALUE;
            for (int i = 0; i < 50 && h == INVALID_HANDLE_VALUE; ++i) {
                h = CreateFileA(ep_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
                if (h == INVALID_HANDLE_VALUE) std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            check(h != INVALID_HANDLE_VALUE, "IPC test client connected to named pipe");
            auto send_all = [&](const std::string &s) {
                DWORD written = 0;
                return WriteFile(h, s.data(), static_cast<DWORD>(s.size()), &written, nullptr) && written == s.size();
            };
            auto recv_frame = [&]() -> nlohmann::json {
                unsigned char hdr[4]{};
                DWORD got_h = 0, total = 0;
                while (total < 4) {
                    if (!ReadFile(h, hdr + total, 4 - total, &got_h, nullptr) || got_h == 0) return {};
                    total += got_h;
                }
                const std::uint32_t len = (hdr[0] << 24) | (hdr[1] << 16) | (hdr[2] << 8) | hdr[3];
                std::string body(len, '\0');
                total = 0;
                while (total < len) {
                    if (!ReadFile(h, body.data() + total, len - total, &got_h, nullptr) || got_h == 0) return {};
                    total += got_h;
                }
                return nlohmann::json::parse(body);
            };
            fn(send_all, recv_frame);
            CloseHandle(h);
#else
            int fd = -1;
            for (int i = 0; i < 50 && fd < 0; ++i) {
                fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
                struct sockaddr_un addr{};
                addr.sun_family = AF_UNIX;
                std::memcpy(addr.sun_path, ep_path.c_str(), ep_path.size() + 1);
                if (::connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
                    ::close(fd);
                    fd = -1;
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                }
            }
            check(fd >= 0, "IPC test client connected to unix socket");
            auto send_all = [&](const std::string &s) {
                std::size_t off = 0;
                while (off < s.size()) {
                    const ssize_t n = ::send(fd, s.data() + off, s.size() - off, 0);
                    if (n <= 0) return false;
                    off += static_cast<std::size_t>(n);
                }
                return true;
            };
            auto recv_frame = [&]() -> nlohmann::json {
                unsigned char hdr[4]{};
                std::size_t off = 0;
                while (off < 4) {
                    const ssize_t n = ::recv(fd, hdr + off, 4 - off, 0);
                    if (n <= 0) return {};
                    off += static_cast<std::size_t>(n);
                }
                const std::uint32_t len = (hdr[0] << 24) | (hdr[1] << 16) | (hdr[2] << 8) | hdr[3];
                std::string body(len, '\0');
                off = 0;
                while (off < len) {
                    const ssize_t n = ::recv(fd, body.data() + off, len - off, 0);
                    if (n <= 0) return {};
                    off += static_cast<std::size_t>(n);
                }
                return nlohmann::json::parse(body);
            };
            fn(send_all, recv_frame);
            ::close(fd);
#endif
        };

        // 1. Incompatible protocol version rejected.
        connect_client([&](auto send_all, auto recv_frame) {
            check(send_all(eo::ipc::encode_frame(nlohmann::json{
                {"type", "hello"}, {"v", 99}, {"client_nonce", eo::ipc::random_hex_nonce(32)}}.dump())),
                "Send bad protocol hello");
            const auto reply = recv_frame();
            check(reply.value("code", "") == "incompatible_protocol", "Incompatible protocol rejected");
        });

        // 2. Wrong HMAC proof rejected.
        connect_client([&](auto send_all, auto recv_frame) {
            const auto cn = eo::ipc::random_hex_nonce(32);
            check(send_all(eo::ipc::encode_frame(nlohmann::json{
                {"type", "hello"}, {"v", 1}, {"client_nonce", cn}}.dump())), "Send hello");
            const auto ch = recv_frame();
            check(ch.value("type", "") == "challenge", "Received challenge");
            check(send_all(eo::ipc::encode_frame(nlohmann::json{
                {"type", "auth"}, {"server", cfg.server_id}, {"session", cfg.session_id},
                {"proof", std::string(64, '0')}}.dump())), "Send bad auth");
            const auto reply = recv_frame();
            check(reply.value("code", "") == "auth_failed", "Wrong HMAC proof rejected");
        });

        // 3. Full mutual HMAC auth + request/response round-trip + drain on primary thread.
        std::atomic<bool> drain_stop{false};
        std::thread drainer([&] {
            while (!drain_stop.load()) {
                (void)srv.drain_requests([](const eo::ipc::Request &req) {
                    return eo::ipc::Response{req.id, true, "ok", {{"echo", req.action}, {"ver", "1.2.0"}}};
                });
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });
        connect_client([&](auto send_all, auto recv_frame) {
            const auto cn = eo::ipc::random_hex_nonce(32);
            check(send_all(eo::ipc::encode_frame(nlohmann::json{
                {"type", "hello"}, {"v", 1}, {"client_nonce", cn}}.dump())), "Send valid hello");
            const auto ch = recv_frame();
            const auto sn = ch.at("server_nonce").template get<std::string>();
            const auto key_raw = eo::ipc::hex_decode(cfg.secret_hex);
            const auto exp_srv = eo::ipc::hmac_sha256_hex(
                key_raw, eo::ipc::auth_transcript("server", cfg.server_id, cfg.session_id, cn, sn));
            check(eo::ipc::constant_time_equal_hex(ch.at("proof").template get<std::string>(), exp_srv),
                  "Server HMAC proof verified");
            const auto cli_proof = eo::ipc::hmac_sha256_hex(
                key_raw, eo::ipc::auth_transcript("client", cfg.server_id, cfg.session_id, cn, sn));
            check(send_all(eo::ipc::encode_frame(nlohmann::json{
                {"type", "auth"}, {"server", cfg.server_id}, {"session", cfg.session_id},
                {"proof", cli_proof}}.dump())), "Send valid auth");
            const auto ready = recv_frame();
            check(ready.value("type", "") == "ready" && ready.value("optimizer_version", "") == "1.2.0",
                  "Received ready handshake");
            check(send_all(eo::ipc::encode_frame(nlohmann::json{
                {"type", "request"}, {"id", 7}, {"action", "ping"}, {"params", nlohmann::json::object()}}.dump())),
                "Send ping request");
            const auto resp = recv_frame();
            check(resp.value("type", "") == "response" && resp.value("id", 0) == 7 && resp.value("ok", false) &&
                  resp.at("payload").value("echo", "") == "ping",
                  "Request/response round-trip verified over local OS transport");
        });
        drain_stop.store(true);
        drainer.join();
        srv.stop();
        check(!srv.is_running() && srv.stats().auth_failures == 2 && srv.stats().connections == 1,
              "ManagerIpcServer stopped cleanly with accurate security counters");

        // 4. Stalled-client bounded shutdown regression test (prevents blocking stop() on full send buffer).
        {
            eo::ipc::Config stall_cfg;
            stall_cfg.endpoint = "eo_stage8_stall_" + eo::ipc::random_hex_nonce(16).substr(0, 12);
            stall_cfg.secret_hex = eo::ipc::random_hex_nonce(32);
            stall_cfg.session_id = eo::ipc::random_hex_nonce(16);
            stall_cfg.server_id = "cafebabe01020304";
            stall_cfg.optimizer_version = "1.2.0";
            eo::ipc::ManagerIpcServer stall_srv;
            check(stall_srv.start(stall_cfg, [] { return nlohmann::json{{"gate_a", "unsupported"}}; }),
                  "Stall regression ManagerIpcServer started");
            const auto stall_ep = eo::ipc::platform_endpoint_path(stall_cfg.endpoint);
            auto do_handshake = [&](auto send_all, auto recv_frame) {
                const auto cn = eo::ipc::random_hex_nonce(32);
                check(send_all(eo::ipc::encode_frame(nlohmann::json{
                    {"type", "hello"}, {"v", 1}, {"client_nonce", cn}}.dump())), "Stall test hello");
                const auto ch = recv_frame();
                const auto sn = ch.at("server_nonce").template get<std::string>();
                const auto key_raw = eo::ipc::hex_decode(stall_cfg.secret_hex);
                const auto cli_proof = eo::ipc::hmac_sha256_hex(
                    key_raw, eo::ipc::auth_transcript("client", stall_cfg.server_id, stall_cfg.session_id, cn, sn));
                check(send_all(eo::ipc::encode_frame(nlohmann::json{
                    {"type", "auth"}, {"server", stall_cfg.server_id}, {"session", stall_cfg.session_id},
                    {"proof", cli_proof}}.dump())), "Stall test auth");
                const auto ready = recv_frame();
                check(ready.value("type", "") == "ready", "Stall test ready received");
            };
            auto flood_and_stop = [&] {
                for (int i = 0; i < 64; ++i) {
                    stall_srv.publish_event("flood", {{"idx", i}, {"blob", std::string(32768, 'z')}});
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                const auto t0 = std::chrono::steady_clock::now();
                stall_srv.stop();
                const auto elapsed_ms =
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                check(elapsed_ms < 1500, "Stalled-client stop() completes within bounded 1500ms window");
                check(!stall_srv.is_running() && !stall_srv.is_client_connected(),
                      "Stalled-client stop() leaves IPC server stopped and disconnected");
            };
#ifdef _WIN32
            HANDLE h = INVALID_HANDLE_VALUE;
            for (int i = 0; i < 50 && h == INVALID_HANDLE_VALUE; ++i) {
                h = CreateFileA(stall_ep.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
                if (h == INVALID_HANDLE_VALUE) std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            check(h != INVALID_HANDLE_VALUE, "Stall test client connected");
            auto send_all = [&](const std::string &s) {
                DWORD written = 0;
                return WriteFile(h, s.data(), static_cast<DWORD>(s.size()), &written, nullptr) && written == s.size();
            };
            auto recv_frame = [&]() -> nlohmann::json {
                unsigned char hdr[4]{};
                DWORD got_h = 0, total = 0;
                while (total < 4) {
                    if (!ReadFile(h, hdr + total, 4 - total, &got_h, nullptr) || got_h == 0) return {};
                    total += got_h;
                }
                const std::uint32_t len = (hdr[0] << 24) | (hdr[1] << 16) | (hdr[2] << 8) | hdr[3];
                std::string body(len, '\0');
                total = 0;
                while (total < len) {
                    if (!ReadFile(h, body.data() + total, len - total, &got_h, nullptr) || got_h == 0) return {};
                    total += got_h;
                }
                return nlohmann::json::parse(body);
            };
            do_handshake(send_all, recv_frame);
            flood_and_stop();
            CloseHandle(h);
#else
            int fd = -1;
            for (int i = 0; i < 50 && fd < 0; ++i) {
                fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
                struct sockaddr_un addr{};
                addr.sun_family = AF_UNIX;
                std::memcpy(addr.sun_path, stall_ep.c_str(), stall_ep.size() + 1);
                if (::connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
                    ::close(fd);
                    fd = -1;
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                }
            }
            check(fd >= 0, "Stall test client connected");
            auto send_all = [&](const std::string &s) {
                std::size_t off = 0;
                while (off < s.size()) {
                    const ssize_t n = ::send(fd, s.data() + off, s.size() - off, 0);
                    if (n <= 0) return false;
                    off += static_cast<std::size_t>(n);
                }
                return true;
            };
            auto recv_frame = [&]() -> nlohmann::json {
                unsigned char hdr[4]{};
                std::size_t off = 0;
                while (off < 4) {
                    const ssize_t n = ::recv(fd, hdr + off, 4 - off, 0);
                    if (n <= 0) return {};
                    off += static_cast<std::size_t>(n);
                }
                const std::uint32_t len = (hdr[0] << 24) | (hdr[1] << 16) | (hdr[2] << 8) | hdr[3];
                std::string body(len, '\0');
                off = 0;
                while (off < len) {
                    const ssize_t n = ::recv(fd, body.data() + off, len - off, 0);
                    if (n <= 0) return {};
                    off += static_cast<std::size_t>(n);
                }
                return nlohmann::json::parse(body);
            };
            do_handshake(send_all, recv_frame);
            flood_and_stop();
            ::close(fd);
#endif
        }
    }

    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
