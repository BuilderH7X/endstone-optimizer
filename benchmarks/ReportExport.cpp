#include "optimizer/Core.hpp"

#include <cstdlib>
#include <ctime>
#include <iostream>
#include <new>
#include <stdexcept>

namespace {
std::size_t calls, requested;
bool measuring;
}

#ifndef EO_REPORT_SANITIZE
namespace {
// This single-threaded component fixture counts calls to ordinary C++ new only.
void *allocate(std::size_t size) {
    if (auto *memory = std::malloc(size ? size : 1)) {
        if (measuring) {
            ++calls;
            requested += size;
        }
        return memory;
    }
    throw std::bad_alloc();
}
}

void *operator new(std::size_t size) { return allocate(size); }
void *operator new[](std::size_t size) { return allocate(size); }
void operator delete(void *memory) noexcept { std::free(memory); }
void operator delete[](void *memory) noexcept { std::free(memory); }
void operator delete(void *memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void *memory, std::size_t) noexcept { std::free(memory); }
#endif

int main(int argc, char **argv) try {
    if (argc != 3) throw std::runtime_error("usage: report-export fresh-directory row-count");
    const auto rows = std::stoul(argv[2]);
    if (rows > 36000) throw std::runtime_error("row count exceeds the supported history limit");

    eo::Report report{argv[1], {{"schema_version", 1}, {"label", "Phase 7 — export parity"}}, {}};
    report.samples.resize(rows);
    for (std::size_t i = 0; i < rows; ++i) {
        auto &sample = report.samples[i];
        sample.timestamp_ms = 1700000000000 + static_cast<std::int64_t>(i * 50);
        sample.uptime_s = i * 0.05;
        sample.mspt = i % 170 / 4.0;
        sample.tps = 20;
        sample.players = i % 9;
        sample.callback_us = i % 60;
        if (i % 2) sample.private_bytes = 512000000;
    }
    const auto path = report.directory / "report.json";
    const auto before = eo::resources(true);
    const auto cpu = std::clock();
    const auto start = eo::Clock::now();
    measuring = true;
    eo::write_report(std::move(report));
    measuring = false;
    const auto wall_ms = std::chrono::duration<double, std::milli>(eo::Clock::now() - start).count();
    const double cpu_ms = 1000.0 * (std::clock() - cpu) / CLOCKS_PER_SEC;
    const auto after = eo::resources(true);
    std::cout << nlohmann::json{
        {"rows", rows}, {"wall_ms", wall_ms}, {"cpu_ms", cpu_ms}, {"new_calls", calls},
        {"new_requested_bytes", requested}, {"output_bytes", std::filesystem::file_size(path)},
        {"rss_before_bytes", before.resident_bytes ? nlohmann::json(*before.resident_bytes) : nullptr},
        {"rss_peak_bytes", after.peak_resident_bytes ? nlohmann::json(*after.peak_resident_bytes) : nullptr}
    }.dump() << '\n';
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
