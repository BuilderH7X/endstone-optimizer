#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

namespace eo {

namespace ipc {
inline constexpr int kProtocolVersion = 1;
inline constexpr std::size_t kMaxMessageBytes = 1024 * 1024; // 1 MiB
inline constexpr std::size_t kMaxPendingRequests = 32;
inline constexpr std::size_t kMaxPendingEvents = 64;
inline constexpr int kMaxRequestsPerSecond = 60;

inline constexpr const char *kEnvEndpoint = "EO_MANAGER_IPC_ENDPOINT";
inline constexpr const char *kEnvSecret = "EO_MANAGER_IPC_SECRET";
inline constexpr const char *kEnvSession = "EO_MANAGER_IPC_SESSION";
inline constexpr const char *kEnvServer = "EO_MANAGER_IPC_SERVER";

// Pure C++20 RFC 2104 HMAC-SHA256 using CapabilityLayer's FIPS 180-4 SHA-256.
std::string hmac_sha256_hex(std::string_view key_bytes, std::string_view message);
std::string hex_decode(std::string_view hex);
bool is_lower_hex(std::string_view s, std::size_t min_len, std::size_t max_len);
bool is_valid_endpoint(std::string_view endpoint);
bool constant_time_equal_hex(std::string_view a, std::string_view b);
std::string random_hex_nonce(std::size_t bytes = 32);

std::string auth_transcript(std::string_view role,
                            std::string_view server_id,
                            std::string_view session_id,
                            std::string_view client_nonce,
                            std::string_view server_nonce);

// 4-byte big-endian length-prefixed framing codec.
std::string encode_frame(std::string_view payload);

class FrameDecoder {
public:
    // Returns false if frame length is 0, exceeds kMaxMessageBytes, or callback returns false.
    bool push(std::string_view bytes, const std::function<bool(std::string_view)> &on_frame);
    void reset();

private:
    std::string body_;
    std::size_t expected_ = 0;
    std::uint32_t len_accum_ = 0;
    unsigned header_bytes_ = 0;
};

struct Config {
    std::string endpoint;
    std::string secret_hex;
    std::string session_id;
    std::string server_id;
    std::string optimizer_version = "1.2.0";

    bool valid() const;
    static std::optional<Config> from_environment();
};

struct Request {
    std::uint64_t id = 0;
    std::string action;
    nlohmann::json params = nlohmann::json::object();
};

struct Response {
    std::uint64_t id = 0;
    bool ok = false;
    std::string code;
    nlohmann::json payload = nlohmann::json::object();
};

using RequestHandler = std::function<Response(const Request &)>;

struct Stats {
    bool configured = false;
    bool running = false;
    bool client_connected = false;
    std::uint64_t connections = 0;
    std::uint64_t auth_failures = 0;
    std::uint64_t requests_received = 0;
    std::uint64_t requests_rejected = 0;
    std::uint64_t rate_limited = 0;
    std::uint64_t events_sent = 0;
    std::uint64_t events_dropped = 0;
};

// Secured local IPC server (Windows Named Pipe with current-user DACL / Linux AF_UNIX 0600).
// Background thread handles framing, HMAC auth, and heartbeats ONLY.
// Zero Endstone API calls ever happen on the IPC thread; primary thread calls drain_requests().
class ManagerIpcServer {
public:
    ManagerIpcServer() = default;
    ManagerIpcServer(const ManagerIpcServer &) = delete;
    ManagerIpcServer &operator=(const ManagerIpcServer &) = delete;
    ~ManagerIpcServer();

    // Returns false with zero threads/sockets created if env vars are absent or invalid.
    bool start_from_env(std::string_view optimizer_version,
                        const std::function<nlohmann::json()> &ready_payload_builder = {});
    bool start(Config cfg, const std::function<nlohmann::json()> &ready_payload_builder = {});
    void stop();

    // Called ONLY on the primary Endstone thread (safe for all Endstone API access).
    std::size_t drain_requests(const RequestHandler &handler, std::size_t max_batch = 16);

    // Thread-safe bounded event publication (drops oldest if disconnected/full).
    void publish_event(std::string_view topic, nlohmann::json payload);

    bool is_running() const;
    bool is_client_connected() const;
    Stats stats() const;
    nlohmann::json status_json() const;

private:
    void serve_loop();
    void handle_session_byte_io(std::function<int(void *, std::size_t)> recv_fn,
                                std::function<bool(const void *, std::size_t)> send_fn,
                                const std::function<bool()> &should_stop);
    bool drain_outgoing(const std::function<bool(const void *, std::size_t)> &send_fn);
    void clear_session_state();

    Config cfg_;
    std::function<nlohmann::json()> ready_builder_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::thread thread_;

    mutable std::mutex mutex_;
    std::deque<Request> pending_requests_;
    std::deque<std::string> outgoing_responses_;
    std::deque<std::string> outgoing_events_;
    std::string endpoint_path_;
    Stats stats_;
};

std::string platform_endpoint_path(std::string_view endpoint);

} // namespace ipc
} // namespace eo
