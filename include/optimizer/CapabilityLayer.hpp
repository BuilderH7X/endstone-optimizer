#pragma once

#include "optimizer/Core.hpp"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace eo {

inline constexpr std::uint32_t kExtensionAbiVersion = 1;

enum class CapabilityState : std::uint8_t {
    Supported,
    Experimental,
    Unavailable,
};
std::string_view name(CapabilityState state);

enum class ExtensionCapabilityBit : std::uint64_t {
    None = 0,
    EngineAcceleration = 1ULL << 0,
    ChunkGenerationLifecycle = 1ULL << 1,
    ChunkStorageCompletion = 1ULL << 2,
    TerrainOriginWitness = 1ULL << 3,
    NonTickingResidency = 1ULL << 4,
    StartupInstrumentation = 1ULL << 5,
};

enum class ExtensionRejectReason : std::uint8_t {
    None,
    NullDescriptor,
    AbiMismatch,
    OptInRequired,
    UnverifiedHostBinary,
    EndstoneVersionMismatch,
    BdsDigestMismatch,
    RuntimeModuleMismatch,
    AlreadyRegistered,
    InitFailed,
};
std::string_view name(ExtensionRejectReason reason);

struct RuntimeFingerprint {
    std::string executable_basename;
    std::optional<std::string> executable_sha256;
    std::string runtime_module_basename;
    std::optional<std::string> runtime_module_sha256;
    std::string endstone_version;
    std::string bedrock_version;
    std::string api_version;
    bool windows_x64 = false;
    bool pinned_match = false;
    std::string matched_profile;
    std::string verification_note;
};

struct CapabilityEntry {
    std::string id;
    std::string category = "core";
    std::string detection_method = "public_api";
    std::string fallback_behavior = "disable_dependent_feature";
    CapabilityState state = CapabilityState::Unavailable;
    bool detected = false;
    bool supported = false;
    bool implemented = false;
    bool tested = false;
    bool validated = false;
    bool enabled = false;
    bool requires_extension = false;
    std::string reason;
};

// Pure C++20 FIPS 180-4 SHA-256 helpers (no OpenSSL/platform crypto dependency).
std::string sha256_hex(std::string_view bytes);
std::optional<std::string> sha256_file_hex(const std::filesystem::path &path,
                                           std::uint64_t max_bytes = 512ULL * 1024ULL * 1024ULL);

RuntimeFingerprint host_executable_fingerprint();
RuntimeFingerprint verify_runtime_fingerprint(const RuntimeFingerprint &host,
                                              std::string_view endstone_version,
                                              std::string_view bedrock_version,
                                              std::string_view api_version,
                                              bool windows_x64);

std::vector<CapabilityEntry> evaluate_capabilities(const RuntimeFingerprint &fp,
                                                   std::uint64_t active_extension_mask = 0);
nlohmann::json capability_layer_json(const RuntimeFingerprint &fp,
                                     const std::vector<CapabilityEntry> &caps,
                                     std::uint64_t active_extension_mask = 0);

// Optional fail-closed native engine extension ABI contract.
// Standard Endstone Optimizer operates fully without any registered extension.
struct EngineExtensionInterface {
    std::uint32_t abi_version = kExtensionAbiVersion;
    const char *id = nullptr;
    const char *version = nullptr;
    const char *required_endstone = nullptr;
    const char *required_bds_sha256 = nullptr;
    const char *required_runtime_sha256 = nullptr; // Optional; when non-null, host runtime module SHA-256 must match.
    std::uint64_t capabilities_mask = 0;
    bool (*init)(const RuntimeFingerprint &host) = nullptr;
    void (*shutdown)() = nullptr;
    std::string (*status_json)() = nullptr;
};

class ExtensionRegistry {
public:
    ExtensionRegistry() = default;
    ExtensionRegistry(const ExtensionRegistry &) = delete;
    ExtensionRegistry &operator=(const ExtensionRegistry &) = delete;
    ~ExtensionRegistry();

    // Lifecycle methods run on the owning server thread. The descriptor and its callbacks must
    // outlive registration, including shutdown. Callbacks must not re-enter this registry.
    ExtensionRejectReason try_register(const EngineExtensionInterface *ext,
                                       const RuntimeFingerprint &host,
                                       bool explicit_opt_in);
    void shutdown_all();
    bool has_active() const;
    std::uint64_t active_capabilities() const;
    nlohmann::json status() const;

private:
    mutable std::mutex mutex_;
    const EngineExtensionInterface *active_ = nullptr;
    bool initialized_ = false;
    ExtensionRejectReason last_reject_ = ExtensionRejectReason::None;
};

} // namespace eo
