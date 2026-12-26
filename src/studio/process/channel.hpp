#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <stdexcept>
#include <system_error>
#include <cerrno>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace retas::studio::transport {
#ifdef _WIN32
using Native = HANDLE;
constexpr Native invalid = nullptr;
inline void close_native(Native h) {
    CloseHandle(h);
}
[[noreturn]] inline void fail(const char* where) {
    throw std::system_error(int(GetLastError()), std::system_category(), where);
}
#else
using Native = int;
constexpr Native invalid = -1;
inline void close_native(int fd) {
    ::close(fd);
}
[[noreturn]] inline void fail(const char* where) {
    throw std::system_error(errno, std::generic_category(), where);
}
#endif
class Handle {
    Native h_{invalid};

public:
    Handle() = default;
    explicit Handle(Native h) : h_(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { reset(); }
    void reset(Native h = invalid) {
        if (h_ != invalid)
            close_native(h_);
        h_ = h;
    }
    Native get() const { return h_; }
};
#ifndef _WIN32
constexpr int channel = 3;
inline void no_signal(int fd) {
#ifdef SO_NOSIGPIPE
    int yes = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes)) < 0)
        fail("Configure local channel");
#else
    (void)fd;
#endif
}
#ifdef MSG_NOSIGNAL
constexpr int send_flags = MSG_NOSIGNAL;
#else
constexpr int send_flags = 0;
#endif
template <class F> auto retry(F fn) {
    auto result = fn();
    while (result < 0 && errno == EINTR)
        result = fn();
    return result;
}
#endif

struct Endpoint {
    Native input, output;
    void write(std::span<const std::uint8_t>) const;
    bool read(std::span<std::uint8_t>) const;
};
Endpoint inherited();
enum class Role { Render, Plugin };
class Process {
    Role role_;

public:
#ifdef _WIN32
    Handle process, request, response;
    Endpoint endpoint() const { return {response.get(), request.get()}; }
#else
    Handle socket;
    pid_t pid{-1};
    Endpoint endpoint() const { return {socket.get(), socket.get()}; }
#endif
    Process(const std::filesystem::path&, Role);
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    ~Process();
    void interrupt() noexcept;
    void terminate() noexcept;
};
}  // namespace retas::studio::transport
