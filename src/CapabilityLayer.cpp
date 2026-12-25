#include "optimizer/CapabilityLayer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <limits.h>
#include <link.h>
#include <unistd.h>
#endif

namespace eo {
namespace {

constexpr std::array<std::uint32_t, 64> kSha256K = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
};

inline std::uint32_t rotr(std::uint32_t x, unsigned n) {
    return (x >> n) | (x << (32U - n));
}

class Sha256 {
public:
    void update(const std::uint8_t *data, std::size_t len) {
        total_bits_ += static_cast<std::uint64_t>(len) * 8ULL;
        while (len > 0) {
            const std::size_t take = std::min(len, 64U - buf_len_);
            std::memcpy(buf_.data() + buf_len_, data, take);
            buf_len_ += take;
            data += take;
            len -= take;
            if (buf_len_ == 64U) {
                compress(buf_.data());
                buf_len_ = 0;
            }
        }
    }

    std::string finalize_hex() {
        buf_[buf_len_++] = 0x80U;
        if (buf_len_ > 56U) {
            while (buf_len_ < 64U) buf_[buf_len_++] = 0;
            compress(buf_.data());
            buf_len_ = 0;
        }
        while (buf_len_ < 56U) buf_[buf_len_++] = 0;
        for (int i = 7; i >= 0; --i) {
            buf_[buf_len_++] = static_cast<std::uint8_t>((total_bits_ >> (i * 8)) & 0xFFU);
        }
        compress(buf_.data());
        std::ostringstream os;
        os << std::hex << std::setfill('0');
        for (std::uint32_t word : state_) os << std::setw(8) << word;
        return os.str();
    }

private:
    void compress(const std::uint8_t block[64]) {
        std::uint32_t w[64]{};
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) |
                   (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) |
                   static_cast<std::uint32_t>(block[i * 4 + 3]);
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        std::uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t t1 = h + s1 + ch + kSha256K[i] + w[i];
            const std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = s0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
        state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
    }

    std::array<std::uint32_t, 8> state_ = {
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
    };
    std::array<std::uint8_t, 64> buf_{};
    std::size_t buf_len_ = 0;
    std::uint64_t total_bits_ = 0;
};

struct PinnedRuntime {
    const char *label;
    const char *endstone;
    const char *bds_sha256;
    bool windows_x64;
};

constexpr PinnedRuntime kPinnedRuntimes[] = {
    {"Endstone 0.11.18 / BDS 1.26.71.1 (Win64 build 54583804)", "0.11.18",
     "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0", true},
    {"Endstone 0.11.18 / BDS 1.26.71.1 (Linux x86-64 build 54583820)", "0.11.18",
     "e8acca93e468e523677c2958c9c93c1aab8e26e85c38a7cced9aa1c85514c765", false},
    {"Endstone 0.11.17 / BDS 1.26.70.3 (Win64 build 53798458)", "0.11.17",
     "d3a63550e2a8c414941cfed0db71460ecf02b5abb62ce63d65eb9a44b6f684dd", true},
    {"Endstone 0.11.17 / BDS 1.26.70.3 (Linux x86-64 build 53798479)", "0.11.17",
     "99974bcda94f033a3b715e159a2b6b55da684a9fbe2eb9dfec1d4506f5ed46d7", false},
};

bool equals_ignore_case(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

std::optional<std::filesystem::path> current_executable_path() {
#ifdef _WIN32
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0 || n >= buf.size()) return std::nullopt;
    buf.resize(n);
    return std::filesystem::path(buf);
#else
    char buf[PATH_MAX]{};
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return std::nullopt;
    buf[n] = '\0';
    return std::filesystem::path(buf);
#endif
}

std::optional<std::filesystem::path> loaded_endstone_runtime_path() {
#ifdef _WIN32
    HMODULE mod = GetModuleHandleW(L"endstone_runtime.dll");
    if (!mod) return std::nullopt;
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0 || n >= buf.size()) return std::nullopt;
    buf.resize(n);
    return std::filesystem::path(buf);
#elif defined(__linux__)
    std::optional<std::filesystem::path> found;
    auto cb = [](struct dl_phdr_info *info, size_t, void *data) -> int {
        if (!info || !info->dlpi_name || info->dlpi_name[0] == '\0') return 0;
        std::string_view name(info->dlpi_name);
        if (name.find("endstone_runtime") != std::string_view::npos ||
            name.find("libendstone") != std::string_view::npos) {
            *static_cast<std::optional<std::filesystem::path> *>(data) = std::filesystem::path(info->dlpi_name);
            return 1;
        }
        return 0;
    };
    dl_iterate_phdr(cb, &found);
    return found;
#else
    return std::nullopt;
#endif
}

} // namespace

std::string_view name(CapabilityState state) {
    switch (state) {
        case CapabilityState::Supported: return "supported";
        case CapabilityState::Experimental: return "experimental";
        case CapabilityState::Unavailable: return "unavailable";
    }
    return "unavailable";
}

std::string_view name(ExtensionRejectReason reason) {
    switch (reason) {
        case ExtensionRejectReason::None: return "none";
        case ExtensionRejectReason::NullDescriptor: return "null_descriptor";
        case ExtensionRejectReason::AbiMismatch: return "abi_mismatch";
        case ExtensionRejectReason::OptInRequired: return "opt_in_required";
        case ExtensionRejectReason::UnverifiedHostBinary: return "unverified_host_binary";
        case ExtensionRejectReason::EndstoneVersionMismatch: return "endstone_version_mismatch";
        case ExtensionRejectReason::BdsDigestMismatch: return "bds_digest_mismatch";
        case ExtensionRejectReason::RuntimeModuleMismatch: return "runtime_module_mismatch";
        case ExtensionRejectReason::AlreadyRegistered: return "already_registered";
        case ExtensionRejectReason::InitFailed: return "init_failed";
    }
    return "unknown";
}

std::string sha256_hex(std::string_view bytes) {
    Sha256 hasher;
    hasher.update(reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size());
    return hasher.finalize_hex();
}

std::optional<std::string> sha256_file_hex(const std::filesystem::path &path, std::uint64_t max_bytes) {
    std::error_code ec;
    const auto fsize = std::filesystem::file_size(path, ec);
    if (ec || fsize == 0 || fsize > max_bytes) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    Sha256 hasher;
    std::array<char, 65536> buf{};
    std::uint64_t read_total = 0;
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const auto got = static_cast<std::size_t>(in.gcount());
        if (got == 0) break;
        read_total += got;
        if (read_total > max_bytes) return std::nullopt;
        hasher.update(reinterpret_cast<const std::uint8_t *>(buf.data()), got);
    }
    if (!in.eof() && in.fail()) return std::nullopt;
    return hasher.finalize_hex();
}

RuntimeFingerprint host_executable_fingerprint() {
    static const auto fingerprint = [] {
        RuntimeFingerprint fp;
#if defined(_M_X64) || defined(__x86_64__)
        if (const auto path = current_executable_path()) {
            fp.executable_basename = path->filename().string();
#ifdef __linux__
            fp.executable_sha256 = sha256_file_hex("/proc/self/exe");
#else
            fp.executable_sha256 = sha256_file_hex(*path);
#endif
        }
        if (const auto rt_path = loaded_endstone_runtime_path()) {
            fp.runtime_module_basename = rt_path->filename().string();
            fp.runtime_module_sha256 = sha256_file_hex(*rt_path, 128ULL * 1024ULL * 1024ULL);
        }
#endif
        return fp;
    }();
    return fingerprint;
}

RuntimeFingerprint verify_runtime_fingerprint(const RuntimeFingerprint &host,
                                              std::string_view endstone_version,
                                              std::string_view bedrock_version,
                                              std::string_view api_version,
                                              bool windows_x64) {
    RuntimeFingerprint fp = host;
    fp.endstone_version = std::string(endstone_version);
    fp.bedrock_version = std::string(bedrock_version);
    fp.api_version = std::string(api_version);
    fp.windows_x64 = windows_x64;
    fp.pinned_match = false;
    fp.matched_profile.clear();

    if (!fp.executable_sha256 || fp.executable_sha256->empty()) {
        fp.verification_note = "Host executable SHA-256 unavailable; native extensions fail closed.";
        return fp;
    }
    const bool known_version = runtime_support(endstone_version, bedrock_version, api_version, windows_x64)
                                   != Support::Unsupported
                               && !endstone_version.empty() && !bedrock_version.empty() && !api_version.empty();
    const bool exact_version = api_version == "0.11"
                               && ((endstone_version == "0.11.18" && bedrock_version == "1.26.71.1")
                                   || (endstone_version == "0.11.17" && bedrock_version == "1.26.70.3"));
    if (!known_version && !exact_version) {
        fp.verification_note = "Reported Bedrock or SDK API version does not match the pinned runtime.";
        return fp;
    }
    for (const auto &pinned : kPinnedRuntimes) {
        if (pinned.windows_x64 == windows_x64 &&
            endstone_version == pinned.endstone &&
            equals_ignore_case(*fp.executable_sha256, pinned.bds_sha256)) {
            fp.pinned_match = true;
            fp.matched_profile = pinned.label;
            fp.verification_note = "Host executable matches pinned verified BDS fingerprint.";
            return fp;
        }
    }
    fp.verification_note = "Host executable SHA-256 does not match any pinned verified BDS build; native extensions fail closed.";
    return fp;
}

std::vector<CapabilityEntry> evaluate_capabilities(const RuntimeFingerprint &fp,
                                                   std::uint64_t active_extension_mask) {
    const auto has = [&](ExtensionCapabilityBit bit) {
        return (active_extension_mask & static_cast<std::uint64_t>(bit)) != 0;
    };
    const bool has_hash = fp.executable_sha256.has_value() && !fp.executable_sha256->empty();
    const bool obs_active = has(ExtensionCapabilityBit::StartupInstrumentation);
    return {
        {"runtime_fingerprint", "runtime", "fips_180_4_sha256_async", "native_extensions_fail_closed",
         has_hash ? CapabilityState::Supported : CapabilityState::Unavailable,
         has_hash, true, true, true, true, has_hash, false,
         fp.verification_note.empty() ? "Asynchronous host executable SHA-256 fingerprint." : fp.verification_note},
        {"telemetry_sampling", "telemetry", "public_endstone_sdk", "report_unavailable",
         CapabilityState::Supported, true, true, true, true, true, true, false,
         "Verified public Endstone SDK TPS/MSPT/resource sampling."},
        {"native_diagnostics_collector", "diagnostics", "os_process_apis", "omit_unavailable_fields",
         CapabilityState::Supported, true, true, true, true, true, true, false,
         "OS-reported process CPU, memory, and thread count collector with source tags."},
        {"optimizer_internal_multicore", "execution", "std_thread_bounded_pool", "synchronous_fallback",
         CapabilityState::Supported, true, true, true, true, true, true, false,
         "Bounded worker pool for Optimizer-owned immutable data ONLY (NOT Bedrock engine multithreading)."},
        {"offline_chunk_planner", "tooling", "pure_cpp20", "unavailable",
         CapabilityState::Supported, true, true, true, true, true, true, false,
         "Deterministic exact-count and square/circular coordinate planner (no live world writes)."},
        {"offline_dependency_audit", "tooling", "bounded_filesystem_json", "mark_inconclusive",
         CapabilityState::Supported, true, true, true, true, true, true, false,
         "Read-only manifest dependency and cycle checker for selected pack folders."},
        {"startup_lifecycle_trace", "observer", "opt_in_extension_registry", "disabled_no_overhead",
         obs_active ? CapabilityState::Experimental : CapabilityState::Unavailable,
         obs_active, obs_active, true, true, false, obs_active, true,
         obs_active
             ? "Opt-in eo_native_boundary_observer active (boundary counters only; NOT engine acceleration)."
             : "Opt-in eo_native_boundary_observer implemented but disabled by default (requires pinned host + explicit opt-in)."},
        {"engine_acceleration_hooks", "engine", "gate_a_unverified", "stock_endstone_execution",
         has(ExtensionCapabilityBit::EngineAcceleration) ? CapabilityState::Experimental : CapabilityState::Unavailable,
         false, false, false, false, false, has(ExtensionCapabilityBit::EngineAcceleration), true,
         "Gate A outcome: Unsupported. Stock Endstone 0.11.18 already ships key #blameMojang hooks; no safe third-party BDS gain verified."},
        {"chunk_generation_lifecycle", "chunks", "upstream_pr_527_open", "chunkize_world_preparation",
         has(ExtensionCapabilityBit::ChunkGenerationLifecycle) ? CapabilityState::Experimental : CapabilityState::Unavailable,
         false, false, false, false, false, has(ExtensionCapabilityBit::ChunkGenerationLifecycle), true,
         "Requires upstream generation-completion and thread-safe scheduling contract (PR #527 still open, Gate B open)."},
        {"chunk_storage_completion", "chunks", "upstream_storage_fence", "report_null_durability",
         has(ExtensionCapabilityBit::ChunkStorageCompletion) ? CapabilityState::Experimental : CapabilityState::Unavailable,
         false, false, false, false, false, has(ExtensionCapabilityBit::ChunkStorageCompletion), true,
         "Requires upstream durable-save fence beyond saveLiveChunk / ILevel::save submission (Gate B open)."},
        {"terrain_origin_witness", "chunks", "symbol_manifest_check", "report_null_origin",
         has(ExtensionCapabilityBit::TerrainOriginWitness) ? CapabilityState::Experimental : CapabilityState::Unavailable,
         false, false, false, false, false, has(ExtensionCapabilityBit::TerrainOriginWitness), true,
         "Endstone 0.11.18 symbol manifests lack DBChunkStorage/loadChunk/createNewChunk origin bindings (Gate B open)."},
        {"non_ticking_chunk_residency", "chunks", "upstream_lease_contract", "unavailable",
         has(ExtensionCapabilityBit::NonTickingResidency) ? CapabilityState::Experimental : CapabilityState::Unavailable,
         false, false, false, false, false, has(ExtensionCapabilityBit::NonTickingResidency), true,
         "Requires supported non-ticking residency lease and retained-byte accounting contract."},
    };
}

nlohmann::json capability_layer_json(const RuntimeFingerprint &fp,
                                     const std::vector<CapabilityEntry> &caps,
                                     std::uint64_t active_extension_mask) {
    nlohmann::json cap_list = nlohmann::json::array();
    for (const auto &c : caps) {
        cap_list.push_back({
            {"id", c.id},
            {"category", c.category},
            {"detection_method", c.detection_method},
            {"fallback_behavior", c.fallback_behavior},
            {"state", name(c.state)},
            {"detected", c.detected},
            {"supported", c.supported},
            {"implemented", c.implemented},
            {"tested", c.tested},
            {"validated", c.validated},
            {"enabled", c.enabled},
            {"requires_extension", c.requires_extension},
            {"reason", c.reason},
        });
    }
    return {
        {"extension_abi_version", kExtensionAbiVersion},
        {"executable_basename", fp.executable_basename},
        {"executable_sha256", fp.executable_sha256 ? nlohmann::json(*fp.executable_sha256) : nlohmann::json(nullptr)},
        {"runtime_module_basename", fp.runtime_module_basename.empty() ? nlohmann::json(nullptr) : nlohmann::json(fp.runtime_module_basename)},
        {"runtime_module_sha256", fp.runtime_module_sha256 ? nlohmann::json(*fp.runtime_module_sha256) : nlohmann::json(nullptr)},
        {"pinned_match", fp.pinned_match},
        {"matched_profile", fp.matched_profile.empty() ? nlohmann::json(nullptr) : nlohmann::json(fp.matched_profile)},
        {"verification_note", fp.verification_note},
        {"active_extension_capabilities_mask", active_extension_mask},
        {"capabilities", std::move(cap_list)},
    };
}

ExtensionRegistry::~ExtensionRegistry() {
    shutdown_all();
}

ExtensionRejectReason ExtensionRegistry::try_register(const EngineExtensionInterface *ext,
                                                      const RuntimeFingerprint &host,
                                                      bool explicit_opt_in) {
    std::lock_guard lock(mutex_);
    auto reject = [&](ExtensionRejectReason reason) {
        last_reject_ = reason;
        return reason;
    };
    if (active_ != nullptr) return reject(ExtensionRejectReason::AlreadyRegistered);
    if (!ext || !ext->id || !ext->version || !ext->required_endstone || !ext->required_bds_sha256 || !ext->init || !ext->shutdown) {
        return reject(ExtensionRejectReason::NullDescriptor);
    }
    if (ext->abi_version != kExtensionAbiVersion) return reject(ExtensionRejectReason::AbiMismatch);
    if (!explicit_opt_in) return reject(ExtensionRejectReason::OptInRequired);
    if (!host.pinned_match || !verify_runtime_fingerprint(host, host.endstone_version, host.bedrock_version,
                                                          host.api_version, host.windows_x64).pinned_match) {
        return reject(ExtensionRejectReason::UnverifiedHostBinary);
    }
    if (host.endstone_version != ext->required_endstone) return reject(ExtensionRejectReason::EndstoneVersionMismatch);
    if (!equals_ignore_case(*host.executable_sha256, ext->required_bds_sha256)) {
        return reject(ExtensionRejectReason::BdsDigestMismatch);
    }
    if (ext->required_runtime_sha256 != nullptr) {
        if (!host.runtime_module_sha256 ||
            !equals_ignore_case(*host.runtime_module_sha256, ext->required_runtime_sha256)) {
            return reject(ExtensionRejectReason::RuntimeModuleMismatch);
        }
    }
    if (!ext->init(host)) return reject(ExtensionRejectReason::InitFailed);
    active_ = ext;
    initialized_ = true;
    last_reject_ = ExtensionRejectReason::None;
    return ExtensionRejectReason::None;
}

void ExtensionRegistry::shutdown_all() {
    const EngineExtensionInterface *to_shutdown = nullptr;
    {
        std::lock_guard lock(mutex_);
        if (active_ && initialized_) {
            to_shutdown = active_;
        }
        active_ = nullptr;
        initialized_ = false;
    }
    if (to_shutdown && to_shutdown->shutdown) {
        to_shutdown->shutdown();
    }
}

bool ExtensionRegistry::has_active() const {
    std::lock_guard lock(mutex_);
    return active_ != nullptr && initialized_;
}

std::uint64_t ExtensionRegistry::active_capabilities() const {
    std::lock_guard lock(mutex_);
    return (active_ && initialized_) ? active_->capabilities_mask : 0ULL;
}

nlohmann::json ExtensionRegistry::status() const {
    std::lock_guard lock(mutex_);
    nlohmann::json out = {
        {"abi_version", kExtensionAbiVersion},
        {"active", active_ != nullptr && initialized_},
        {"last_reject_reason", name(last_reject_)},
        {"capabilities_mask", (active_ && initialized_) ? active_->capabilities_mask : 0ULL},
    };
    if (active_ && initialized_) {
        out["extension_id"] = active_->id;
        out["extension_version"] = active_->version;
        if (active_->status_json) {
            out["extension_status"] = active_->status_json();
        }
    }
    return out;
}

} // namespace eo
