#include "optimizer/AddonEngine.hpp"
#include "optimizer/ChunkPlan.hpp"
#include "optimizer/PackTools.hpp"
#include "optimizer/Topology.hpp"

#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using nlohmann::json;
namespace fs = std::filesystem;
constexpr auto mib = 1024 * 1024;

template <class Number>
Number parse_integer_arg(const fs::path &argument) {
    const auto text = argument.string();
    Number number{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), number);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::runtime_error("Expected a signed decimal integer");
    return number;
}

json compare_reports(const fs::path &first, const fs::path &second) {
    const auto before = json::parse(eo::read_bounded(first, 64 * mib));
    const auto after = json::parse(eo::read_bounded(second, 64 * mib));
    auto differences = json::array();
    for (const auto key : {"endstone", "bedrock", "api", "os", "architecture", "interval_ticks", "profile"}) {
        if (before.at(key) != after.at(key)) differences.push_back(key);
    }
    if (before.at("tuning").at("properties") != after.at("tuning").at("properties"))
        differences.push_back("performance_properties");
    const auto &a = before.at("advisor");
    const auto &b = after.at("advisor");
    if (a.at("state") != "observed" || b.at("state") != "observed")
        differences.push_back("insufficient_observation");
    const auto &old_evidence = a.at("evidence");
    const auto &new_evidence = b.at("evidence");
    if (old_evidence.at("online_players") != new_evidence.at("online_players"))
        differences.push_back("different_sampled_player_count");
    if (old_evidence.at("topology") != new_evidence.at("topology"))
        differences.push_back("topology");
    auto metrics = json::object();
    if (differences.empty()) {
        for (const auto key : {"sampled_mspt_mean", "private_commit_bytes", "working_set_bytes", "optimizer_callback_mean_us"}) {
            const auto &old_value = old_evidence.at(key);
            const auto &new_value = new_evidence.at(key);
            if (!old_value.is_number() || !new_value.is_number()) continue;
            const double previous = old_value.get<double>();
            const double current = new_value.get<double>();
            const double delta = current - previous;
            const auto change = std::string_view(key) == "sampled_mspt_mean" ? delta >= 2 && delta > previous * .15 :
                std::string_view(key) == "private_commit_bytes" ? delta > 256 * mib : false;
            metrics[key] = {{"baseline", previous}, {"current", current}, {"delta", delta}, {"review", change}};
        }
    }
    return {{"schema_version", 1}, {"metadata_match", differences.empty()}, {"differences", differences},
            {"confidence", "observational"}, {"metrics", metrics},
            {"limitation", "Confirm equivalent workload, world, pack and runtime identity before drawing a conclusion."}};
}

int run(const std::vector<fs::path> &args) {
    if (args.size() == 4 && args[1] == "tune") {
        const auto properties = eo::performance_properties(eo::read_bounded(args[3], mib));
        std::cout << eo::tuning_plan(properties, eo::cpu_topology(), args[2].string()).dump(2) << '\n';
        return 0;
    }
    if (args.size() == 5 && args[1] == "review") {
        const auto properties = eo::read_bounded(args[2], mib);
        const auto plan = json::parse(eo::read_bounded(args[3], mib));
        const auto result = eo::reviewed_properties(properties, plan);
        if (!fs::create_directory(args[4])) throw std::runtime_error("Review output directory already exists");
        std::ofstream output(args[4] / "server.properties.reviewed", std::ios::binary);
        output.exceptions(std::ios::failbit | std::ios::badbit);
        output << result;
        output.close();
        return 0;
    }
    if ((args.size() == 3 || args.size() == 4) && args[1] == "inspect") {
        auto inspection = eo::inspect_pack(args[2]);
        if (args.size() == 4) {
            const auto capture = json::parse(eo::read_bounded(args[3], 64 * mib));
            if (capture.at("schema_version") != 2 || !capture.at("attribution").is_array())
                throw std::runtime_error("Expected the existing offline profile analyzer report");
            auto evidence = json::array();
            for (const auto &entry : capture.at("attribution")) {
                if (entry.at("pack_uuid") != inspection.at("pack_id")) continue;
                evidence.push_back({{"confidence", entry.at("confidence")}, {"sampled_delta_us", entry.at("delta_us")},
                                    {"samples", entry.at("samples")}, {"hotspots", entry.at("hotspots")}});
            }
            inspection["profile_evidence"] = std::move(evidence);
        }
        std::cout << inspection.dump(2, ' ', false, json::error_handler_t::replace) << '\n';
        return 0;
    }
    if (args.size() == 4 && args[1] == "compare") {
        std::cout << compare_reports(args[2], args[3]).dump(2) << '\n';
        return 0;
    }
    if (args.size() >= 3 && args[1] == "inspect-dependencies") {
        const std::vector<fs::path> selected(args.begin() + 2, args.end());
        std::cout << eo::inspect_pack_dependencies(selected).dump(2) << '\n';
        return 0;
    }
    if ((args.size() == 3 || args.size() == 4) && args[1] == "audit-addons") {
        eo::MetadataCache cache;
        const fs::path world_dir = args.size() == 4 ? args[3] : fs::path{};
        const auto packs = cache.scan_packs(args[2], world_dir);
        std::cout << cache.audit_cached({}, packs, "0.11", "2.11.0").dump(2) << '\n';
        return 0;
    }
    if (args.size() == 7 && args[1] == "plan-chunks") {
        std::cout << eo::chunk_plan(parse_integer_arg<std::int64_t>(args[2]), parse_integer_arg<std::int64_t>(args[3]),
                                     args[4].string(), parse_integer_arg<int>(args[5]), args[6].string()).dump(2) << '\n';
        return 0;
    }
#ifdef _WIN32
    if (args.size() == 5 && args[1] == "optimize-packs") {
        const auto report = eo::optimize_packs(args[2], args[3], args[4]);
        std::ofstream evidence(args[4] / "result.json", std::ios::binary);
        evidence.exceptions(std::ios::failbit | std::ios::badbit);
        evidence << report.dump(2) << '\n';
        evidence.close();
        std::cout << "Verified archive output and saved source/output SHA-256 inventories.\n";
        return 0;
    }
#endif
    std::cerr << "Usage: optimizer-tools inspect PACK_DIR [PROFILE_REPORT] | tune safe|balanced|extreme SERVER_PROPERTIES\n"
                 "       optimizer-tools inspect-dependencies PACK_DIR [PACK_DIR ...]\n"
                 "       optimizer-tools audit-addons SERVER_ROOT [WORLD_DIR]\n"
                 "       optimizer-tools plan-chunks BLOCK_X BLOCK_Z exact|radius COUNT|RADIUS circle|square\n"
                 "       optimizer-tools review SERVER_PROPERTIES PLAN_JSON NEW_OUTPUT_DIR\n"
                 "       optimizer-tools compare BASELINE_REPORT CURRENT_REPORT\n";
#ifdef _WIN32
    std::cerr << "       optimizer-tools optimize-packs PINNED_BDS_EXE PACKS_DIR NEW_WORKSPACE\n";
#endif
    return 2;
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) try {
#else
int main(int argc, char **argv) try {
#endif
    return run(std::vector<fs::path>(argv, argv + argc));
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
