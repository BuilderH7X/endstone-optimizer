#include "optimizer/Advisor.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace eo {
using nlohmann::json;
namespace {
constexpr int limit = 1024 * 1024;
struct Setting {
    std::string_view name;
    int minimum, maximum;
};
constexpr Setting settings[] = {{"max-threads", 0, 1024}, {"view-distance", 5, 65535}, {"tick-distance", 4, 12}};

std::string_view trim(std::string_view text) {
    const auto start = text.find_first_not_of(" \t\r");
    if (start == text.npos) return {};
    return text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
}

template<class Function>
void property_lines(std::string_view text, Function visit) {
    if (text.size() > limit || text.find('\0') != text.npos)
        throw std::runtime_error("Unsupported properties file size or encoding");
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        const auto eq = line.find('=');
        auto key = trim(line.substr(0, eq));
        if (key.starts_with("\xEF\xBB\xBF")) key.remove_prefix(3);
        visit(line, eq, end != text.npos, key);
        if (end == text.npos) break;
        text.remove_prefix(end + 1);
    }
}

int parse_setting(const Setting &setting, std::string_view value) {
    value = trim(value);
    int number{};
    if (value.empty()) throw std::runtime_error("Missing performance property value");
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    if (error != std::errc{} || end != value.data() + value.size() ||
        number < setting.minimum || number > setting.maximum)
        throw std::runtime_error("Unsupported performance property value: " + std::string(setting.name));
    return number;
}

Number mean(double sum, std::size_t count) { return count ? Number(sum / count) : std::nullopt; }
json nullable(Number value) { return value ? json(*value) : json(nullptr); }
}

std::string read_bounded(const std::filesystem::path &path, std::size_t maximum) {
    const auto size = std::filesystem::file_size(path);
    if (size > maximum) throw std::runtime_error("Input exceeds the size limit");
    std::ifstream in(path, std::ios::binary);
    std::string data(static_cast<std::size_t>(size), '\0');
    if (!in.read(data.data(), static_cast<std::streamsize>(data.size())) || in.peek() != std::char_traits<char>::eof())
        throw std::runtime_error("Could not read the complete input");
    return data;
}

void DiagnosticBudget::observe(const Sample &sample, double maximum_gap) {
    const double gap = last_ ? sample.uptime_s - *last_ : 0;
    last_ = sample.uptime_s;
    if (gap <= 0 || gap > maximum_gap || !sample.mspt) {
        sustained_ = recovery_ = 0;
        return;
    }
    const bool slow = *sample.mspt >= 48 || (sample.tps && *sample.tps < 18);
    const bool recovered = *sample.mspt <= 38 && sample.tps && *sample.tps >= 19.5;
    sustained_ = slow ? sustained_ + gap : 0;
    recovery_ = recovered ? recovery_ + gap : 0;
    if (sustained_ >= 15) throttled_ = true;
    if (recovery_ >= 30) throttled_ = false;
}

Properties performance_properties(std::string_view text) {
    Properties result;
    property_lines(text, [&result](auto line, auto eq, bool, auto key) {
        for (const auto &setting : settings) {
            if (key != setting.name) continue;
            if (result.contains(key) || eq == line.npos)
                throw std::runtime_error("Duplicate or incomplete performance property: " + std::string(key));
            result.emplace(key, parse_setting(setting, line.substr(eq + 1)));
        }
    });
    return result;
}

json tuning_plan(const Properties &properties, const json &topology, std::string_view profile) {
    if (profile != "safe" && profile != "balanced" && profile != "extreme")
        throw std::runtime_error("Expected safe, balanced or extreme");
    auto changes = json::array();
    const auto add = [&changes](const char *name, int from, int to, const char *workload,
                                const char *reason, const char *tradeoff) {
        changes.push_back({{"property", name}, {"original", from}, {"proposed", to},
                           {"workload", workload}, {"reason", reason}, {"tradeoff", tradeoff},
                           {"confidence", "trial"}, {"restart_required", true},
                           {"rollback", "Restore the original value and restart"}});
    };
    const auto logical = topology.is_object() ? topology.value("startup_affinity_logical", json(nullptr)) : json(nullptr);
    const auto threads = properties.find("max-threads");
    if (profile != "safe" && threads != properties.end() && threads->second > 0 && logical.is_number_integer() &&
        logical <= std::numeric_limits<int>::max() && logical >= 4 && threads->second * 2 < logical.get<int>()) {
        add("max-threads", threads->second, 0, "chunk generation on a dedicated host",
            "In the six-physical-core Windows reference, caps of 1–2 reached the chunk milestone in about 18–20 s and automatic in about 5–6 s. Compare on this host.",
            "Automatic can compete with other workloads. Confirm throughput and tick latency under representative load.");
    }
    if (profile == "extreme") {
        const auto tick = properties.find("tick-distance");
        if (tick != properties.end() && tick->second > 4)
            add("tick-distance", tick->second, 4, "simulation-bound worlds",
                "Fewer chunks will receive simulation ticks around players.",
                "Farms, mobs, and interactions outside the smaller radius can change.");
        const auto view = properties.find("view-distance");
        if (view != properties.end() && view->second > 16)
            add("view-distance", view->second, 16, "exploration and chunk delivery",
                "A smaller view requests less terrain around players.",
                "Players may see less terrain. Test chunk delivery with authorized clients.");
    }
    return {{"schema_version", 1}, {"profile", profile}, {"properties", properties},
            {"available_logical_at_startup", logical}, {"recommendations", std::move(changes)},
            {"performance_prediction", nullptr}};
}

std::string reviewed_properties(std::string_view source, const json &plan) {
    const auto existing = performance_properties(source);
    Properties changes;
    const auto &recommendations = plan.at("recommendations");
    if (!recommendations.is_array() || recommendations.size() > std::size(settings))
        throw std::runtime_error("Invalid reviewed proposal");
    for (const auto &change : recommendations) {
        const auto key = change.at("property").get<std::string>();
        const auto current = existing.find(key);
        const auto setting = std::ranges::find(settings, key, &Setting::name);
        if (setting == std::end(settings) || current == existing.end() ||
            !change.at("original").is_number_integer() || !change.at("proposed").is_number_integer() ||
            change.at("original") != current->second || changes.contains(key))
            throw std::runtime_error("Unsupported, duplicate or stale reviewed proposal");
        const int proposed = parse_setting(*setting, change.at("proposed").dump());
        changes.emplace(key, proposed);
    }
    std::string result;
    result.reserve(source.size());
    property_lines(source, [&](auto line, auto eq, bool newline, auto key) {
        if (const auto it = changes.find(key); it != changes.end()) {
            const auto raw = line.substr(eq + 1);
            const auto first = raw.find_first_not_of(" \t\r");
            const auto last = raw.find_last_not_of(" \t\r");
            result.append(line.substr(0, eq + 1 + first));
            result += std::to_string(it->second);
            result.append(raw.substr(last + 1));
        } else {
            result.append(line);
        }
        if (newline) result += '\n';
    });
    return result;
}

json performance_advice(const std::vector<Sample> &samples, double now, int interval,
                        double overhead_budget, const json &topology) {
    const bool stale = samples.empty() || now - samples.back().uptime_s > std::max(5.0, interval / 10.0);
    json evidence = {{"sample_age_seconds", samples.empty() ? json(nullptr) : json(std::max(0.0, now - samples.back().uptime_s))},
                     {"sampling_interval_ticks", interval}, {"topology", topology}, {"main_thread_cpu", nullptr},
                     {"network_stage_timing", nullptr}, {"storage_latency", nullptr}, {"worker_activity", nullptr},
                     {"loaded_chunks", nullptr}, {"live_script_timing", nullptr}};
    auto findings = json::array();
    if (stale) return {{"schema_version", 1}, {"state", "stale_or_unavailable"}, {"evidence", evidence},
                       {"findings", findings}, {"bottleneck", "unknown"}};
    const auto &latest = samples.back();
    double mspt = 0, tps = 0, callback = 0, oldest = latest.uptime_s;
    std::size_t count = 0, tps_count = 0, slow = 0, earlier_count = 0, recent_count = 0;
    double earlier_mspt = 0, recent_mspt = 0;
    bool stable_player_count = true;
    Number start_commit;
    for (const auto &s : samples) {
        if (s.uptime_s < latest.uptime_s - 120 || !s.mspt) continue;
        oldest = std::min(oldest, s.uptime_s);
        mspt += *s.mspt;
        callback += s.callback_us;
        ++count;
        slow += *s.mspt >= 48;
        stable_player_count &= s.players == latest.players;
        if (s.uptime_s < latest.uptime_s - 60) {
            earlier_mspt += *s.mspt;
            ++earlier_count;
        } else {
            recent_mspt += *s.mspt;
            ++recent_count;
        }
        if (s.tps) { tps += *s.tps; ++tps_count; }
        if (!start_commit) start_commit = s.private_bytes;
    }
    const double span = latest.uptime_s - oldest;
    evidence.update({{"sampled_mspt_mean", nullable(mean(mspt, count))}, {"sampled_tps_mean", nullable(mean(tps, tps_count))},
                     {"slow_samples", slow}, {"valid_samples", count}, {"observed_span_seconds", span},
                     {"optimizer_callback_mean_us", nullable(mean(callback, count))}, {"online_players", latest.players},
                     {"working_set_bytes", nullable(latest.resident_bytes)}, {"private_commit_bytes", nullable(latest.private_bytes)},
                     {"read_transfer_bytes", nullable(latest.read_bytes)}, {"write_transfer_bytes", nullable(latest.write_bytes)},
                     {"process_cpu_percent_one_core", nullable(latest.cpu_pct_one_core)}});
    const bool enough = count >= 4 && span >= 60;
    if (enough && slow > count / 2)
        findings.push_back({{"observation", "tick_budget_pressure"}, {"confidence", "high for sampled pressure"},
                            {"recommendation", "Capture a scoped Spark/Script profile during the affected workload to identify the stage."}});
    const bool costly = enough && callback / count >= overhead_budget;
    if (costly)
        findings.push_back({{"observation", "optimizer_diagnostic_cost"}, {"confidence", "high for measured callback cost"},
                            {"recommendation", "Reduce optional diagnostics and compare callback time at the same load."}});
    if (enough && start_commit && latest.private_bytes && *latest.private_bytes - *start_commit >= 256 * 1024 * 1024)
        findings.push_back({{"observation", "private_commit_growth"}, {"confidence", "medium for observed growth"},
                            {"recommendation", "Compare fixed regions against region cycling and sample private commit after workload recovery."}});
    if (enough && span >= 90 && earlier_count >= 4 && recent_count >= 4 && stable_player_count) {
        const auto before = earlier_mspt / earlier_count;
        const auto after = recent_mspt / recent_count;
        evidence["sampled_mspt_trend"] = {{"earlier_mean", before}, {"recent_mean", after},
                                          {"earlier_count", earlier_count}, {"recent_count", recent_count}};
        if (after - before >= 2 && after > before * 1.15)
            findings.push_back({{"observation", "sampled_mspt_increase"}, {"confidence", "observational"},
                                {"recommendation", "Compare the recent period with a baseline from equivalent work. Player count alone does not establish matching work."}});
    }
    const auto bottleneck = costly && mspt > 0 && callback >= mspt * 100 ? "optimizer_overhead" : "unknown";
    return {{"schema_version", 1}, {"state", enough ? "observed" : "collecting"},
            {"bottleneck", bottleneck}, {"evidence", std::move(evidence)}, {"findings", std::move(findings)}};
}
} // namespace eo
