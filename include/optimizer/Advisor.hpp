#pragma once

#include "optimizer/Core.hpp"

namespace eo {

class DiagnosticBudget {
public:
    void observe(const Sample &sample, double maximum_gap);
    bool throttled() const { return throttled_; }
private:
    Number last_;
    double sustained_{}, recovery_{};
    bool throttled_{};
};

std::string read_bounded(const std::filesystem::path &path, std::size_t maximum);
using Properties = std::map<std::string, int, std::less<>>;
Properties performance_properties(std::string_view text);
nlohmann::json tuning_plan(const Properties &settings, const nlohmann::json &topology, std::string_view profile);
std::string reviewed_properties(std::string_view source, const nlohmann::json &plan);
nlohmann::json performance_advice(const std::vector<Sample> &samples, double now, int interval,
                                 double overhead_budget, const nlohmann::json &topology);
} // namespace eo
