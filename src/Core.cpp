#include "optimizer/Analysis.hpp"
#include "optimizer/BoundedFile.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace eo {
using nlohmann::json;
namespace {
const json &section(const json &root, const char *key) {
    static const json empty = json::object();
    const auto it = root.find(key);
    if (it == root.end()) return empty;
    if (!it->is_object()) throw std::runtime_error(std::string(key) + " must be an object");
    return *it;
}

template<class T> T value(const json &object, const char *key, T fallback) {
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    bool correct_type;
    if constexpr (std::is_same_v<T, bool>) correct_type = it->is_boolean();
    else if constexpr (std::is_same_v<T, std::string>) correct_type = it->is_string();
    else if constexpr (std::is_integral_v<T>) correct_type = it->is_number_integer();
    else correct_type = it->is_number();
    if (!correct_type) throw std::runtime_error(std::string(key) + " has an invalid type");
    if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) {
        if (it->get<double>() < -2147483648.0 || it->get<double>() > 2147483647.0)
            throw std::runtime_error(std::string(key) + " is outside the integer range");
    }
    return it->get<T>();
}

void range(double number, double low, double high, const char *key) {
    if (!std::isfinite(number) || number < low || number > high)
        throw std::runtime_error(std::string(key) + " is outside the supported range");
}
json scalar(Number value) { return value ? json(*value) : json(nullptr); }
json stats_json(const Stats &s) {
    return {{"count", s.count}, {"mean", scalar(s.mean)}, {"min", scalar(s.min)},
            {"max", scalar(s.max)}, {"median", scalar(s.median)}, {"p95", scalar(s.p95)},
            {"p99", scalar(s.p99)}};
}
} // namespace

json Config::defaults() {
    return {{"schema_version", 3}, {"general", {{"enabled", true}, {"profile", "safe"}, {"debug", false}}},
        {"telemetry", {{"enabled", true}, {"sample_interval_ticks", 20}, {"history_capacity", 3600}}},
        {"diagnostics", {{"enabled", true}, {"level", "info"}, {"slow_sample_threshold_ms", 50.0},
                         {"overhead_threshold_us", 1000.0}}},
        {"adaptive", {{"enabled", false}}},
        {"benchmark", {{"enabled", false}}},
        {"analysis", {{"extended_resources", false}, {"incidents", false}, {"spike_mspt", 100.0},
                      {"consecutive_slow", 3}, {"incident_cooldown_seconds", 30}}},
        {"entity_analysis", {{"enabled", false}, {"shadow_validation", false}, {"interval_seconds", 30},
                             {"max_entities", 2048}}}};
}

Config Config::parse(const json &root) {
    if (!root.is_object()) throw std::runtime_error("Expected configuration object");
    const auto schema = value(root, "schema_version", 0);
    if (schema < 1 || schema > 3) throw std::runtime_error("Expected configuration schema_version 1, 2 or 3");
    Config c;
    const auto &general = section(root, "general");
    const auto &telemetry = section(root, "telemetry");
    const auto &diagnostics = section(root, "diagnostics");
    const auto &benchmark = section(root, "benchmark");
    c.enabled = value(general, "enabled", c.enabled);
    c.debug = value(general, "debug", c.debug);
    c.profile = value(general, "profile", c.profile);
    if (c.profile != "safe" && c.profile != "balanced" && c.profile != "extreme")
        throw std::runtime_error("Expected safe, balanced or extreme profile");
    c.adaptive = value(section(root, "adaptive"), "enabled", false);
    c.telemetry = value(telemetry, "enabled", c.telemetry);
    c.interval = value(telemetry, "sample_interval_ticks", c.interval);
    c.capacity = value(telemetry, "history_capacity", c.capacity);
    c.diagnostics = value(diagnostics, "enabled", c.diagnostics);
    c.level = value(diagnostics, "level", c.level);
    if (c.level != "info" && c.level != "warning" && c.level != "error")
        throw std::runtime_error("diagnostics.level must be info, warning or error");
    c.slow_mspt = value(diagnostics, "slow_sample_threshold_ms", c.slow_mspt);
    c.overhead_us = value(diagnostics, "overhead_threshold_us", c.overhead_us);
    c.benchmark = value(benchmark, "enabled", c.benchmark);
    if (schema >= 2) {
        const auto &analysis = section(root, "analysis");
        c.extended_resources = value(analysis, "extended_resources", c.extended_resources);
        c.incidents = value(analysis, "incidents", c.incidents);
        c.spike_mspt = value(analysis, "spike_mspt", c.spike_mspt);
        c.consecutive_slow = value(analysis, "consecutive_slow", c.consecutive_slow);
        c.incident_cooldown = value(analysis, "incident_cooldown_seconds", c.incident_cooldown);
        range(c.spike_mspt, 1, 60000, "spike_mspt");
        range(c.consecutive_slow, 1, 60, "consecutive_slow");
        range(c.incident_cooldown, 1, 3600, "incident_cooldown_seconds");
    }
    if (schema >= 3) {
        const auto &entity = section(root, "entity_analysis");
        c.entity_observation = value(entity, "enabled", c.entity_observation);
        c.entity_shadow = value(entity, "shadow_validation", c.entity_shadow);
        c.entity_interval_seconds = value(entity, "interval_seconds", c.entity_interval_seconds);
        c.entity_limit = value(entity, "max_entities", c.entity_limit);
        range(c.entity_interval_seconds, 5, 3600, "entity interval_seconds");
        range(c.entity_limit, 1, 8192, "entity max_entities");
    }
    range(c.interval, 1, 1200, "sample_interval_ticks");
    range(c.capacity, 16, 36000, "history_capacity");
    range(c.slow_mspt, 1, 60000, "slow_sample_threshold_ms");
    range(c.overhead_us, 1, 100000, "overhead_threshold_us");
    return c;
}

Config Config::load(const std::filesystem::path &file) {
    if (std::filesystem::symlink_status(file).type() == std::filesystem::file_type::not_found) {
        std::filesystem::create_directories(file.parent_path());
        std::ofstream out(file);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << defaults().dump(2) << '\n';
        out.close();
    }
    return parse(json::parse(read_bounded(file, 1024 * 1024), nullptr, false));
}

std::string_view name(Support state) {
    switch (state) {
    case Support::Supported: return "Supported";
    case Support::Partial: return "Partially supported";
    case Support::Unsupported: return "Unsupported";
    case Support::Unknown: return "Unknown";
    case Support::Experimental: return "Experimental";
    }
    return "Unknown";
}

Support runtime_support(std::string_view endstone, std::string_view bedrock, std::string_view api, bool windows_x64) {
    if (endstone.empty() || bedrock.empty() || api.empty()) return Support::Unknown;
    if (endstone == "0.11.18" && (bedrock == "26.71" || bedrock == "1.26.71") && api == "0.11")
        return Support::Experimental;
    if (endstone != "0.11.17" || (bedrock != "26.70" && bedrock != "1.26.70") || api != "0.11")
        return Support::Unsupported;
    return windows_x64 ? Support::Supported : Support::Partial;
}

Resources resources(bool extended) {
    Resources result;
#ifdef _WIN32
    FILETIME start{}, end{}, kernel{}, user{};
    if (GetProcessTimes(GetCurrentProcess(), &start, &end, &kernel, &user)) {
        const auto seconds = [](FILETIME time) {
            return ((static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime) / 1e7;
        };
        result.cpu_time_s = seconds(kernel) + seconds(user);
    }
    PROCESS_MEMORY_COUNTERS_EX counters{};
    const auto size = extended ? sizeof(counters) : sizeof(PROCESS_MEMORY_COUNTERS);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
                             static_cast<DWORD>(size))) {
        result.resident_bytes = static_cast<double>(counters.WorkingSetSize);
        if (extended) {
            result.private_bytes = static_cast<double>(counters.PrivateUsage);
            result.peak_resident_bytes = static_cast<double>(counters.PeakWorkingSetSize);
        }
    }
    if (extended) {
        IO_COUNTERS io{};
        if (GetProcessIoCounters(GetCurrentProcess(), &io)) {
            result.read_bytes = static_cast<double>(io.ReadTransferCount);
            result.write_bytes = static_cast<double>(io.WriteTransferCount);
        }
    }
#else
    timespec time{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &time) == 0)
        result.cpu_time_s = time.tv_sec + time.tv_nsec / 1e9;
    if (extended) {
        rusage usage{};
        if (getrusage(RUSAGE_SELF, &usage) == 0) result.peak_resident_bytes = usage.ru_maxrss * 1024.0;
    }
    // Current Linux RSS and I/O are collected by the external runner.
#endif
    return result;
}

Number reading(double value) { return std::isfinite(value) && value >= 0 ? Number(value) : std::nullopt; }
bool allowed(bool admin_action, bool operator_permission) { return !admin_action || operator_permission; }
bool valid_command(const std::vector<std::string> &args) {
    if (args.empty()) return true;
    if (args.size() == 3)
        return (args[0] == "optimize" && (args[1] == "info" || args[1] == "enable" || args[1] == "disable")) ||
               (args[0] == "pregenerate" && args[1] == "start" && args[2] == "confirm");
    if (args.size() == 2) {
        if (args[0] == "advisor") return args[1] == "analyze" || args[1] == "export" || args[1] == "status";
        if (args[0] == "pregenerate") return args[1] == "status" || args[1] == "pause" ||
                                               args[1] == "resume" || args[1] == "cancel";
        if (args[0] == "tune") return args[1] == "recommend";
        if (args[0] == "benchmark") return args[1] == "start" || args[1] == "stop" || args[1] == "status";
        if (args[0] == "debug") return args[1] == "on" || args[1] == "off";
        if (args[0] == "ticks") return args[1] == "histogram";
        if (args[0] == "report") return args[1] == "html" || args[1] == "optimization";
        if (args[0] == "entities")
            return args[1] == "stats" || args[1] == "types" || args[1] == "dimensions" ||
                   args[1] == "density" || args[1] == "queries" || args[1] == "hotspots";
        if (args[0] == "optimize")
            return args[1] == "status" || args[1] == "modules" || args[1] == "conflicts" ||
                   args[1] == "validation" || args[1] == "diagnostics";
        if (args[0] == "ai") return args[1] == "stats" || args[1] == "hotspots";
        if (args[0] == "collision" || args[0] == "pathfinding" || args[0] == "cache") return args[1] == "stats";
        if (args[0] == "profile") return args[1] == "status";
        if (args[0] == "hotspots") return args[1] == "native" || args[1] == "scripts";
        return false;
    }
    if (args.size() != 1) return false;
    for (const auto action : {"help", "status", "version", "tps", "stats", "modules", "compatibility", "report", "reload", "ticks", "spikes", "memory", "addons", "threads", "hotspots", "hardware"})
        if (args[0] == action) return true;
    return false;
}

History::History(std::size_t capacity) : data_(capacity) {
    if (!capacity) throw std::invalid_argument("History capacity must be positive");
}
Sample &History::push(Sample sample) {
    auto &slot = data_[next_];
    slot = std::move(sample);
    next_ = (next_ + 1) % data_.size();
    if (size_ < data_.size()) ++size_;
    else ++overwritten_;
    return slot;
}
const Sample *History::last() const {
    return size_ ? &data_[(next_ + data_.size() - 1) % data_.size()] : nullptr;
}
std::vector<Sample> History::copy() const {
    std::vector<Sample> result;
    result.reserve(size_);
    const auto first = (next_ + data_.size() - size_) % data_.size();
    const auto tail = std::min(size_, data_.size() - first);
    result.insert(result.end(), data_.begin() + first, data_.begin() + first + tail);
    result.insert(result.end(), data_.begin(), data_.begin() + size_ - tail);
    return result;
}

bool Benchmark::start(std::size_t capacity) {
    if (active()) return false;
    samples_.emplace(capacity);
    return true;
}
bool Benchmark::append(const Sample &sample) {
    if (!samples_) return false;
    samples_->push(sample);
    return true;
}
std::optional<History> Benchmark::stop() { return std::exchange(samples_, std::nullopt); }

Stats summarize(std::vector<Number> values) {
    std::erase_if(values, [](Number n) { return !n || !std::isfinite(*n); });
    if (values.empty()) return {};
    std::sort(values.begin(), values.end());
    double sum = 0;
    for (auto n : values) sum += *n;
    const auto percentile = [&values](double p) {
        const double index = (values.size() - 1) * p;
        const auto low = static_cast<std::size_t>(index);
        return std::lerp(*values[low], *values[static_cast<std::size_t>(std::ceil(index))], index - low);
    };
    return {values.size(), sum / values.size(), values.front(), values.back(),
            percentile(.5), percentile(.95), percentile(.99)};
}
std::optional<std::uint64_t> RateLimit::allow(std::string_view code, Clock::time_point now) {
    auto it = entries_.find(code);
    if (it == entries_.end()) {
        entries_.emplace(code, Entry{now + std::chrono::seconds(30)});
        return 0;
    }
    auto &entry = it->second;
    if (now < entry.next) {
        ++entry.suppressed;
        return std::nullopt;
    }
    entry.next = now + std::chrono::seconds(30);
    return std::exchange(entry.suppressed, 0);
}

std::string write_report(Report report) {
    const auto start = Clock::now();
    auto document = std::move(report.metadata);
    auto rows = json::array();
    rows.get_ref<json::array_t &>().reserve(report.samples.size());
    std::vector<Number> mspt, tps, overhead;
    mspt.reserve(report.samples.size());
    tps.reserve(report.samples.size());
    overhead.reserve(report.samples.size());
    for (const auto &s : report.samples) {
        rows.push_back({{"timestamp_ms", s.timestamp_ms}, {"optimizer_uptime_s", s.uptime_s}, {"tps", scalar(s.tps)},
            {"average_tps", scalar(s.average_tps)}, {"mspt", scalar(s.mspt)}, {"average_mspt", scalar(s.average_mspt)},
            {"tick_usage", scalar(s.tick_usage)}, {"average_tick_usage", scalar(s.average_tick_usage)},
            {"players", s.players}, {"cpu_time_s", scalar(s.cpu_time_s)}, {"resident_bytes", scalar(s.resident_bytes)},
            {"cpu_pct_one_core", scalar(s.cpu_pct_one_core)}, {"cpu_pct_host", scalar(s.cpu_pct_host)},
            {"private_bytes", scalar(s.private_bytes)}, {"peak_resident_bytes", scalar(s.peak_resident_bytes)},
            {"read_transfer_bytes", scalar(s.read_bytes)}, {"write_transfer_bytes", scalar(s.write_bytes)},
            {"sample_us", s.sample_us}, {"statistics_us", s.statistics_us}, {"diagnostics_us", s.diagnostics_us},
            {"callback_us", s.callback_us}});
        mspt.push_back(s.mspt);
        tps.push_back(s.tps);
        overhead.push_back(s.callback_us);
    }
    document["measurement"] = "sampled_server_telemetry";
    document["sampled_mspt"] = stats_json(summarize(std::move(mspt)));
    document["sampled_tps"] = stats_json(summarize(std::move(tps)));
    document["callback_us"] = stats_json(summarize(std::move(overhead)));
    document["individual_ticks"] = nullptr;
    document["rolling_sampled_mspt"] = sampled_windows(report.samples);
    document["dropped_samples"] = report.dropped;
    document["history_storage_bytes"] = report.history_bytes;
    document["report_queue_depth"] = 1;
    document["samples"] = std::move(rows);
    document["report_prepare_ms"] = std::chrono::duration<double, std::milli>(Clock::now() - start).count();

    const auto write = [&report](const char *filename, const std::string &contents) {
        std::ofstream out(report.directory / filename, std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << contents;
        out.close();
    };
    std::filesystem::create_directories(report.directory.parent_path());
    if (!std::filesystem::create_directory(report.directory))
        throw std::runtime_error("Report directory already exists");
    std::ofstream csv(report.directory / "samples.csv", std::ios::binary);
    csv.exceptions(std::ios::failbit | std::ios::badbit);
    csv << "timestamp_ms,optimizer_uptime_s,tps,average_tps,mspt,average_mspt,tick_usage,average_tick_usage,players,"
           "cpu_time_s,resident_bytes,sample_us,statistics_us,diagnostics_us,callback_us\n";
    csv << std::setprecision(12);
    for (const auto &s : report.samples) {
        csv << s.timestamp_ms << ',' << s.uptime_s;
        for (auto item : {s.tps, s.average_tps, s.mspt, s.average_mspt, s.tick_usage, s.average_tick_usage}) {
            csv << ',';
            if (item) csv << *item;
        }
        csv << ',' << s.players;
        for (auto item : {s.cpu_time_s, s.resident_bytes}) {
            csv << ',';
            if (item) csv << *item;
        }
        csv << ',' << s.sample_us << ',' << s.statistics_us << ',' << s.diagnostics_us << ',' << s.callback_us << '\n';
    }
    csv.close();
    std::ostringstream markdown;
    markdown << "# Endstone Optimizer report\n\nSampled server telemetry. Individual tick metrics are unavailable.\n\n"
             << "- Samples: " << report.samples.size() << "\n- Dropped samples: " << report.dropped
             << "\n- Sampled MSPT mean: " << document["sampled_mspt"]["mean"]
             << "\n- Sampled TPS minimum: " << document["sampled_tps"]["min"]
             << "\n- Callback mean in microseconds: " << document["callback_us"]["mean"] << '\n';
    write("summary.md", markdown.str());
    if (report.html) write("index.html", telemetry_html(document));
    document["report_prepare_and_first_writes_ms"] =
        std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    // Publish the completed JSON only after serialization and the file close succeed.
    const auto pending = report.directory / "report.json.tmp";
    try {
        std::ofstream out(pending, std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << std::setw(2) << document << '\n';
        out.close();
        std::filesystem::rename(pending, report.directory / "report.json");
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(pending, ignored);
        throw;
    }
    return report.directory.filename().string();
}

bool ReportWorker::submit(Report report) {
    if (busy()) return false;
    pending_ = std::async(std::launch::async, write_report, std::move(report));
    return true;
}
std::optional<std::string> ReportWorker::poll() {
    if (!busy() || pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return std::nullopt;
    return drain();
}
std::optional<std::string> ReportWorker::drain() {
    if (!busy()) return std::nullopt;
    return pending_.get();
}
} // namespace eo
