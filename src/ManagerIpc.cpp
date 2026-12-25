#include "optimizer/ManagerIpc.hpp"
#include "optimizer/CapabilityLayer.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <sddl.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace eo::ipc {
using nlohmann::json;

namespace {
int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string env_var(const char *name) {
#ifdef _WIN32
    char *buf = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || !buf) return {};
    std::string out(buf);
    std::free(buf);
    return out;
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string{};
#endif
}

#ifdef _WIN32
struct ScopedHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    ~ScopedHandle() {
        if (h != INVALID_HANDLE_VALUE && h != nullptr) CloseHandle(h);
    }
};

bool build_current_user_sd(SECURITY_ATTRIBUTES &sa, PSECURITY_DESCRIPTOR &out_sd) {
    out_sd = nullptr;
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    ScopedHandle tok_guard{tok};
    DWORD len = 0;
    GetTokenInformation(tok, TokenUser, nullptr, 0, &len);
    if (len == 0) return false;
    std::vector<unsigned char> buf(len);
    if (!GetTokenInformation(tok, TokenUser, buf.data(), len, &len)) return false;
    const auto *tu = reinterpret_cast<const TOKEN_USER *>(buf.data());
    LPSTR sid_str = nullptr;
    if (!ConvertSidToStringSidA(tu->User.Sid, &sid_str)) return false;
    const std::string sddl = std::string("D:P(A;;GA;;;") + sid_str + ")";
    LocalFree(sid_str);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
            sddl.c_str(), SDDL_REVISION_1, &out_sd, nullptr)) {
        out_sd = nullptr;
        return false;
    }
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.lpSecurityDescriptor = out_sd;
    sa.bInheritHandle = FALSE;
    return true;
}
#endif
} // namespace

std::string hex_decode(std::string_view hex) {
    if (hex.size() % 2 != 0) return {};
    std::string out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int hi = hex_nibble(hex[i]);
        const int lo = hex_nibble(hex[i + 1]);
        if (hi < 0 || lo < 0) return {};
        out.push_back(static_cast<char>((hi << 4) | lo));
    }
    return out;
}

std::string hmac_sha256_hex(std::string_view key_bytes, std::string_view message) {
    constexpr std::size_t kBlockSize = 64;
    std::array<unsigned char, kBlockSize> key_block{};
    if (key_bytes.size() > kBlockSize) {
        const std::string hashed_hex = sha256_hex(key_bytes);
        const std::string raw = hex_decode(hashed_hex);
        std::memcpy(key_block.data(), raw.data(), std::min(raw.size(), kBlockSize));
    } else if (!key_bytes.empty()) {
        std::memcpy(key_block.data(), key_bytes.data(), key_bytes.size());
    }

    std::string inner;
    inner.reserve(kBlockSize + message.size());
    for (std::size_t i = 0; i < kBlockSize; ++i) {
        inner.push_back(static_cast<char>(key_block[i] ^ 0x36U));
    }
    inner.append(message.data(), message.size());
    const std::string inner_raw = hex_decode(sha256_hex(inner));

    std::string outer;
    outer.reserve(kBlockSize + inner_raw.size());
    for (std::size_t i = 0; i < kBlockSize; ++i) {
        outer.push_back(static_cast<char>(key_block[i] ^ 0x5CU));
    }
    outer.append(inner_raw.data(), inner_raw.size());
    return sha256_hex(outer);
}

bool is_lower_hex(std::string_view s, std::size_t min_len, std::size_t max_len) {
    if (s.size() < min_len || s.size() > max_len) return false;
    for (char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

bool is_valid_endpoint(std::string_view endpoint) {
    if (endpoint.size() < 8 || endpoint.size() > 64) return false;
    for (unsigned char c : endpoint) {
        if (!std::isalnum(c) && c != '-' && c != '_') return false;
    }
    return true;
}

bool constant_time_equal_hex(std::string_view a, std::string_view b) {
    if (a.size() != 64 || b.size() != 64) return false;
    unsigned diff = 0;
    for (std::size_t i = 0; i < 64; ++i) {
        diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
    }
    return diff == 0;
}

std::string random_hex_nonce(std::size_t bytes) {
    bytes = std::clamp<std::size_t>(bytes, 16, 64);
    std::vector<unsigned char> buf(bytes, 0);
#ifdef _WIN32
    if (BCryptGenRandom(nullptr, buf.data(), static_cast<ULONG>(buf.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return {};
    }
#else
    std::ifstream urandom("/dev/urandom", std::ios::binary);
    if (!urandom) return {};
    urandom.read(reinterpret_cast<char *>(buf.data()), static_cast<std::streamsize>(buf.size()));
    if (!urandom) return {};
#endif
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes * 2);
    for (unsigned char b : buf) {
        out.push_back(kHex[(b >> 4) & 0xFU]);
        out.push_back(kHex[b & 0xFU]);
    }
    return out;
}

std::string auth_transcript(std::string_view role,
                            std::string_view server_id,
                            std::string_view session_id,
                            std::string_view client_nonce,
                            std::string_view server_nonce) {
    std::string out("eo-manager-ipc/v1");
    for (const auto f : {role, server_id, session_id, client_nonce, server_nonce}) {
        out.push_back('\0');
        out.append(f.data(), f.size());
    }
    return out;
}

std::string encode_frame(std::string_view payload) {
    if (payload.empty() || payload.size() > kMaxMessageBytes) return {};
    const auto sz = static_cast<std::uint32_t>(payload.size());
    std::string out;
    out.reserve(4 + payload.size());
    out.push_back(static_cast<char>((sz >> 24) & 0xFFU));
    out.push_back(static_cast<char>((sz >> 16) & 0xFFU));
    out.push_back(static_cast<char>((sz >> 8) & 0xFFU));
    out.push_back(static_cast<char>(sz & 0xFFU));
    out.append(payload.data(), payload.size());
    return out;
}

bool FrameDecoder::push(std::string_view bytes, const std::function<bool(std::string_view)> &on_frame) {
    while (!bytes.empty()) {
        if (expected_ == 0) {
            while (header_bytes_ < 4 && !bytes.empty()) {
                len_accum_ = (len_accum_ << 8) | static_cast<unsigned char>(bytes.front());
                ++header_bytes_;
                bytes.remove_prefix(1);
            }
            if (header_bytes_ != 4) return true;
            if (len_accum_ == 0 || len_accum_ > kMaxMessageBytes) return false;
            expected_ = len_accum_;
            body_.clear();
            body_.reserve(expected_);
        }
        const std::size_t rem = expected_ - body_.size();
        const std::size_t take = std::min(rem, bytes.size());
        body_.append(bytes.data(), take);
        bytes.remove_prefix(take);
        if (body_.size() == expected_) {
            const bool ok = on_frame ? on_frame(body_) : true;
            body_.clear();
            expected_ = 0;
            len_accum_ = 0;
            header_bytes_ = 0;
            if (!ok) return false;
        }
    }
    return true;
}

void FrameDecoder::reset() {
    body_.clear();
    expected_ = 0;
    len_accum_ = 0;
    header_bytes_ = 0;
}

bool Config::valid() const {
    return is_valid_endpoint(endpoint) &&
           is_lower_hex(secret_hex, 64, 64) &&
           is_lower_hex(session_id, 16, 64) &&
           is_lower_hex(server_id, 1, 128);
}

std::optional<Config> Config::from_environment() {
    Config c;
    c.endpoint = env_var(kEnvEndpoint);
    c.secret_hex = env_var(kEnvSecret);
    c.session_id = env_var(kEnvSession);
    c.server_id = env_var(kEnvServer);
    if (c.endpoint.empty() && c.secret_hex.empty() && c.session_id.empty() && c.server_id.empty()) {
        return std::nullopt;
    }
    if (!c.valid()) return std::nullopt;
    return c;
}

std::string platform_endpoint_path(std::string_view endpoint) {
#ifdef _WIN32
    return std::string(R"(\\.\pipe\)") + std::string(endpoint);
#else
    return std::string("/tmp/eo-ipc-") + std::string(endpoint) + ".sock";
#endif
}

ManagerIpcServer::~ManagerIpcServer() {
    stop();
}

bool ManagerIpcServer::start_from_env(std::string_view optimizer_version,
                                      const std::function<json()> &ready_payload_builder) {
    auto cfg = Config::from_environment();
    if (!cfg) return false;
    cfg->optimizer_version = std::string(optimizer_version);
    return start(std::move(*cfg), ready_payload_builder);
}

bool ManagerIpcServer::start(Config cfg, const std::function<json()> &ready_payload_builder) {
    stop();
    if (!cfg.valid()) return false;
    {
        std::lock_guard lock(mutex_);
        cfg_ = std::move(cfg);
        ready_builder_ = ready_payload_builder;
        endpoint_path_ = platform_endpoint_path(cfg_.endpoint);
        pending_requests_.clear();
        outgoing_responses_.clear();
        outgoing_events_.clear();
        stats_ = {};
        stats_.configured = true;
        stats_.running = true;
    }
    stopping_.store(false);
    running_.store(true);
    connected_.store(false);
    thread_ = std::thread([this] { serve_loop(); });
    return true;
}

void ManagerIpcServer::stop() {
    stopping_.store(true);
    if (thread_.joinable()) {
        thread_.join();
    }
    std::lock_guard lock(mutex_);
    running_.store(false);
    connected_.store(false);
    stats_.running = false;
    stats_.client_connected = false;
    // Wipe ephemeral secret in memory.
    if (!cfg_.secret_hex.empty()) {
        std::fill(cfg_.secret_hex.begin(), cfg_.secret_hex.end(), '\0');
        cfg_.secret_hex.clear();
    }
    pending_requests_.clear();
    outgoing_responses_.clear();
    outgoing_events_.clear();
#ifndef _WIN32
    if (!endpoint_path_.empty()) {
        ::unlink(endpoint_path_.c_str());
    }
#endif
}

void ManagerIpcServer::clear_session_state() {
    connected_.store(false);
    std::lock_guard lock(mutex_);
    stats_.client_connected = false;
    pending_requests_.clear();
    outgoing_responses_.clear();
    outgoing_events_.clear();
}

std::size_t ManagerIpcServer::drain_requests(const RequestHandler &handler, std::size_t max_batch) {
    if (!handler) return 0;
    std::vector<Request> batch;
    {
        std::lock_guard lock(mutex_);
        const std::size_t n = std::min(max_batch, pending_requests_.size());
        batch.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            batch.push_back(std::move(pending_requests_.front()));
            pending_requests_.pop_front();
        }
    }
    for (const auto &req : batch) {
        Response res;
        try {
            res = handler(req);
            res.id = req.id;
        } catch (const std::exception &e) {
            res.id = req.id;
            res.ok = false;
            res.code = "internal_error";
            res.payload = {{"error", e.what()}};
        }
        const std::string frame = encode_frame(json{
            {"type", "response"},
            {"id", res.id},
            {"ok", res.ok},
            {"code", res.code},
            {"payload", std::move(res.payload)},
        }.dump());
        if (!frame.empty()) {
            std::lock_guard lock(mutex_);
            // Control responses are queued separately and never evicted by events.
            outgoing_responses_.push_back(frame);
        }
    }
    return batch.size();
}

void ManagerIpcServer::publish_event(std::string_view topic, json payload) {
    if (!connected_.load()) return;
    const std::string frame = encode_frame(json{
        {"type", "event"},
        {"topic", std::string(topic)},
        {"payload", std::move(payload)},
    }.dump());
    if (frame.empty()) return;
    std::lock_guard lock(mutex_);
    if (!stats_.client_connected) return;
    if (outgoing_events_.size() >= kMaxPendingEvents) {
        outgoing_events_.pop_front();
        ++stats_.events_dropped;
    }
    outgoing_events_.push_back(frame);
    ++stats_.events_sent;
}

bool ManagerIpcServer::drain_outgoing(const std::function<bool(const void *, std::size_t)> &send_fn) {
    std::vector<std::string> frames;
    {
        std::lock_guard lock(mutex_);
        if (outgoing_responses_.empty() && outgoing_events_.empty()) return true;
        frames.reserve(outgoing_responses_.size() + outgoing_events_.size());
        while (!outgoing_responses_.empty()) {
            frames.push_back(std::move(outgoing_responses_.front()));
            outgoing_responses_.pop_front();
        }
        while (!outgoing_events_.empty()) {
            frames.push_back(std::move(outgoing_events_.front()));
            outgoing_events_.pop_front();
        }
    }
    for (const auto &f : frames) {
        if (!send_fn(f.data(), f.size())) return false;
    }
    return true;
}

void ManagerIpcServer::handle_session_byte_io(
    std::function<int(void *, std::size_t)> recv_fn,
    std::function<bool(const void *, std::size_t)> send_fn,
    const std::function<bool()> &should_stop) {
    enum class Phase { WaitHello, WaitAuth, Ready };
    Phase phase = Phase::WaitHello;
    FrameDecoder decoder;
    const std::string key_raw = hex_decode(cfg_.secret_hex);
    std::string client_nonce;
    std::string server_nonce;
    auto window_start = std::chrono::steady_clock::now();
    int window_count = 0;
    const auto auth_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    bool session_alive = true;

    auto send_json = [&](const json &obj) -> bool {
        const std::string framed = encode_frame(obj.dump());
        if (framed.empty()) return false;
        return send_fn(framed.data(), framed.size());
    };

    auto on_message = [&](std::string_view raw) -> bool {
        json msg;
        try {
            msg = json::parse(raw);
        } catch (...) {
            std::lock_guard lock(mutex_);
            ++stats_.requests_rejected;
            return false;
        }
        if (!msg.is_object() || !msg.contains("type") || !msg["type"].is_string()) {
            std::lock_guard lock(mutex_);
            ++stats_.requests_rejected;
            return false;
        }
        const std::string type = msg["type"].get<std::string>();

        if (phase == Phase::WaitHello) {
            if (type != "hello" || msg.value("v", 0) != kProtocolVersion) {
                {
                    std::lock_guard lock(mutex_);
                    ++stats_.auth_failures;
                }
                (void)send_json({{"type", "error"}, {"code", "incompatible_protocol"}});
                return false;
            }
            client_nonce = msg.value("client_nonce", std::string{});
            if (!is_lower_hex(client_nonce, 32, 64)) {
                std::lock_guard lock(mutex_);
                ++stats_.auth_failures;
                return false;
            }
            server_nonce = random_hex_nonce(32);
            if (server_nonce.empty()) return false;
            const std::string proof = hmac_sha256_hex(
                key_raw, auth_transcript("server", cfg_.server_id, cfg_.session_id, client_nonce, server_nonce));
            phase = Phase::WaitAuth;
            return send_json({
                {"type", "challenge"},
                {"v", kProtocolVersion},
                {"optimizer_version", cfg_.optimizer_version},
                {"server_nonce", server_nonce},
                {"proof", proof},
            });
        }

        if (phase == Phase::WaitAuth) {
            if (type != "auth") {
                std::lock_guard lock(mutex_);
                ++stats_.auth_failures;
                return false;
            }
            const std::string sid = msg.value("server", std::string{});
            const std::string sess = msg.value("session", std::string{});
            const std::string proof = msg.value("proof", std::string{});
            const std::string expected = hmac_sha256_hex(
                key_raw, auth_transcript("client", cfg_.server_id, cfg_.session_id, client_nonce, server_nonce));
            if (sid != cfg_.server_id || sess != cfg_.session_id || !constant_time_equal_hex(proof, expected)) {
                {
                    std::lock_guard lock(mutex_);
                    ++stats_.auth_failures;
                }
                (void)send_json({{"type", "error"}, {"code", "auth_failed"}});
                return false;
            }
            phase = Phase::Ready;
            connected_.store(true);
            {
                std::lock_guard lock(mutex_);
                stats_.client_connected = true;
                ++stats_.connections;
            }
            json ready = {
                {"type", "ready"},
                {"v", kProtocolVersion},
                {"optimizer_version", cfg_.optimizer_version},
            };
            if (ready_builder_) {
                try {
                    ready["info"] = ready_builder_();
                } catch (...) {
                    ready["info"] = json::object();
                }
            }
            return send_json(ready);
        }

        // Ready phase.
        if (type == "ping") {
            return send_json({{"type", "pong"}});
        }
        if (type == "goodbye") {
            session_alive = false;
            return false;
        }
        if (type != "request" || !msg.contains("id") || !msg["id"].is_number_unsigned() ||
            !msg.contains("action") || !msg["action"].is_string()) {
            std::lock_guard lock(mutex_);
            ++stats_.requests_rejected;
            return true;
        }
        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration<double>(now - window_start).count() >= 1.0) {
            window_start = now;
            window_count = 0;
        }
        if (++window_count > kMaxRequestsPerSecond) {
            std::lock_guard lock(mutex_);
            ++stats_.rate_limited;
            return send_json({
                {"type", "response"},
                {"id", msg["id"].get<std::uint64_t>()},
                {"ok", false},
                {"code", "rate_limited"},
                {"payload", json::object()},
            });
        }
        Request req;
        req.id = msg["id"].get<std::uint64_t>();
        req.action = msg["action"].get<std::string>();
        if (msg.contains("params") && msg["params"].is_object()) {
            req.params = msg["params"];
        }
        {
            std::lock_guard lock(mutex_);
            ++stats_.requests_received;
            if (pending_requests_.size() >= kMaxPendingRequests) {
                ++stats_.requests_rejected;
                return send_json({
                    {"type", "response"},
                    {"id", req.id},
                    {"ok", false},
                    {"code", "queue_full"},
                    {"payload", json::object()},
                });
            }
            pending_requests_.push_back(std::move(req));
        }
        return true;
    };

    std::array<char, 8192> buf{};
    while (session_alive && !should_stop()) {
        if (phase != Phase::Ready && std::chrono::steady_clock::now() > auth_deadline) break;
        if (phase == Phase::Ready && !drain_outgoing(send_fn)) break;
        const int n = recv_fn(buf.data(), buf.size());
        if (n < 0) break; // error or disconnect
        if (n > 0) {
            if (!decoder.push(std::string_view(buf.data(), static_cast<std::size_t>(n)), on_message)) {
                break;
            }
        }
    }
    clear_session_state();
}

void ManagerIpcServer::serve_loop() {
#ifdef _WIN32
    PSECURITY_DESCRIPTOR sd = nullptr;
    SECURITY_ATTRIBUTES sa{};
    const bool has_sd = build_current_user_sd(sa, sd);

    while (!stopping_.load()) {
        HANDLE pipe = CreateNamedPipeA(
            endpoint_path_.c_str(),
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1,
            static_cast<DWORD>(64 * 1024),
            static_cast<DWORD>(64 * 1024),
            100,
            has_sd ? &sa : nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        ScopedHandle pipe_guard{pipe};

        // Switch pipe to NOWAIT for responsive cancellation while waiting for client.
        DWORD mode = PIPE_READMODE_BYTE | PIPE_NOWAIT;
        SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);

        bool client_connected = false;
        while (!stopping_.load()) {
            if (ConnectNamedPipe(pipe, nullptr)) {
                client_connected = true;
                break;
            }
            const DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                client_connected = true;
                break;
            }
            if (err != ERROR_PIPE_LISTENING) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (!client_connected || stopping_.load()) {
            DisconnectNamedPipe(pipe);
            continue;
        }

        // Keep NOWAIT for polling reads, blocking writes in small chunks with error check.
        auto recv_fn = [pipe](void *data, std::size_t cap) -> int {
            DWORD avail = 0;
            if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) {
                return -1;
            }
            if (avail == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                return 0;
            }
            DWORD got = 0;
            if (!ReadFile(pipe, data, static_cast<DWORD>(std::min<std::size_t>(cap, avail)), &got, nullptr)) {
                const DWORD err = GetLastError();
                if (err == ERROR_NO_DATA) return 0;
                return -1;
            }
            return static_cast<int>(got);
        };
        auto send_fn = [pipe, this](const void *data, std::size_t len) -> bool {
            const auto *p = static_cast<const unsigned char *>(data);
            std::size_t sent = 0;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (sent < len && !stopping_.load()) {
                DWORD written = 0;
                if (!WriteFile(pipe, p + sent, static_cast<DWORD>(len - sent), &written, nullptr)) {
                    const DWORD err = GetLastError();
                    if (err == ERROR_NO_DATA || err == ERROR_MORE_DATA) {
                        if (std::chrono::steady_clock::now() > deadline) return false;
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                        continue;
                    }
                    return false;
                }
                sent += written;
                if (written == 0) {
                    if (std::chrono::steady_clock::now() > deadline) return false;
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            }
            return sent == len;
        };
        handle_session_byte_io(recv_fn, send_fn, [this] { return stopping_.load(); });
        if (!stopping_.load()) {
            FlushFileBuffers(pipe);
        }
        DisconnectNamedPipe(pipe);
    }

    if (sd) LocalFree(sd);
#else
    ::unlink(endpoint_path_.c_str());
    const int listen_fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        running_.store(false);
        return;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (endpoint_path_.size() >= sizeof(addr.sun_path)) {
        ::close(listen_fd);
        running_.store(false);
        return;
    }
    std::memcpy(addr.sun_path, endpoint_path_.c_str(), endpoint_path_.size() + 1);
    if (::bind(listen_fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        ::close(listen_fd);
        running_.store(false);
        return;
    }
    ::chmod(endpoint_path_.c_str(), 0600);
    if (::listen(listen_fd, 2) != 0) {
        ::close(listen_fd);
        ::unlink(endpoint_path_.c_str());
        running_.store(false);
        return;
    }

    while (!stopping_.load()) {
        struct pollfd pfd{listen_fd, POLLIN, 0};
        const int pr = ::poll(&pfd, 1, 50);
        if (pr <= 0) continue;
        const int client_fd = ::accept(listen_fd, nullptr, nullptr);
        if (client_fd < 0) continue;

        const int flags = ::fcntl(client_fd, F_GETFL, 0);
        if (flags >= 0) {
            (void)::fcntl(client_fd, F_SETFL, flags | O_NONBLOCK);
        }

        auto recv_fn = [client_fd](void *data, std::size_t cap) -> int {
            struct pollfd cpfd{client_fd, POLLIN, 0};
            const int r = ::poll(&cpfd, 1, 15);
            if (r == 0) return 0;
            if (r < 0) return (errno == EINTR) ? 0 : -1;
            const ssize_t n = ::recv(client_fd, data, cap, 0);
            if (n == 0) return -1;
            if (n < 0) return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
            return static_cast<int>(n);
        };
        auto send_fn = [client_fd, this](const void *data, std::size_t len) -> bool {
            const auto *p = static_cast<const unsigned char *>(data);
            std::size_t sent = 0;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (sent < len && !stopping_.load()) {
                struct pollfd wpfd{client_fd, POLLOUT, 0};
                const int r = ::poll(&wpfd, 1, 25);
                if (stopping_.load()) return false;
                if (r < 0) {
                    if (errno == EINTR) continue;
                    return false;
                }
                if (r == 0) {
                    if (std::chrono::steady_clock::now() >= deadline) return false;
                    continue;
                }
                if ((wpfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) return false;
                const ssize_t n = ::send(client_fd, p + sent, len - sent, MSG_NOSIGNAL);
                if (n < 0) {
                    if (errno == EINTR) continue;
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        if (std::chrono::steady_clock::now() >= deadline) return false;
                        continue;
                    }
                    return false;
                }
                if (n == 0) return false;
                sent += static_cast<std::size_t>(n);
            }
            return sent == len;
        };
        handle_session_byte_io(recv_fn, send_fn, [this] { return stopping_.load(); });
        ::close(client_fd);
    }

    ::close(listen_fd);
    ::unlink(endpoint_path_.c_str());
#endif
}

bool ManagerIpcServer::is_running() const { return running_.load(); }
bool ManagerIpcServer::is_client_connected() const { return connected_.load(); }

Stats ManagerIpcServer::stats() const {
    std::lock_guard lock(mutex_);
    return stats_;
}

json ManagerIpcServer::status_json() const {
    const auto st = stats();
    return {
        {"protocol_version", kProtocolVersion},
        {"configured", st.configured},
        {"running", st.running},
        {"client_connected", st.client_connected},
        {"connections", st.connections},
        {"auth_failures", st.auth_failures},
        {"requests_received", st.requests_received},
        {"requests_rejected", st.requests_rejected},
        {"rate_limited", st.rate_limited},
        {"events_sent", st.events_sent},
        {"events_dropped", st.events_dropped},
    };
}

} // namespace eo::ipc
