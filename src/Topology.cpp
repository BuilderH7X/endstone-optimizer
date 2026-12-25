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
    nlohmann::json swap_total = nullptr, swap_free = nullptr, cgroup_limit = nullptr;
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
        else if (key == "MemTotal:") total = kb * 1024;
        else if (key == "SwapTotal:") swap_total = kb * 1024;
        else if (key == "SwapFree:") swap_free = kb * 1024;
    }
    std::ifstream cg("/sys/fs/cgroup/memory.max");
    std::string raw_limit;
    if (cg >> raw_limit && raw_limit != "max") {
        try {
            cgroup_limit = std::stoull(raw_limit);
        } catch (const std::exception &) {
            cgroup_limit = nullptr;
        }
    }
#endif
    return {{"available_bytes", available}, {"physical_bytes", total},
            {"swap_total_bytes", swap_total}, {"swap_free_bytes", swap_free},
            {"cgroup_memory_limit_bytes", cgroup_limit}, {"source", "operating_system"}};
}

nlohmann::json storage_info(const std::filesystem::path &path) {
    constexpr std::uint64_t kLowSpaceBytes = 1024ULL * 1024ULL * 1024ULL; // 1 GiB
    std::error_code ec;
    const auto target = path.empty() ? std::filesystem::current_path(ec) : path;
    if (ec) {
        return {{"available", false}, {"capacity_bytes", nullptr}, {"free_bytes", nullptr},
                {"available_bytes", nullptr}, {"low_space_warning", false},
                {"disk_benchmark_performed", false}};
    }
    const auto sp = std::filesystem::space(target, ec);
    if (ec || sp.capacity == static_cast<std::uintmax_t>(-1)) {
        return {{"available", false}, {"capacity_bytes", nullptr}, {"free_bytes", nullptr},
                {"available_bytes", nullptr}, {"low_space_warning", false},
                {"disk_benchmark_performed", false}};
    }
    return {
        {"available", true},
        {"capacity_bytes", static_cast<std::uint64_t>(sp.capacity)},
        {"free_bytes", static_cast<std::uint64_t>(sp.free)},
        {"available_bytes", static_cast<std::uint64_t>(sp.available)},
        {"low_space_warning", static_cast<std::uint64_t>(sp.available) < kLowSpaceBytes},
        {"disk_benchmark_performed", false},
    };
}

nlohmann::json hardware_profile(const std::filesystem::path &storage_path) {
    const auto cpu = cpu_topology();
    const auto mem = system_memory();
    const auto store = storage_info(storage_path);
#if defined(_WIN32)
    constexpr const char *os_name = "Windows";
#else
    constexpr const char *os_name = "Linux";
#endif
#if defined(_M_X64) || defined(__x86_64__)
    constexpr const char *arch = "x86-64";
#else
    constexpr const char *arch = "unknown";
#endif
    const unsigned logical = cpu["startup_affinity_logical"].is_number_unsigned()
        ? cpu["startup_affinity_logical"].get<unsigned>()
        : (cpu["os_online_logical"].is_number_unsigned() ? cpu["os_online_logical"].get<unsigned>() : 0U);
    const std::uint64_t mem_bytes = mem["cgroup_memory_limit_bytes"].is_number_unsigned()
        ? mem["cgroup_memory_limit_bytes"].get<std::uint64_t>()
        : (mem["physical_bytes"].is_number_unsigned() ? mem["physical_bytes"].get<std::uint64_t>() : 0ULL);
    constexpr std::uint64_t gib = 1024ULL * 1024ULL * 1024ULL;
    const char *tier = "unknown";
    if (logical > 0 && mem_bytes > 0) {
        if (logical <= 2 || mem_bytes < 4ULL * gib) tier = "constrained_vm";
        else if (logical <= 4 || mem_bytes < 8ULL * gib) tier = "small_host";
        else if (logical <= 12 && mem_bytes < 32ULL * gib) tier = "standard_host";
        else tier = "high_capacity_host";
    }
    return {
        {"schema_version", 1},
        {"os", os_name},
        {"architecture", arch},
        {"capacity_tier", tier},
        {"cpu", cpu},
        {"memory", mem},
        {"storage", store},
        {"privacy_note", "No machine serial numbers or unique host identifiers collected."},
    };
}
} // namespace eo
