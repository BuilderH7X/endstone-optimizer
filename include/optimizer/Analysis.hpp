#pragma once

#include "optimizer/Core.hpp"

#include <array>

namespace eo {

struct Incident {
    std::uint64_t id{};
    Sample observation;
    std::string_view trigger;
};

class IncidentDetector {
public:
    IncidentDetector() = default;
    IncidentDetector(double spike, double sustained, int consecutive, int cooldown);
    const Incident *observe(const Sample &sample);
    const Incident *last() const;
    nlohmann::json records() const;
private:
    double spike_{100}, sustained_{50};
    int consecutive_{3}, cooldown_{30}, observed_{};
    double next_{};
    std::uint64_t count_{};
    std::array<Incident, 32> incidents_{};
};

nlohmann::json sampled_windows(const std::vector<Sample> &samples);
std::string telemetry_html(const nlohmann::json &report);
std::string telemetry_html(const nlohmann::json &summary, const std::vector<Sample> &samples);

} // namespace eo
