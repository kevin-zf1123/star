#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "protocol.hpp"
#include "retas/studio/sdk.hpp"
#include <chrono>
#include <cstdlib>
#include <list>
#include <utility>

namespace retas::studio::sdk {
namespace {
using Clock = std::chrono::steady_clock;
using Handler = std::function<star::Result(const PluginCaller&, const star::Packet&)>;
#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket invalid = INVALID_SOCKET;
void close_socket(Socket fd) {
    closesocket(fd);
}
bool again() {
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINTR;
}
struct Network {
    Network() {
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 2), &w))
            throw std::runtime_error("Winsock startup failed");
    }
    ~Network() { WSACleanup(); }
};
#else
using Socket = int;
constexpr Socket invalid = -1;
void close_socket(Socket fd) {
    ::close(fd);
}
bool again() {
    return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR;
}
struct Network {};
#endif
struct Handle {
    Socket fd{invalid};
    explicit Handle(Socket s) : fd(s) {}
    ~Handle() {
        if (fd != invalid)
            close_socket(fd);
    }
    Handle(const Handle&) = delete;
    bool configure() {
        if (fd == invalid)
            return false;
#ifdef _WIN32
        u_long mode = 1;
        return ioctlsocket(fd, FIONBIO, &mode) == 0 &&
               SetHandleInformation(reinterpret_cast<HANDLE>(fd), HANDLE_FLAG_INHERIT, 0);
#else
#ifdef SO_NOSIGPIPE
        int one = 1;
        if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)) != 0)
            return false;
#endif
        return fcntl(fd, F_SETFD, FD_CLOEXEC) >= 0 && fcntl(fd, F_SETFL, O_NONBLOCK) >= 0;
#endif
    }
};
// A binary request uses a single authenticated JSON line followed by the
// declared byte count. Plain line clients keep their original response shape.
std::string rpc(std::string_view line, const EndpointOptions& config, const Handler& handler,
                std::vector<uint8_t>& payload, size_t& expected) {
    Json reply = {{"jsonrpc", "2.0"}, {"id", nullptr}};
    std::vector<uint8_t> output;
    try {
        auto j = parse(line);
        if (!j.contains("id"))
            return {};
        fields(j, {"jsonrpc", "method", "id", "params"});
        const auto& id = j.at("id");
        require(j.at("jsonrpc") == "2.0" &&
                    (id.is_number_integer() || (id.is_string() && id.get_ref<const std::string&>().size() <= 128)),
                "Invalid RPC");
        reply["id"] = id;
        auto& p = j.at("params");
        fields(p, {"token", "client", "args", "bytes"});
        const auto& key = p.at("token");
        require(key.is_string() && key.get_ref<const std::string&>() == config.token, "Authentication failed",
                RETAS_DENIED);
        require(p.at("args").is_object(), "Expected arguments");
        const PluginCaller caller{"client:" + identifier(p.at("client")), config.grants};
        const auto method = identifier(j.at("method"));
        const bool binary = p.contains("bytes");
        expected = binary ? number(p.at("bytes"), STAR_DATA_LIMIT) : 0;
        require(payload.size() <= expected, "Unexpected request body");
        if (payload.size() < expected)
            return {};
        if (!binary && method == "stream.read" && p.at("args").contains("binary"))
            require(!boolean(p.at("args").at("binary")), "Use binary framing for this response", STAR_UNSUPPORTED);
        const auto request = Json{{"method", method}, {"params", p.at("args")}}.dump();
        auto r = handler(caller, {request, std::move(payload)});
        if (!binary && !r.packet.data.empty())
            r = failure(STAR_UNSUPPORTED, "Use binary framing for this response");
        require(r.packet.data.size() <= STAR_DATA_LIMIT, "Response too large", STAR_LIMIT);
        auto value = parse(r.packet.json);
        if (r.status == RETAS_OK) {
            if (binary) {
                reply["result"] = {{"json", std::move(value)}, {"bytes", r.packet.data.size()}};
                output = std::move(r.packet.data);
            } else
                reply["result"] = std::move(value);
        } else {
            value["status"] = r.status;
            reply["error"] = {{"code", -32000 - r.status},
                              {"message", value.value("message", "Request failed")},
                              {"data", std::move(value)}};
        }
    } catch (const Error& e) {
        reply["error"] = {{"code", -32000 - e.status}, {"message", e.what()}, {"data", {{"status", e.status}}}};
    } catch (...) {
        reply["error"] = {{"code", -32600}, {"message", "Invalid request"}};
    }
    auto text = reply.dump();
    if (text.size() >= STAR_JSON_LIMIT) {
        reply.erase("result");
        output.clear();
        reply["error"] = {{"code", -32009}, {"message", "Response limit"}, {"data", {{"status", STAR_LIMIT}}}};
        text = reply.dump();
    }
    text.push_back('\n');
    if (!output.empty())
        text.append(reinterpret_cast<const char*>(output.data()), output.size());
    return text;
}
struct Client {
    Handle socket;
    Clock::time_point until = Clock::now() + std::chrono::seconds(10);
    std::string input, output;
    std::vector<uint8_t> payload;
    size_t sent{}, expected{};
    explicit Client(Socket fd) : socket(fd) {}
    bool pump(const EndpointOptions& config, const Handler& handler, bool& dispatched) {
        if (Clock::now() >= until)
            return false;
        if (output.empty()) {
            if (dispatched)
                return true;
            char buf[65536];
            auto n = ::recv(socket.fd, buf, sizeof(buf), 0);
            if (n < 0)
                return again();
            if (!n)
                return false;
            if (expected) {
                if (size_t(n) > expected - payload.size())
                    return false;
                payload.insert(payload.end(), buf, buf + n);
                if (payload.size() < expected)
                    return true;
            } else {
                const auto end = std::find(buf, buf + n, '\n');
                if (input.size() + size_t(end - buf) >= STAR_JSON_LIMIT)
                    return false;
                input.append(buf, size_t(end - buf));
                if (end == buf + n)
                    return true;
                payload.assign(end + 1, buf + n);
            }
            dispatched = true;
            output = rpc(input, config, handler, payload, expected);
            if (output.empty())
                return expected > payload.size();
            until = Clock::now() + std::chrono::seconds(10);
        }
#ifdef MSG_NOSIGNAL
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0;
#endif
        auto n = ::send(socket.fd, output.data() + sent, int(output.size() - sent), flags);
        if (n < 0)
            return again();
        sent += size_t(n);
        return n > 0 && sent < output.size();
    }
};
}  // namespace
std::string take_token() {
    auto* source = std::getenv("STAR_SDK_TOKEN");
    if (!source)
        return {};
    std::string token(source);
#ifdef _WIN32
    if (_putenv_s("STAR_SDK_TOKEN", "") != 0)
        throw std::runtime_error("Cannot clear SDK credential");
    SetEnvironmentVariableW(L"STAR_SDK_TOKEN", nullptr);
#else
    if (unsetenv("STAR_SDK_TOKEN") != 0)
        throw std::runtime_error("Cannot clear SDK credential");
#endif
    return token;
}
struct Endpoint::State {
    Network network;
    EndpointOptions config;
    Handle listener{::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    std::list<Client> clients;
    explicit State(EndpointOptions options) : config(std::move(options)) {
        require(config.token.size() >= 32 && config.token.size() <= 4096,
                "Set STAR_SDK_TOKEN to a 32-4096 byte secret");
        require(config.port <= 65535 && config.grants, "Specify --sdk-port and --sdk-grants");
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(uint16_t(config.port));
        if (!listener.configure() ||
            ::bind(listener.fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
            ::listen(listener.fd, 16) != 0)
            throw std::runtime_error("Cannot start local SDK endpoint");
        if (!config.port) {
            // Only an explicit companion request uses automatic allocation. Keep
            // the socket bound between selecting the port and handing it off.
#ifdef _WIN32
            int length = sizeof(address);
#else
            socklen_t length = sizeof(address);
#endif
            if (::getsockname(listener.fd, reinterpret_cast<sockaddr*>(&address), &length) != 0)
                throw std::runtime_error("Cannot determine SDK port");
            config.port = ntohs(address.sin_port);
        }
    }
};
Endpoint::Endpoint(EndpointOptions config) : state_(std::make_unique<State>(std::move(config))) {
}
Endpoint::~Endpoint() = default;
unsigned Endpoint::port() const {
    return state_->config.port;
}
void Endpoint::poll(const Handler& handler) {
    auto& s = *state_;
    while (s.clients.size() < 16) {
        auto fd = ::accept(s.listener.fd, nullptr, nullptr);
        if (fd == invalid)
            break;
        auto& c = s.clients.emplace_back(fd);
        if (!c.socket.configure()) {
            s.clients.pop_back();
            break;
        }
    }
    bool dispatched = false;
    s.clients.remove_if([&](Client& c) { return !c.pump(s.config, handler, dispatched); });
}
}  // namespace retas::studio::sdk
