#include "optimizer/WorldPreparation.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {
constexpr int kCrashExitCode = 137;
const std::string kPlanHash(64, 'c');

void check(bool ok, const char *msg) {
    if (!ok) throw std::runtime_error(msg);
}

eo::ProgressRecord make_record(std::uint64_t completed_cells) {
    eo::ProgressRecord r;
    r.plan_hash = kPlanHash;
    r.world = "crash-world";
    r.seed = 987654321;
    r.dimension = eo::PrepDimension::Overworld;
    r.state = eo::PrepState::Running;
    r.persistence_stage = eo::PersistenceStage::SaveRequested;
    r.total_cells = 100;
    r.completed_cells = completed_cells;
    r.watermark_index = completed_cells;
    r.completed_chunks = completed_cells * 16;
    r.total_chunks = 1600;
    return r;
}

int run_child(const std::string &exe, const std::string &mode, const fs::path &dir) {
#ifdef _WIN32
    std::string cmd = "\"" + exe + "\" \"" + mode + "\" \"" + dir.string() + "\"";
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        throw std::runtime_error("CreateProcessA failed");
    }
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
#else
    const pid_t pid = ::fork();
    if (pid < 0) throw std::runtime_error("fork failed");
    if (pid == 0) {
        const std::string dir_s = dir.string();
        char *args[] = {const_cast<char *>(exe.c_str()),
                        const_cast<char *>(mode.c_str()),
                        const_cast<char *>(dir_s.c_str()),
                        nullptr};
        ::execv(exe.c_str(), args);
        std::_Exit(127);
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) throw std::runtime_error("waitpid failed");
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

int child_main(const std::string &mode, const fs::path &dir) {
    const auto target = dir / "world-preparation-progress.json";
    const auto tmp = fs::path(target.string() + ".eo.tmp");
    if (mode == "crash-truncated-tmp") {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << "{\"schema_version\": 1, \"world\": \"trunc";
        out.flush();
        std::_Exit(kCrashExitCode);
    }
    if (mode == "crash-valid-tmp-before-replace") {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << make_record(25).to_json().dump(2);
        out.flush();
        std::_Exit(kCrashExitCode);
    }
    if (mode == "crash-after-replace") {
        eo::AtomicProgressStore store(target);
        store.save(make_record(42));
        std::_Exit(kCrashExitCode);
    }
    return 2;
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 3) {
            return child_main(argv[1], fs::path(argv[2]));
        }
        const std::string exe = argv[0];
        const auto root = fs::temp_directory_path() / "eo_stage7_crash_recovery";
        fs::remove_all(root);
        fs::create_directories(root);
        const auto target = root / "world-preparation-progress.json";
        eo::AtomicProgressStore store(target);

        // Baseline valid record on disk.
        store.save(make_record(10));

        // 1. Abrupt exit after writing truncated .eo.tmp -> prior valid state (10) survives.
        check(run_child(exe, "crash-truncated-tmp", root) == kCrashExitCode,
              "Child exited abruptly at truncated tmp crash point");
        auto rec1 = store.evaluate_recovery("crash-world", 987654321, true, kPlanHash, eo::PrepDimension::Overworld);
        check(rec1.state == eo::RecoveryState::SafeToResume && rec1.record && rec1.record->completed_cells == 10,
              "Prior valid record survives truncated .eo.tmp crash");

        // 2. Abrupt exit after writing valid .eo.tmp before replace -> prior valid state (10) survives.
        check(run_child(exe, "crash-valid-tmp-before-replace", root) == kCrashExitCode,
              "Child exited abruptly before atomic replace");
        auto rec2 = store.evaluate_recovery("crash-world", 987654321, true, kPlanHash, eo::PrepDimension::Overworld);
        check(rec2.state == eo::RecoveryState::SafeToResume && rec2.record && rec2.record->completed_cells == 10,
              "Prior valid record survives unapplied valid .eo.tmp crash");

        // 3. Abrupt exit immediately after atomic replace -> new state (42) recovered cleanly.
        check(run_child(exe, "crash-after-replace", root) == kCrashExitCode,
              "Child exited abruptly after atomic replace");
        auto rec3 = store.evaluate_recovery("crash-world", 987654321, true, kPlanHash, eo::PrepDimension::Overworld);
        check(rec3.state == eo::RecoveryState::SafeToResume && rec3.record && rec3.record->completed_cells == 42,
              "New valid record recovered after abrupt exit post-replace");

        // 4. Corrupted target file -> CorruptedProgress (never silently resumed).
        {
            std::ofstream bad(target, std::ios::binary | std::ios::trunc);
            bad << "{corrupt";
        }
        auto rec4 = store.evaluate_recovery("crash-world", 987654321, true, kPlanHash, eo::PrepDimension::Overworld);
        check(rec4.state == eo::RecoveryState::CorruptedProgress,
              "Corrupted target file classified as CorruptedProgress");

        fs::remove_all(root);
        std::cout << "optimizer-crash-recovery: all 4 crash-point scenarios passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
