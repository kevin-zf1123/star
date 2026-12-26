#include "channel.hpp"
#include <algorithm>
#include <chrono>
#include <thread>
#ifndef _WIN32
#include <fcntl.h>
#include <spawn.h>
#include <signal.h>
#include <sys/wait.h>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char** environ;
#endif
#endif
namespace retas::studio::transport {
#ifdef _WIN32
Process::Process(const std::filesystem::path& program, Role role) : role_(role) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE a{}, b{};
    if (!CreatePipe(&a, &b, &sa, 0))
        fail("Create request pipe");
    Handle reader(a);
    request.reset(b);
    if (!CreatePipe(&a, &b, &sa, 0))
        fail("Create response pipe");
    response.reset(a);
    Handle writer(b);
    if (!SetHandleInformation(request.get(), HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(response.get(), HANDLE_FLAG_INHERIT, 0))
        fail("Restrict local pipes");
    SIZE_T bytes{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<std::byte> storage(bytes);
    STARTUPINFOEXW start{};
    auto& s = start.StartupInfo;
    s.cb = sizeof(start);
    s.dwFlags = STARTF_USESTDHANDLES;
    s.hStdInput = reader.get();
    s.hStdOutput = writer.get();
    Handle error(
        CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, &sa, OPEN_EXISTING, 0, nullptr));
    if (error.get() == INVALID_HANDLE_VALUE)
        fail("Create diagnostics stream");
    s.hStdError = error.get();
    start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &bytes))
        fail("Initialize worker attributes");
    struct Cleanup {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~Cleanup() { DeleteProcThreadAttributeList(list); }
    } cleanup{start.lpAttributeList};
    HANDLE list[]{s.hStdInput, s.hStdOutput, s.hStdError};
    if (!UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list, sizeof(list),
                                   nullptr, nullptr))
        fail("Set worker handles");
    std::wstring command =
        L"\"" + program.wstring() + L"\" " + (role == Role::Render ? L"--render-channel" : L"--plugin-channel");
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &s, &pi))
        fail("Launch child process");
    process.reset(pi.hProcess);
    CloseHandle(pi.hThread);
}
void Process::terminate() noexcept {
    interrupt();
}
void Process::interrupt() noexcept {
    TerminateProcess(process.get(), 1);
}
Process::~Process() {
    request.reset();
    if (role_ == Role::Plugin && WaitForSingleObject(process.get(), 250) == WAIT_TIMEOUT)
        terminate();
    WaitForSingleObject(process.get(), INFINITE);
}
#else
Process::Process(const std::filesystem::path& program, Role role) : role_(role) {
    int fds[2];
    int type = SOCK_STREAM;
#ifdef SOCK_CLOEXEC
    type |= SOCK_CLOEXEC;
#endif
    if (socketpair(AF_UNIX, type, 0, fds) < 0)
        fail("Open local channel");
    socket.reset(fds[0]);
    Handle other(fds[1]);
    no_signal(socket.get());
    const auto checked = [](int e) {
        if (e)
            throw std::system_error(e, std::generic_category(), "Spawn child process");
    };
    posix_spawn_file_actions_t actions;
    checked(posix_spawn_file_actions_init(&actions));
    struct Cleanup {
        posix_spawn_file_actions_t* p;
        ~Cleanup() { posix_spawn_file_actions_destroy(p); }
    } cleanup{&actions};
    checked(posix_spawn_file_actions_addclose(&actions, socket.get()));
    checked(posix_spawn_file_actions_adddup2(&actions, other.get(), channel));
    if (other.get() != channel)
        checked(posix_spawn_file_actions_addclose(&actions, other.get()));
    posix_spawnattr_t attr;
    checked(posix_spawnattr_init(&attr));
    struct Free {
        posix_spawnattr_t* a;
        ~Free() { posix_spawnattr_destroy(a); }
    } release{&attr};
#ifdef __APPLE__
    checked(posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT));
    auto env = *_NSGetEnviron();
#else
    auto env = environ;
#endif
    auto binary = program.string();
    std::string arg = role == Role::Render ? "--render-channel" : "--plugin-channel";
    char* argv[] = {binary.data(), arg.data(), nullptr};
    checked(posix_spawn(&pid, binary.c_str(), &actions, &attr, argv, env));
}
void Process::terminate() noexcept {
    if (pid > 0)
        kill(pid, SIGKILL);
}
void Process::interrupt() noexcept {
    if (pid > 0)
        kill(pid, SIGTERM);
}
Process::~Process() {
    shutdown(socket.get(), SHUT_RDWR);
    socket.reset();
    if (pid <= 0)
        return;
    if (role_ == Role::Plugin) {
        // A plugin may return a result but never return from shutdown. Reap
        // it here even if the job's cancellation callback has been removed.
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
        while (std::chrono::steady_clock::now() < until) {
            auto done = retry([&] { return waitpid(pid, nullptr, WNOHANG); });
            if (done != 0)
                return;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        terminate();
    }
    retry([&] { return waitpid(pid, nullptr, 0); });
}
#endif
Endpoint inherited() {
#ifdef _WIN32
    return {GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE)};
#else
    no_signal(channel);
    if (fcntl(channel, F_SETFD, FD_CLOEXEC) < 0)
        fail("Configure worker endpoint");
    return {channel, channel};
#endif
}
void Endpoint::write(std::span<const std::uint8_t> bytes) const {
    while (!bytes.empty()) {
#ifdef _WIN32
        DWORD count{};
        if (!WriteFile(output, bytes.data(), DWORD(std::min<std::size_t>(bytes.size(), MAXDWORD)), &count, nullptr))
            fail("Write worker channel");
#else
        auto count = retry([&] { return ::send(output, bytes.data(), bytes.size(), send_flags); });
        if (count < 0)
            fail("Write worker channel");
#endif
        if (!count)
            throw std::runtime_error("Worker disconnected during write");
        bytes = bytes.subspan(std::size_t(count));
    }
}
bool Endpoint::read(std::span<std::uint8_t> bytes) const {
    bool started = false;
    while (!bytes.empty()) {
#ifdef _WIN32
        DWORD count{};
        if (!ReadFile(input, bytes.data(), DWORD(std::min<std::size_t>(bytes.size(), MAXDWORD)), &count, nullptr)) {
            if (GetLastError() != ERROR_BROKEN_PIPE)
                fail("Read worker channel");
            count = 0;
        }
#else
        auto count = retry([&] { return recv(input, bytes.data(), bytes.size(), 0); });
        if (count < 0)
            fail("Read worker channel");
#endif
        if (!count) {
            if (started)
                throw std::runtime_error("Incomplete worker message");
            return false;
        }
        bytes = bytes.subspan(std::size_t(count));
        started = true;
    }
    return true;
}
}  // namespace retas::studio::transport
