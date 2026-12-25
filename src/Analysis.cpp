#include "optimizer/Analysis.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <numeric>
#include <sstream>

namespace eo {
using nlohmann::json;

IncidentDetector::IncidentDetector(double spike, double sustained, int consecutive, int cooldown)
    : spike_(spike), sustained_(sustained), consecutive_(consecutive), cooldown_(cooldown) {}

const Incident *IncidentDetector::observe(const Sample &sample) {
    const bool slow = sample.mspt && *sample.mspt >= sustained_;
    observed_ = slow ? std::min(observed_ + 1, consecutive_) : 0;
    const bool spike = sample.mspt && *sample.mspt >= spike_;
    if ((!spike && observed_ < consecutive_) || sample.uptime_s < next_) return nullptr;
    auto &entry = incidents_[count_++ % incidents_.size()];
    entry = {count_, sample, spike ? "sampled_mspt_spike" : "consecutive_slow_mspt_samples"};
    next_ = sample.uptime_s + cooldown_;
    return &entry;
}

const Incident *IncidentDetector::last() const {
    return count_ ? &incidents_[(count_ - 1) % incidents_.size()] : nullptr;
}

json IncidentDetector::records() const {
    auto result = json::array();
    for (auto i = count_ - std::min<std::uint64_t>(count_, incidents_.size()); i < count_; ++i) {
        const auto &entry = incidents_[i % incidents_.size()];
        const auto &s = entry.observation;
        result.push_back({{"id", entry.id}, {"trigger", entry.trigger}, {"uptime_s", s.uptime_s},
            {"timestamp_ms", s.timestamp_ms}, {"mspt", s.mspt ? json(*s.mspt) : json(nullptr)},
            {"tps", s.tps ? json(*s.tps) : json(nullptr)},
            {"players", s.players}, {"classification", "unknown"}, {"confidence", "unattributed"}});
    }
    return result;
}

json sampled_windows(const std::vector<Sample> &samples) {
    auto windows = json::array();
    constexpr std::array<double, 13> edges{1, 2, 5, 10, 20, 30, 40, 50, 75, 100, 250, 500, 1000};
    constexpr std::array<double, 8> thresholds{25, 40, 50, 75, 100, 250, 500, 1000};
    constexpr std::array<int, 5> window_seconds{10, 30, 60, 300, 900};

    // Fast path: samples from History::copy() are monotonically ordered by uptime_s.
    const bool monotonic = std::ranges::is_sorted(
        samples, [](const Sample &a, const Sample &b) { return a.uptime_s < b.uptime_s; });
    std::vector<double> values;
    values.reserve(std::min<std::size_t>(samples.size(), 18000));

    for (int seconds : window_seconds) {
        values.clear();
        if (!samples.empty()) {
            const auto cutoff = samples.back().uptime_s - seconds;
            const auto begin_it = monotonic
                ? std::lower_bound(samples.begin(), samples.end(), cutoff,
                                   [](const Sample &s, double c) { return s.uptime_s < c; })
                : samples.begin();
            for (auto it = begin_it; it != samples.end(); ++it) {
                if (it->uptime_s >= cutoff && it->mspt && std::isfinite(*it->mspt) && *it->mspt >= 0)
                    values.push_back(*it->mspt);
            }
        }
        std::sort(values.begin(), values.end());
        std::array<std::size_t, edges.size() + 1> counts{};
        std::array<std::size_t, thresholds.size()> slow{};
        for (double value : values) {
            ++counts[std::lower_bound(edges.begin(), edges.end(), value) - edges.begin()];
            for (std::size_t i = 0; i < thresholds.size(); ++i) slow[i] += value > thresholds[i];
        }
        const auto percentile = [&values](double p) -> json {
            if (values.empty()) return nullptr;
            const double n = (values.size() - 1) * p;
            return std::lerp(values[static_cast<std::size_t>(n)], values[static_cast<std::size_t>(std::ceil(n))],
                             n - std::floor(n));
        };
        double mean = values.empty() ? 0 : std::accumulate(values.begin(), values.end(), 0.0) / values.size();
        double squares = 0;
        for (double value : values) squares += (value - mean) * (value - mean);
        auto percentages = json::array();
        for (auto count : slow) percentages.push_back(values.empty() ? json(nullptr) : json(100.0 * count / values.size()));
        windows.push_back({{"window_seconds", seconds}, {"source", "sampled_mspt"}, {"count", values.size()},
            {"mean", values.empty() ? json(nullptr) : json(mean)}, {"min", percentile(0)}, {"max", percentile(1)},
            {"population_stddev", values.empty() ? json(nullptr) : json(std::sqrt(squares / values.size()))},
            {"p50", percentile(.5)}, {"p75", percentile(.75)}, {"p90", percentile(.90)},
            {"p95", percentile(.95)}, {"p99", percentile(.99)},
            {"p999", values.size() >= 1000 ? percentile(.999) : json(nullptr)},
            {"inclusive_bucket_upper_ms", edges}, {"histogram", counts},
            {"strict_thresholds_ms", thresholds}, {"counts_over_threshold", slow}, {"percent_over_threshold", percentages}});
    }
    return windows;
}

namespace {
inline void append_html_num(std::string &out, double v) {
    char tmp[32];
    const auto [ptr, ec] = std::to_chars(tmp, tmp + sizeof(tmp), v, std::chars_format::general, 6);
    if (ec == std::errc{}) out.append(tmp, static_cast<std::size_t>(ptr - tmp));
}

void append_html_tail(std::string &out, const json &report) {
    out.append("<section><h2>Sampled MSPT windows</h2><table><tr><th>Seconds</th><th>Count</th>"
               "<th>Mean</th><th>p95</th><th>Maximum</th></tr>");
    for (const auto &window : report.at("rolling_sampled_mspt")) {
        out.append("<tr><td>");
        out.append(window.at("window_seconds").dump());
        out.append("</td><td>");
        out.append(window.at("count").dump());
        out.append("</td><td>");
        out.append(window.at("mean").dump());
        out.append("</td><td>");
        out.append(window.at("p95").dump());
        out.append("</td><td>");
        out.append(window.at("max").dump());
        out.append("</td></tr>");
    }
    out.append("</table></section><section><h2>Sampled incidents</h2><p>");
    out.append(std::to_string(report.value("incidents", json::array()).size()));
    out.append(" retained triggers. Structured context is included in report.json.</p></section>");
    if (report.contains("entity_observations")) {
        out.append("<section><h2>Loaded actor observations</h2><table><tr><th>Uptime s</th><th>Loaded</th>"
                   "<th>Processed</th><th>Peak per cell</th><th>One traversal (us)</th><th>Repeated traversals (us)</th></tr>");
        for (const auto &entry : report.at("entity_observations")) {
            out.append("<tr><td>");
            out.append(entry.at("uptime_s").dump());
            out.append("</td><td>");
            out.append(entry.at("loaded_entities").dump());
            out.append("</td><td>");
            out.append(entry.at("processed").dump());
            out.append("</td><td>");
            out.append(entry.at("density").at("highest_count").dump());
            out.append("</td><td>");
            out.append(entry.at("single_scan_us").dump());
            out.append("</td><td>");
            out.append(entry.at("repeated_scan_us").dump());
            out.append("</td></tr>");
        }
        out.append("</table><p>Density counts observed actors in horizontal cells. Active engine modules: 0.</p></section>");
    }
    out.append("</main></html>");
}

constexpr const char *kHtmlHeader = R"HTML(<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Endstone Optimizer telemetry</title>
<style>body{background:#121817;color:#e5eee9;font:16px system-ui;margin:4vw auto;max-width:1050px;padding:0 1em}
h2{color:#50e3a4}section{background:#1b2523;padding:1em;margin:1em 0;border-radius:.65em}
svg{width:100%;display:block;background:#15201e}polyline{fill:none;stroke:#61acff;stroke-width:2}
table{width:100%;border-collapse:collapse}td,th{text-align:left;padding:.5em;border-bottom:1px solid #384d45}</style>
<main><h1>Server telemetry</h1><p>Sampled Endstone observations. Continuous completed-tick data is unavailable.</p>)HTML";
} // namespace

std::string telemetry_html(const json &summary, const std::vector<Sample> &samples) {
    std::string out;
    out.reserve(4096 + samples.size() * 48);
    out.append(kHtmlHeader);
    const std::size_t denom = std::max<std::size_t>(1, samples.empty() ? 1 : samples.size() - 1);
    const std::array<std::pair<const char *, Number Sample::*>, 4> series{{
        {"Sampled TPS", &Sample::tps},
        {"Sampled MSPT", &Sample::mspt},
        {"Working set (bytes)", &Sample::resident_bytes},
        {"CPU percent of one core", &Sample::cpu_pct_one_core}
    }};
    for (const auto &[label, field] : series) {
        double scale = 0;
        for (const auto &s : samples) {
            if (const auto &v = s.*field; v && std::isfinite(*v)) scale = std::max(scale, *v);
        }
        out.append("<section><h2>");
        out.append(label);
        out.append("</h2>");
        if (scale > 0) {
            out.append("<p>Scale 0 to ");
            append_html_num(out, scale);
            out.append("</p><svg viewBox=\"0 0 600 130\" role=\"img\"><polyline points=\"");
            for (std::size_t i = 0; i < samples.size(); ++i) {
                if (const auto &v = samples[i].*field; v && std::isfinite(*v)) {
                    append_html_num(out, 10 + i * 580.0 / denom);
                    out.push_back(',');
                    append_html_num(out, 120 - (*v) * 110.0 / scale);
                    out.push_back(' ');
                }
            }
            out.append("\"/></svg>");
        } else {
            out.append("<p>Unavailable or zero across this capture.</p>");
        }
        out.append("</section>");
    }
    append_html_tail(out, summary);
    return out;
}

std::string telemetry_html(const json &report) {
    // Only trusted labels and validated numeric summaries are embedded in the native report.
    std::string out;
    const auto &samples = report.at("samples");
    out.reserve(4096 + samples.size() * 48);
    out.append(kHtmlHeader);
    for (const auto &[key, label] : std::array<std::pair<const char *, const char *>, 4>{{
            {"tps", "Sampled TPS"}, {"mspt", "Sampled MSPT"},
            {"resident_bytes", "Working set (bytes)"}, {"cpu_pct_one_core", "CPU percent of one core"}}}) {
        double scale = 0;
        for (const auto &s : samples)
            if (s.contains(key) && s.at(key).is_number()) scale = std::max(scale, s.at(key).get<double>());
        out.append("<section><h2>");
        out.append(label);
        out.append("</h2>");
        if (scale > 0) {
            out.append("<p>Scale 0 to ");
            append_html_num(out, scale);
            out.append("</p><svg viewBox=\"0 0 600 130\" role=\"img\"><polyline points=\"");
            std::size_t index = 0;
            const std::size_t denom = std::max<std::size_t>(1, samples.size() - 1);
            for (const auto &s : samples) {
                if (s.contains(key) && s.at(key).is_number()) {
                    append_html_num(out, 10 + index * 580.0 / denom);
                    out.push_back(',');
                    append_html_num(out, 120 - s.at(key).get<double>() * 110.0 / scale);
                    out.push_back(' ');
                }
                ++index;
            }
            out.append("\"/></svg>");
        } else out.append("<p>Unavailable or zero across this capture.</p>");
        out.append("</section>");
    }
    append_html_tail(out, report);
    return out;
}
} // namespace eo
