#include "optimizer/Topology.hpp"

#include <cerrno>
#include <climits>
#include <bit>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#include <Windows.h>
#elif defined(__linux__)
#include <sched.h>
#include <unistd.h>
#endif

namespace eo {
namespace {
using Count = std::optional<unsigned>;

nlohmann::json value(Count count) {
    return count ? nlohmann::json(*count) : nlohmann::json(nullptr);
}

#ifdef _WIN32
struct ProcessorCounts {
    Count logical;
    Count physical;
    Count affinity_logical;
    Count affinity_physical;
    Count groups;
    Count nodes;
    Count efficiency_classes;
    std::optional<bool> default_cpu_sets;
};

ProcessorCounts processor_counts() {
    ProcessorCounts result;
    if (const auto count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)) result.logical = count;
    if (const auto count = GetActiveProcessorGroupCount()) result.groups = count;

    ULONG default_sets = 0;
    if (GetProcessDefaultCpuSets(GetCurrentProcess(), nullptr, 0, &default_sets) ||
        GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        result.default_cpu_sets = default_sets != 0;
    }

    DWORD_PTR process_mask = 0;
    DWORD_PTR system_mask = 0;
    if (result.groups == 1 && GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask) && process_mask) {
        result.affinity_logical = std::popcount(process_mask);
    }

    DWORD maximum_node_number = 0;
    if (GetNumaHighestNodeNumber(&maximum_node_number) && maximum_node_number <= USHRT_MAX) {
        unsigned count = 0;
        for (DWORD node = 0; node <= maximum_node_number; ++node) {
            GROUP_AFFINITY affinity{};
            if (GetNumaNodeProcessorMaskEx(static_cast<USHORT>(node), &affinity) && affinity.Mask) ++count;
        }
        if (count) result.nodes = count;
    }

    DWORD length = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &length);
    if (!length) return result;
    // Match the alignment of Windows' variable sized records.
    std::vector<ULONG_PTR> memory((length + sizeof(ULONG_PTR) - 1) / sizeof(ULONG_PTR));
    auto *buffer = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *>(memory.data());
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore, buffer, &length)) return result;

    std::set<BYTE> classes;
    unsigned physical = 0;
    unsigned allowed_physical = 0;
    const auto *bytes = reinterpret_cast<const unsigned char *>(memory.data());
    for (DWORD offset = 0; offset < length;) {
        const auto *item = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *>(bytes + offset);
        if (!item->Size || item->Size > length - offset) return result;
        if (item->Relationship == RelationProcessorCore) {
            ++physical;
            classes.insert(item->Processor.EfficiencyClass);
            if (process_mask && item->Processor.GroupCount == 1 &&
                (item->Processor.GroupMask[0].Mask & process_mask)) {
                ++allowed_physical;
            }
        }
        offset += item->Size;
    }
    if (physical) result.physical = physical;
    if (allowed_physical) result.affinity_physical = allowed_physical;
    if (!classes.empty()) result.efficiency_classes = static_cast<unsigned>(classes.size());
    return result;
}
#endif

#ifdef __linux__
struct AffinityCounts {
    Count logical;
    Count physical;
};

AffinityCounts read_affinity() {
    int size = CPU_SETSIZE;
    for (; size <= 65536; size *= 2) {
        auto cleanup = [](cpu_set_t *set) { CPU_FREE(set); };
        std::unique_ptr<cpu_set_t, decltype(cleanup)> mask(CPU_ALLOC(size), cleanup);
        if (!mask) return {};
        const auto bytes = CPU_ALLOC_SIZE(size);
        CPU_ZERO_S(bytes, mask.get());
        if (sched_getaffinity(0, bytes, mask.get()) != 0) {
            if (errno == EINVAL) continue;
            return {};
        }

        const int logical = CPU_COUNT_S(bytes, mask.get());
        if (logical <= 0) return {};
        std::set<std::string> physical;
        for (int cpu = 0; cpu < size; ++cpu) {
            if (!CPU_ISSET_S(cpu, bytes, mask.get())) continue;
            std::ifstream siblings("/sys/devices/system/cpu/cpu" + std::to_string(cpu) +
                                   "/topology/thread_siblings_list");
            std::string ids;
            if (!(siblings >> ids)) return {static_cast<unsigned>(logical), std::nullopt};
            physical.insert(std::move(ids));
        }
        return {static_cast<unsigned>(logical), static_cast<unsigned>(physical.size())};
    }
    return {};
}
#endif
} // namespace

nlohmann::json cpu_topology() {
    Count logical;
    Count physical;
    Count eligible_logical;
    Count eligible_physical;
    Count groups;
    Count numa_nodes;
    Count efficiency_classes;
    nlohmann::json default_cpu_sets = nullptr;

#ifdef _WIN32
    const auto counts = processor_counts();
    logical = counts.logical;
    physical = counts.physical;
    eligible_logical = counts.affinity_logical;
    eligible_physical = counts.affinity_physical;
    groups = counts.groups;
    numa_nodes = counts.nodes;
    efficiency_classes = counts.efficiency_classes;
    if (counts.default_cpu_sets) default_cpu_sets = *counts.default_cpu_sets;
#elif defined(__linux__)
    if (const auto reported = sysconf(_SC_NPROCESSORS_ONLN); reported > 0) logical = static_cast<unsigned>(reported);
    const auto counts = read_affinity();
    eligible_logical = counts.logical;
    eligible_physical = counts.physical;
#endif
    return {{"schema_version", 1}, {"os_online_logical", value(logical)}, {"os_physical", value(physical)},
            {"startup_affinity_logical", value(eligible_logical)},
            {"startup_affinity_physical", value(eligible_physical)},
            {"processor_groups", value(groups)}, {"numa_nodes", value(numa_nodes)},
            {"efficiency_classes", value(efficiency_classes)}, {"process_default_cpu_sets_configured", default_cpu_sets}};
}
nlohmann::json system_memory() {
    nlohmann::json available = nullptr, total = nullptr;
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        available = status.ullAvailPhys;
        total = status.ullTotalPhys;
    }
#elif defined(__linux__)
    std::ifstream meminfo("/proc/meminfo");
    std::string key, line;
    std::uint64_t kb{};
    while (meminfo >> key >> kb && std::getline(meminfo, line)) {
        if (key == "MemAvailable:") available = kb * 1024;
        if (key == "MemTotal:") total = kb * 1024;
        if (!available.is_null() && !total.is_null()) break;
    }
#endif
    return {{"available_bytes", available}, {"physical_bytes", total}, {"source", "operating_system"}};
}
} // namespace eo
