// Native C++20 Win32 external CPU-time-gated on-CPU stack sampler for Endstone Optimizer research.
// Only suspends and walks threads whose kernel+user CPU time strictly increased since the previous poll.
// Never fabricates symbol names: unresolved frames emit exact module+0xRVA.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <dbghelp.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <mmsystem.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "winmm.lib")

namespace {

uint64_t filetime_to_u64(const FILETIME &ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

std::string narrow_utf8(std::wstring_view w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::string to_lower_ascii(std::string s) {
    for (char &c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

std::string base_name(std::string_view p) {
    auto pos = p.find_last_of("\\/");
    if (pos == std::string_view::npos) return std::string(p);
    return std::string(p.substr(pos + 1));
}

bool is_wait_symbol(const std::string &name) {
    if (name.empty()) return false;
    static const char *const kPrefixes[] = {
        "NtDelayExecution",
        "ZwDelayExecution",
        "NtWaitFor",
        "ZwWaitFor",
        "NtRemoveIoCompletion",
        "ZwRemoveIoCompletion",
        "NtSignalAndWaitFor",
        "ZwSignalAndWaitFor",
        "NtUserMsgWait",
        "NtUserGetMessage",
        "SleepConditionVariable",
        "WaitForSingleObject",
        "WaitForMultipleObjects",
    };
    for (const char *pfx : kPrefixes) {
        if (name.rfind(pfx, 0) == 0) return true;
    }
    return false;
}

std::string classify_module_group(const std::string &mod_lower) {
    if (mod_lower.empty() || mod_lower == "unknown") return "unresolved_module";
    if (mod_lower == "bedrock_server.exe" || mod_lower == "bedrock_server") return "bedrock";
    if (mod_lower.find("endstone") != std::string::npos) return "endstone_runtime";
    if (mod_lower.find("optimizer") != std::string::npos) return "optimizer";
    if (mod_lower == "ntdll.dll" || mod_lower == "kernel32.dll" || mod_lower == "kernelbase.dll" ||
        mod_lower == "ucrtbase.dll" || mod_lower == "ws2_32.dll" || mod_lower == "win32u.dll" ||
        mod_lower.find("msvcp") != std::string::npos || mod_lower.find("vcruntime") != std::string::npos) {
        return "os_or_crt";
    }
    return "other_module";
}

bool is_server_thread_name(const std::string &name_lower) {
    return name_lower == "mc_server" || name_lower == "server thread" ||
           name_lower.rfind("mc_server", 0) == 0;
}

struct ModuleEntry {
    uint64_t base = 0;
    uint64_t end = 0;
    std::string name;
    std::string name_lower;
};

struct FrameInfo {
    std::string module;
    std::string module_group;
    std::string label;
    bool resolved = false;
    bool is_wait = false;
};

struct ThreadState {
    HANDLE handle = nullptr;
    uint64_t last_cycles = 0;
    uint64_t total_delta_cycles = 0;
    uint64_t last_kernel = 0;
    uint64_t last_user = 0;
    uint64_t total_delta_kernel = 0;
    uint64_t total_delta_user = 0;
    uint64_t idle_polls = 0;
    uint64_t oncpu_polls = 0;
    uint64_t samples = 0;
    bool initialized = false;
    bool is_server = false;
    std::string name;
};

struct GroupStats {
    uint64_t samples = 0;
    uint64_t oncpu_nonwait_samples = 0;
    uint64_t wait_transition_samples = 0;
    uint64_t resolved_leaf_samples = 0;
    uint64_t unresolved_leaf_samples = 0;
    uint64_t total_frames = 0;
    uint64_t resolved_frames = 0;
    uint64_t unresolved_frames = 0;
    std::unordered_map<std::string, uint64_t> leaf_module_group;
    std::unordered_map<std::string, uint64_t> leaf_counts;
    std::unordered_map<std::string, uint64_t> inclusive_counts;
    std::unordered_map<std::string, uint64_t> folded_stacks;
};

std::string query_thread_name(HANDLE hThread) {
    using GetThreadDescriptionFn = HRESULT(WINAPI *)(HANDLE, PWSTR *);
    static auto fn = reinterpret_cast<GetThreadDescriptionFn>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
    if (!fn) return {};
    PWSTR desc = nullptr;
    if (SUCCEEDED(fn(hThread, &desc)) && desc) {
        std::string out = narrow_utf8(desc);
        LocalFree(desc);
        return out;
    }
    return {};
}

std::vector<ModuleEntry> refresh_modules(HANDLE hProcess) {
    std::vector<ModuleEntry> out;
    DWORD needed = 0;
    std::vector<HMODULE> mods(256);
    if (!EnumProcessModulesEx(hProcess, mods.data(), static_cast<DWORD>(mods.size() * sizeof(HMODULE)), &needed, LIST_MODULES_ALL)) {
        return out;
    }
    if (needed > mods.size() * sizeof(HMODULE)) {
        mods.resize(needed / sizeof(HMODULE) + 16);
        if (!EnumProcessModulesEx(hProcess, mods.data(), static_cast<DWORD>(mods.size() * sizeof(HMODULE)), &needed, LIST_MODULES_ALL)) {
            return out;
        }
    }
    size_t count = needed / sizeof(HMODULE);
    out.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        MODULEINFO mi{};
        wchar_t path[MAX_PATH]{};
        if (GetModuleInformation(hProcess, mods[i], &mi, sizeof(mi)) &&
            GetModuleBaseNameW(hProcess, mods[i], path, MAX_PATH)) {
            ModuleEntry e;
            e.base = reinterpret_cast<uint64_t>(mi.lpBaseOfDll);
            e.end = e.base + mi.SizeOfImage;
            e.name = narrow_utf8(path);
            e.name_lower = to_lower_ascii(e.name);
            out.push_back(std::move(e));
        }
    }
    std::sort(out.begin(), out.end(), [](const ModuleEntry &a, const ModuleEntry &b) { return a.base < b.base; });
    return out;
}

const ModuleEntry *find_module(const std::vector<ModuleEntry> &mods, uint64_t addr) {
    auto it = std::upper_bound(mods.begin(), mods.end(), addr, [](uint64_t a, const ModuleEntry &m) { return a < m.base; });
    if (it == mods.begin()) return nullptr;
    --it;
    if (addr >= it->base && addr < it->end) return &(*it);
    return nullptr;
}

FrameInfo resolve_addr(HANDLE hProcess, const std::vector<ModuleEntry> &mods, uint64_t addr,
                       std::unordered_map<uint64_t, FrameInfo> &cache) {
    if (auto it = cache.find(addr); it != cache.end()) return it->second;

    FrameInfo info;
    const ModuleEntry *mod = find_module(mods, addr);
    if (mod) {
        info.module = mod->name;
        info.module_group = classify_module_group(mod->name_lower);
    } else {
        info.module = "unknown";
        info.module_group = "unresolved_module";
    }

    alignas(SYMBOL_INFO) char sym_buf[sizeof(SYMBOL_INFO) + MAX_SYM_NAME]{};
    auto *sym = reinterpret_cast<SYMBOL_INFO *>(sym_buf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = MAX_SYM_NAME;
    DWORD64 disp = 0;

    if (SymFromAddr(hProcess, addr, &disp, sym) && sym->NameLen > 0) {
        std::string sym_name(sym->Name, sym->NameLen);
        // Only treat symbols as truly resolved if not a generic bedrock/exported-offset guess far from start.
        const bool likely_nearest_export = (info.module_group == "bedrock" && disp > 0x4000);
        if (!likely_nearest_export) {
            info.resolved = true;
            info.is_wait = is_wait_symbol(sym_name);
            char hex[32];
            std::snprintf(hex, sizeof(hex), "+0x%llx", static_cast<unsigned long long>(disp));
            info.label = info.module + "!" + sym_name + (disp ? hex : "");
            cache.emplace(addr, info);
            return info;
        }
    }

    info.resolved = false;
    char rva[64];
    if (mod) {
        std::snprintf(rva, sizeof(rva), "+0x%llx", static_cast<unsigned long long>(addr - mod->base));
        info.label = info.module + rva;
    } else {
        std::snprintf(rva, sizeof(rva), "unknown+0x%llx", static_cast<unsigned long long>(addr));
        info.label = rva;
    }
    cache.emplace(addr, info);
    return info;
}

std::vector<std::pair<std::string, uint64_t>> top_entries(const std::unordered_map<std::string, uint64_t> &m, size_t limit) {
    std::vector<std::pair<std::string, uint64_t>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first < b.first;
    });
    if (v.size() > limit) v.resize(limit);
    return v;
}

void write_group_json(std::ostream &os, const std::string &name, const GroupStats &g, bool trailing_comma) {
    os << "    \"" << json_escape(name) << "\": {\n";
    os << "      \"samples\": " << g.samples << ",\n";
    os << "      \"confirmed_nonwait_samples\": " << g.oncpu_nonwait_samples << ",\n";
    os << "      \"captured_in_wait_samples\": " << g.wait_transition_samples << ",\n";
    os << "      \"wait_capture_bias_pct\": " << std::fixed << std::setprecision(2)
       << (g.samples ? 100.0 * static_cast<double>(g.wait_transition_samples) / static_cast<double>(g.samples) : 0.0) << ",\n";
    os << "      \"oncpu_nonwait_samples\": " << g.oncpu_nonwait_samples << ",\n";
    os << "      \"wait_transition_samples\": " << g.wait_transition_samples << ",\n";
    os << "      \"resolved_leaf_samples\": " << g.resolved_leaf_samples << ",\n";
    os << "      \"unresolved_leaf_samples\": " << g.unresolved_leaf_samples << ",\n";
    os << "      \"leaf_unresolved_pct\": " << std::fixed << std::setprecision(2)
       << (g.samples ? 100.0 * static_cast<double>(g.unresolved_leaf_samples) / static_cast<double>(g.samples) : 0.0) << ",\n";
    os << "      \"total_frames\": " << g.total_frames << ",\n";
    os << "      \"resolved_frames\": " << g.resolved_frames << ",\n";
    os << "      \"unresolved_frames\": " << g.unresolved_frames << ",\n";
    os << "      \"frame_unresolved_pct\": "
       << (g.total_frames ? 100.0 * static_cast<double>(g.unresolved_frames) / static_cast<double>(g.total_frames) : 0.0) << ",\n";

    os << "      \"leaf_module_group\": {";
    auto mg = top_entries(g.leaf_module_group, 16);
    for (size_t i = 0; i < mg.size(); ++i) {
        if (i) os << ", ";
        os << "\"" << json_escape(mg[i].first) << "\": " << mg[i].second;
    }
    os << "},\n";

    os << "      \"top_leaves\": [\n";
    auto leaves = top_entries(g.leaf_counts, 30);
    for (size_t i = 0; i < leaves.size(); ++i) {
        os << "        {\"frame\": \"" << json_escape(leaves[i].first) << "\", \"samples\": " << leaves[i].second << "}"
           << (i + 1 < leaves.size() ? "," : "") << "\n";
    }
    os << "      ],\n";

    os << "      \"top_inclusive\": [\n";
    auto incl = top_entries(g.inclusive_counts, 30);
    for (size_t i = 0; i < incl.size(); ++i) {
        os << "        {\"frame\": \"" << json_escape(incl[i].first) << "\", \"samples\": " << incl[i].second << "}"
           << (i + 1 < incl.size() ? "," : "") << "\n";
    }
    os << "      ]\n";
    os << "    }" << (trailing_comma ? "," : "") << "\n";
}

}  // namespace

int main(int argc, char **argv) {
    DWORD pid = 0;
    double duration_s = 25.0;
    int interval_ms = 2;
    std::string out_json;
    std::string out_folded;

    bool deferred_symbols = true;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "--pid" && i + 1 < argc) {
            pid = static_cast<DWORD>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--duration" && i + 1 < argc) {
            duration_s = std::strtod(argv[++i], nullptr);
        } else if (arg == "--interval-ms" && i + 1 < argc) {
            interval_ms = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--out" && i + 1 < argc) {
            out_json = argv[++i];
        } else if (arg == "--folded" && i + 1 < argc) {
            out_folded = argv[++i];
        } else if (arg == "--deferred-symbols") {
            deferred_symbols = true;
        } else if (arg == "--live-symbols") {
            deferred_symbols = false;
        }
    }

    if (pid == 0 || out_json.empty()) {
        std::fprintf(stderr, "Usage: oncpu_sampler --pid <pid> --duration <sec> --interval-ms <ms> --out <json> [--folded <txt>]\n");
        return 2;
    }

    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!hProcess) {
        std::fprintf(stderr, "OpenProcess failed for pid=%lu err=%lu\n", pid, GetLastError());
        return 1;
    }

    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS);
    BOOL sym_ok = FALSE;
    std::vector<ModuleEntry> modules;
    if (!deferred_symbols) {
        sym_ok = SymInitialize(hProcess, nullptr, TRUE);
        if (!sym_ok) {
            std::fprintf(stderr, "Warning: SymInitialize failed err=%lu; falling back to module+RVA\n", GetLastError());
        }
        modules = refresh_modules(hProcess);
    }
    struct RawSample {
        DWORD tid = 0;
        bool is_server = false;
        std::string name;
        std::vector<uint64_t> ips;
    };
    std::vector<RawSample> deferred_queue;
    if (deferred_symbols) deferred_queue.reserve(4096);
    std::unordered_map<uint64_t, FrameInfo> sym_cache;
    std::unordered_map<DWORD, ThreadState> threads;
    GroupStats server_stats, worker_stats;

    uint64_t total_polls = 0;
    uint64_t total_idle_polls = 0;
    uint64_t total_oncpu_polls = 0;
    uint64_t suspend_failures = 0;
    uint64_t context_failures = 0;
    uint64_t walk_zero_frames = 0;

    FILETIME self_c{}, self_e{}, self_k0{}, self_u0{}, self_k1{}, self_u1{};
    GetProcessTimes(GetCurrentProcess(), &self_c, &self_e, &self_k0, &self_u0);

    FILETIME tgt_c{}, tgt_e{}, tgt_k0{}, tgt_u0{}, tgt_k1{}, tgt_u1{};
    GetProcessTimes(hProcess, &tgt_c, &tgt_e, &tgt_k0, &tgt_u0);

    timeBeginPeriod(1);
    const auto start = std::chrono::steady_clock::now();
    const auto deadline = start + std::chrono::duration<double>(duration_s);
    auto next_mod_refresh = start + std::chrono::seconds(5);
    auto next_thr_refresh = start;
    constexpr int kMaxFrames = 64;
    std::vector<uint64_t> raw_ips;
    raw_ips.reserve(kMaxFrames);
    // Minimum delta cycles (~200k cycles ≈ 0.05-0.1 ms) to avoid sampling threads that just entered Wait.
    constexpr uint64_t kMinCycleDelta = 250000ULL;

    while (std::chrono::steady_clock::now() < deadline) {
        DWORD exit_code = 0;
        if (!GetExitCodeProcess(hProcess, &exit_code) || exit_code != STILL_ACTIVE) {
            break;
        }
        const auto now = std::chrono::steady_clock::now();
        if (!deferred_symbols && now >= next_mod_refresh) {
            modules = refresh_modules(hProcess);
            next_mod_refresh = now + std::chrono::seconds(5);
        }
        if (now >= next_thr_refresh) {
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snap != INVALID_HANDLE_VALUE) {
                THREADENTRY32 te{};
                te.dwSize = sizeof(te);
                if (Thread32First(snap, &te)) {
                    do {
                        if (te.th32OwnerProcessID != pid) continue;
                        const DWORD tid = te.th32ThreadID;
                        auto &st = threads[tid];
                        if (!st.handle) {
                            st.handle = OpenThread(THREAD_QUERY_INFORMATION | THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, tid);
                            if (st.handle) {
                                st.name = query_thread_name(st.handle);
                                st.is_server = is_server_thread_name(to_lower_ascii(st.name));
                            }
                        }
                    } while (Thread32Next(snap, &te));
                }
                CloseHandle(snap);
            }
            next_thr_refresh = now + std::chrono::milliseconds(500);
        }

        for (auto &[tid, st] : threads) {
            if (!st.handle) continue;
            ULONG64 cycles = 0;
            if (!QueryThreadCycleTime(st.handle, &cycles)) {
                CloseHandle(st.handle);
                st.handle = nullptr;
                continue;
            }
            FILETIME tc{}, texit{}, tk{}, tu{};
            uint64_t k = st.last_kernel, u = st.last_user;
            if (GetThreadTimes(st.handle, &tc, &texit, &tk, &tu)) {
                k = filetime_to_u64(tk);
                u = filetime_to_u64(tu);
            }
            if (!st.initialized) {
                st.initialized = true;
                st.last_cycles = cycles;
                st.last_kernel = k;
                st.last_user = u;
                continue;
            }
            const uint64_t dc = cycles >= st.last_cycles ? (cycles - st.last_cycles) : 0;
            const uint64_t dk = k >= st.last_kernel ? (k - st.last_kernel) : 0;
            const uint64_t du = u >= st.last_user ? (u - st.last_user) : 0;
            st.last_cycles = cycles;
            st.last_kernel = k;
            st.last_user = u;
            st.total_delta_cycles += dc;
            st.total_delta_kernel += dk;
            st.total_delta_user += du;
            ++total_polls;

            if (dc < kMinCycleDelta) {
                ++st.idle_polls;
                ++total_idle_polls;
                continue;
            }
            ++st.oncpu_polls;
            ++total_oncpu_polls;
            if (st.name.empty()) {
                st.name = query_thread_name(st.handle);
                st.is_server = is_server_thread_name(to_lower_ascii(st.name));
            }

            // Brief suspend strictly for active on-CPU threads; resolve symbols AFTER resume.
            raw_ips.clear();
            DWORD prev_suspend = SuspendThread(st.handle);
            if (prev_suspend == static_cast<DWORD>(-1)) {
                ++suspend_failures;
            } else {
                CONTEXT ctx{};
                ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
                if (!GetThreadContext(st.handle, &ctx)) {
                    ++context_failures;
                } else {
                    STACKFRAME64 sf{};
                    sf.AddrPC.Offset = ctx.Rip;
                    sf.AddrPC.Mode = AddrModeFlat;
                    sf.AddrFrame.Offset = ctx.Rbp;
                    sf.AddrFrame.Mode = AddrModeFlat;
                    sf.AddrStack.Offset = ctx.Rsp;
                    sf.AddrStack.Mode = AddrModeFlat;
                    for (int f = 0; f < kMaxFrames; ++f) {
                        if (sf.AddrPC.Offset == 0) break;
                        raw_ips.push_back(sf.AddrPC.Offset);
                        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, hProcess, st.handle, &sf, &ctx,
                                         nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) {
                            break;
                        }
                    }
                }
                ResumeThread(st.handle);
            }

            if (raw_ips.empty()) {
                ++walk_zero_frames;
            } else if (deferred_symbols) {
                ++st.samples;
                deferred_queue.push_back(RawSample{tid, st.is_server, st.name, raw_ips});
            } else {
                ++st.samples;
                GroupStats &g = st.is_server ? server_stats : worker_stats;
                ++g.samples;

                std::vector<FrameInfo> frames;
                frames.reserve(raw_ips.size());
                for (uint64_t ip : raw_ips) {
                    frames.push_back(resolve_addr(hProcess, modules, ip, sym_cache));
                }

                const FrameInfo &leaf = frames.front();
                g.leaf_module_group[leaf.module_group] += 1;
                g.leaf_counts[leaf.label] += 1;
                if (leaf.is_wait) {
                    ++g.wait_transition_samples;
                } else {
                    ++g.oncpu_nonwait_samples;
                }
                if (leaf.resolved) {
                    ++g.resolved_leaf_samples;
                } else {
                    ++g.unresolved_leaf_samples;
                }

                std::unordered_map<std::string, bool> seen_in_stack;
                std::string folded;
                folded.reserve(256);
                folded += st.is_server ? "MC_SERVER" : (st.name.empty() ? "worker_" + std::to_string(tid) : st.name);
                for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
                    ++g.total_frames;
                    if (it->resolved) ++g.resolved_frames;
                    else ++g.unresolved_frames;
                    if (!seen_in_stack.contains(it->label)) {
                        seen_in_stack[it->label] = true;
                        g.inclusive_counts[it->label] += 1;
                    }
                    folded += ';';
                    folded += it->label;
                }
                g.folded_stacks[folded] += 1;
            }
        }
        Sleep(static_cast<DWORD>(interval_ms));
    }
    timeEndPeriod(1);
    const double elapsed_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    GetProcessTimes(GetCurrentProcess(), &self_c, &self_e, &self_k1, &self_u1);
    GetProcessTimes(hProcess, &tgt_c, &tgt_e, &tgt_k1, &tgt_u1);
    if (deferred_symbols) {
        modules = refresh_modules(hProcess);
        sym_ok = SymInitialize(hProcess, nullptr, TRUE);
        for (const auto &rs : deferred_queue) {
            GroupStats &g = rs.is_server ? server_stats : worker_stats;
            ++g.samples;
            std::vector<FrameInfo> frames;
            frames.reserve(rs.ips.size());
            for (uint64_t ip : rs.ips) {
                frames.push_back(resolve_addr(hProcess, modules, ip, sym_cache));
            }
            const FrameInfo &leaf = frames.front();
            g.leaf_module_group[leaf.module_group] += 1;
            g.leaf_counts[leaf.label] += 1;
            if (leaf.is_wait) ++g.wait_transition_samples;
            else ++g.oncpu_nonwait_samples;
            if (leaf.resolved) ++g.resolved_leaf_samples;
            else ++g.unresolved_leaf_samples;

            std::unordered_map<std::string, bool> seen_in_stack;
            std::string folded;
            folded.reserve(256);
            folded += rs.is_server ? "MC_SERVER" : (rs.name.empty() ? "worker_" + std::to_string(rs.tid) : rs.name);
            for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
                ++g.total_frames;
                if (it->resolved) ++g.resolved_frames;
                else ++g.unresolved_frames;
                if (!seen_in_stack.contains(it->label)) {
                    seen_in_stack[it->label] = true;
                    g.inclusive_counts[it->label] += 1;
                }
                folded += ';';
                folded += it->label;
            }
            g.folded_stacks[folded] += 1;
        }
    }
    for (auto &[tid, st] : threads) {
        if (st.handle) {
            CloseHandle(st.handle);
            st.handle = nullptr;
        }
    }

    const double self_cpu_ms = static_cast<double>((filetime_to_u64(self_k1) - filetime_to_u64(self_k0)) +
                                                   (filetime_to_u64(self_u1) - filetime_to_u64(self_u0))) / 10000.0;
    const double tgt_kernel_ms = static_cast<double>(filetime_to_u64(tgt_k1) - filetime_to_u64(tgt_k0)) / 10000.0;
    const double tgt_user_ms = static_cast<double>(filetime_to_u64(tgt_u1) - filetime_to_u64(tgt_u0)) / 10000.0;

    if (sym_ok) SymCleanup(hProcess);
    CloseHandle(hProcess);

    std::filesystem::create_directories(std::filesystem::path(out_json).parent_path());
    std::ofstream js(out_json, std::ios::binary);
    js << "{\n";
    js << "  \"pid\": " << pid << ",\n";
    js << "  \"elapsed_s\": " << std::fixed << std::setprecision(3) << elapsed_s << ",\n";
    js << "  \"interval_ms\": " << interval_ms << ",\n";
    js << "  \"sampling_method\": \"" << (deferred_symbols ? "cycle_gated_deferred_symbols" : "cycle_gated_live_symbols") << "\",\n";
    js << "  \"bias_note\": \"A thread that accumulated CPU cycles before suspension may already have entered wait when its stack is captured; cycle-gated samples are split into confirmed_nonwait_samples vs. captured_in_wait_samples.\",\n";
    js << "  \"sym_initialized\": " << (sym_ok ? "true" : "false") << ",\n";
    js << "  \"total_polls\": " << total_polls << ",\n";
    js << "  \"idle_polls_skipped\": " << total_idle_polls << ",\n";
    js << "  \"oncpu_polls\": " << total_oncpu_polls << ",\n";
    js << "  \"suspend_failures\": " << suspend_failures << ",\n";
    js << "  \"context_failures\": " << context_failures << ",\n";
    js << "  \"walk_zero_frames\": " << walk_zero_frames << ",\n";
    js << "  \"profiler_self_cpu_ms\": " << std::setprecision(2) << self_cpu_ms << ",\n";
    js << "  \"target_kernel_cpu_ms\": " << tgt_kernel_ms << ",\n";
    js << "  \"target_user_cpu_ms\": " << tgt_user_ms << ",\n";
    js << "  \"target_total_cpu_pct_one_core\": " << (elapsed_s > 0 ? 100.0 * (tgt_kernel_ms + tgt_user_ms) / (elapsed_s * 1000.0) : 0.0) << ",\n";
    js << "  \"groups\": {\n";
    write_group_json(js, "server_thread", server_stats, true);
    write_group_json(js, "other_threads", worker_stats, false);
    js << "  },\n";
    js << "  \"threads\": [\n";
    std::vector<std::pair<DWORD, ThreadState>> sorted_t(threads.begin(), threads.end());
    std::sort(sorted_t.begin(), sorted_t.end(), [](const auto &a, const auto &b) {
        return (a.second.total_delta_kernel + a.second.total_delta_user) >
               (b.second.total_delta_kernel + b.second.total_delta_user);
    });
    for (size_t i = 0; i < sorted_t.size(); ++i) {
        const auto &[tid, st] = sorted_t[i];
        js << "    {\"tid\": " << tid
           << ", \"name\": \"" << json_escape(st.name)
           << "\", \"is_server\": " << (st.is_server ? "true" : "false")
           << ", \"kernel_ms\": " << std::setprecision(2) << (static_cast<double>(st.total_delta_kernel) / 10000.0)
           << ", \"user_ms\": " << (static_cast<double>(st.total_delta_user) / 10000.0)
           << ", \"idle_polls\": " << st.idle_polls
           << ", \"oncpu_polls\": " << st.oncpu_polls
           << ", \"samples\": " << st.samples << "}"
           << (i + 1 < sorted_t.size() ? "," : "") << "\n";
    }
    js << "  ]\n";
    js << "}\n";

    if (!out_folded.empty()) {
        std::filesystem::create_directories(std::filesystem::path(out_folded).parent_path());
        std::ofstream fl(out_folded, std::ios::binary);
        for (const auto &[stack, count] : server_stats.folded_stacks) {
            fl << stack << " " << count << "\n";
        }
        for (const auto &[stack, count] : worker_stats.folded_stacks) {
            fl << stack << " " << count << "\n";
        }
    }

    std::fprintf(stderr,
        "ONCPU_OK pid=%lu elapsed=%.2fs polls=%llu idle_skipped=%llu oncpu=%llu "
        "server_samples=%llu worker_samples=%llu self_cpu_ms=%.1f tgt_cpu=%.1f%% "
        "suspend_fail=%llu walk_zero=%llu\n",
        pid, elapsed_s,
        static_cast<unsigned long long>(total_polls),
        static_cast<unsigned long long>(total_idle_polls),
        static_cast<unsigned long long>(total_oncpu_polls),
        static_cast<unsigned long long>(server_stats.samples),
        static_cast<unsigned long long>(worker_stats.samples),
        self_cpu_ms,
        elapsed_s > 0 ? 100.0 * (tgt_kernel_ms + tgt_user_ms) / (elapsed_s * 1000.0) : 0.0,
        static_cast<unsigned long long>(suspend_failures),
        static_cast<unsigned long long>(walk_zero_frames));
    return 0;
}
