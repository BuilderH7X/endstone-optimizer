#include "optimizer/Analysis.hpp"

#include <algorithm>
#include <array>
#include <future>
#include <iostream>
#include <stdexcept>
#include <tuple>

namespace {
auto stats_key(const eo::Stats &s) {
    return std::tie(s.count, s.mean, s.min, s.max, s.median, s.p95, s.p99);
}

eo::Stats sample_statistics(const std::vector<eo::Sample> &data) {
    std::vector<eo::Number> mspt;
    mspt.reserve(data.size());
    for (const auto &sample : data) mspt.push_back(sample.mspt);
    return eo::summarize(std::move(mspt));
}

using Output = std::pair<eo::Stats, nlohmann::json>;

Output run(const std::vector<eo::Sample> &data, bool parallel) {
    if (!parallel) return {sample_statistics(data), eo::sampled_windows(data)};
    auto worker = std::async(std::launch::async, [&data] { return eo::sampled_windows(data); });
    auto statistics = sample_statistics(data);
    return {std::move(statistics), worker.get()};
}

double median(std::vector<double> values) {
    std::ranges::sort(values);
    return values[values.size() / 2];
}
}

int main() try {
    for (const auto size : {256, 3600, 36000}) {
        std::vector<eo::Sample> data(size);
        for (int i = 0; i < size; ++i) {
            data[i].uptime_s = i / 5.0;
            if (i % 19 != 0) data[i].mspt = i % 241 / 4.0;
        }
        const auto reference = run(data, false);
        std::array<std::vector<double>, 2> observations;
        for (int repeat = 0; repeat < 31; ++repeat) {
            for (int position = 0; position < 2; ++position) {
                const int mode = (repeat + position) % 2;
                const auto started = eo::Clock::now();
                const auto actual = run(data, mode != 0);
                observations[mode].push_back(
                    std::chrono::duration<double, std::micro>(eo::Clock::now() - started).count());
                if (stats_key(reference.first) != stats_key(actual.first) || reference.second != actual.second)
                    throw std::runtime_error("Serial and parallel report calculations differed");
            }
        }
        std::cout << nlohmann::json{{"rows", size}, {"repeats", 31},
            {"serial_median_us", median(observations[0])}, {"parallel_median_us", median(observations[1])},
            {"serial_us", observations[0]}, {"parallel_us", observations[1]}}.dump() << '\n';
    }
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
