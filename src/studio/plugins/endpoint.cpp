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
std::string rpc(std::string_view line, const EndpointOptions& config, const Handler& handler) {
    Json reply = {{"jsonrpc", "2.0"}, {"id", nullptr}};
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
        fields(p, {"token", "client", "args"});
        const auto& key = p.at("token");
        require(key.is_string() && key.get_ref<const std::string&>() == config.token, "Authentication failed",
                RETAS_DENIED);
        require(p.at("args").is_object(), "Expected arguments");
        const PluginCaller caller{"client:" + identifier(p.at("client")), config.grants};
        const auto method = identifier(j.at("method"));
        if (method == "stream.read" && p.at("args").contains("binary"))
            require(!boolean(p.at("args").at("binary")), "Use a native client for binary responses", STAR_UNSUPPORTED);
        const auto request = Json{{"method", method}, {"params", p.at("args")}}.dump();
        auto r = handler(caller, {request, {}});
        if (!r.packet.data.empty())
            r = failure(STAR_UNSUPPORTED, "Use a native client for binary responses");
        auto value = parse(r.packet.json);
        if (r.status == RETAS_OK)
            reply["result"] = std::move(value);
        else {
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
        reply["error"] = {{"code", -32009}, {"message", "Response limit"}, {"data", {{"status", STAR_LIMIT}}}};
        text = reply.dump();
    }
    return text + "\n";
}
struct Client {
    Handle socket;
    Clock::time_point until = Clock::now() + std::chrono::seconds(10);
    std::string input, output;
    size_t sent{};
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
            if (!n || input.size() + size_t(n) > STAR_JSON_LIMIT)
                return false;
            input.append(buf, size_t(n));
            auto end = input.find('\n', input.size() - size_t(n));
            if (end == input.npos)
                return true;
            if (end + 1 != input.size())
                return false;
            dispatched = true;
            output = rpc(std::string_view(input).substr(0, end), config, handler);
            if (output.empty())
                return false;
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
