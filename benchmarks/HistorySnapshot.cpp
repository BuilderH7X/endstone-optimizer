#include "optimizer/Core.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
std::vector<eo::Sample> legacy_copy(const std::vector<eo::Sample> &ring, std::size_t first) {
    std::vector<eo::Sample> result;
    result.reserve(ring.size());
    for (std::size_t i = 0; i < ring.size(); ++i) result.push_back(ring[(first + i) % ring.size()]);
    return result;
}

double median(std::vector<double> values) {
    std::ranges::sort(values);
    return values[values.size() / 2];
}
}

int main() try {
    for (std::size_t size : {256, 3600, 36000}) {
        eo::History history(size);
        std::vector<eo::Sample> ring(size);
        const auto wrap = size / 3;
        for (std::size_t index = 0; index < size + wrap; ++index) {
            eo::Sample row;
            row.timestamp_ms = static_cast<std::int64_t>(index);
            row.mspt = index % 3 ? eo::Number(index * .25) : std::nullopt;
            history.push(row);
            ring[index % size] = row;
        }
        std::array<std::vector<double>, 2> times;
        for (int repeat = 0; repeat < 51; ++repeat) {
            for (int position = 0; position < 2; ++position) {
                const int mode = (repeat + position) % 2;
                const auto start = eo::Clock::now();
                const auto result = mode == 0 ? legacy_copy(ring, wrap) : history.copy();
                times[mode].push_back(std::chrono::duration<double, std::micro>(eo::Clock::now() - start).count());
                if (result.size() != size) throw std::runtime_error("Snapshot size mismatch");
                for (std::size_t index = 0; index < size; ++index) {
                    const auto &expected = ring[(wrap + index) % size];
                    if (result[index].timestamp_ms != expected.timestamp_ms || result[index].mspt != expected.mspt)
                        throw std::runtime_error("Snapshot sample mismatch");
                }
            }
        }
        std::cout << nlohmann::json{{"rows", size}, {"repeats", 51},
            {"baseline_median_us", median(times[0])}, {"candidate_median_us", median(times[1])},
            {"baseline_us", times[0]}, {"candidate_us", times[1]}}.dump() << '\n';
    }
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
