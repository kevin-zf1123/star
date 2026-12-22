#include "diagnostics.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace retas::studio::diagnostics {
namespace {
using Clock = std::chrono::steady_clock;
Clock::time_point started;
std::atomic_bool active{};
#ifdef _WIN32
HANDLE stream = INVALID_HANDLE_VALUE;
LPTOP_LEVEL_EXCEPTION_FILTER previous{};
void line(std::string_view s) noexcept {
    if (stream == INVALID_HANDLE_VALUE)
        return;
    DWORD written{};
    WriteFile(stream, s.data(), DWORD(s.size()), &written, nullptr);
}
// Keep fault reporting independent from UI threads and heap allocation.
// Include a module-relative offset, never a memory dump or an absolute path.
LONG WINAPI report(EXCEPTION_POINTERS* info) {
    char buffer[512]{};
    unsigned pos{};
    auto append = [&](const char* text) {
        while (*text && pos + 1 < sizeof(buffer))
            buffer[pos++] = *text++;
    };
    auto hex = [&](std::uintptr_t n) {
        append("0x");
        for (int shift = int(sizeof(n) * 8) - 4; shift >= 0; shift -= 4)
            if (pos + 1 < sizeof(buffer))
                buffer[pos++] = "0123456789ABCDEF"[(n >> shift) & 15];
    };
    if (info && info->ExceptionRecord) {
        auto* fault = info->ExceptionRecord;
        append("Windows exception ");
        hex(fault->ExceptionCode);
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(fault->ExceptionAddress, &memory, sizeof(memory)) && memory.Type == MEM_IMAGE) {
            wchar_t name[512]{};
            auto n = GetModuleFileNameW(static_cast<HMODULE>(memory.AllocationBase), name, DWORD(std::size(name)));
            if (n && n < std::size(name)) {
                auto start = n;
                while (start && name[start - 1] != L'\\' && name[start - 1] != L'/')
                    --start;
                append(" in ");
                for (auto i = start; i < n && pos + 24 < sizeof(buffer); ++i)
                    buffer[pos++] = name[i] >= 32 && name[i] < 127 ? char(name[i]) : '?';
            }
            append(" + ");
            hex(reinterpret_cast<std::uintptr_t>(fault->ExceptionAddress) -
                reinterpret_cast<std::uintptr_t>(memory.AllocationBase));
        }
        append("\r\n");
        line({buffer, pos});
        if (stream != INVALID_HANDLE_VALUE)
            FlushFileBuffers(stream);
    }
    return previous ? previous(info) : EXCEPTION_CONTINUE_SEARCH;
}
#else
std::FILE* stream{};
void line(std::string_view s) noexcept {
    if (stream) {
        std::fwrite(s.data(), 1, s.size(), stream);
        std::fflush(stream);
    }
}
#endif
}  // namespace
bool enabled() noexcept {
    return active.load(std::memory_order_relaxed);
}
void begin(const std::filesystem::path& file) {
    if (enabled() || file.empty())
        throw std::invalid_argument("Choose a new diagnostics file");
#ifdef _WIN32
    stream =
        CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (stream == INVALID_HANDLE_VALUE)
        throw std::runtime_error("Cannot create diagnostics file");
    previous = SetUnhandledExceptionFilter(report);
#else
    stream = std::fopen(file.c_str(), "wx");
    if (!stream)
        throw std::runtime_error("Cannot create diagnostics file");
#endif
    started = Clock::now();
    active.store(true);
    note("launcher.begin");
}
void note(std::string_view stage) noexcept {
    if (!enabled())
        return;
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
    char label[256]{};
    const auto n = std::snprintf(label, sizeof(label), "%lld ms  %.*s\r\n", static_cast<long long>(elapsed),
                                 int(std::min<std::size_t>(stage.size(), 200)), stage.data());
    if (n > 0 && std::size_t(n) < sizeof(label))
        line({label, std::size_t(n)});
}
void failure(const std::exception& ex) noexcept {
    if (!enabled())
        return;
    // Graphics failures are reported with operation and driver status. Stop
    // before a path separator or a line break, and never dump arbitrary user
    // data from other exceptions into the report.
    const std::string_view detail = ex.what();
    for (std::string_view op : {"Acquire GPU commands",     "Configure GPU backend",   "Configure GPU features",
                                "Invalid GPU dimension",    "SDL GPU transfer",        "Create GPU device",
                                "Create GPU texture",       "Create UI pipeline",      "Create multiply pipeline",
                                "Compile UI shader",        "Create sampler",          "Allocate staging buffer",
                                "Map upload buffer",        "Begin texture upload",    "Begin UI pass",
                                "Begin frosted backdrop",   "Capture glass backdrop",  "Begin readback",
                                "Acquire display",          "Wait for UI readback",    "Map readback",
                                "Submit interactive frame", "Submit UI frame",         "Frame and GPU scale",
                                "A new GPU target",         "Create window swapchain", "Create panel swapchain",
                                "Present layered panel",    "Invalid UI image"}) {
        if (!detail.starts_with(op))
            continue;
        note("graphics.failed");
        note(detail.substr(0, detail.find_first_of("/\\\r\n")));
        return;
    }
    if (auto system = dynamic_cast<const std::system_error*>(&ex)) {
        char label[100];
        std::snprintf(label, sizeof(label), "%s error %d",
                      dynamic_cast<const std::filesystem::filesystem_error*>(system) ? "filesystem" : "system",
                      system->code().value());
        note(label);
    } else if (dynamic_cast<const std::bad_alloc*>(&ex))
        note("allocation.failed");
    else if (dynamic_cast<const std::invalid_argument*>(&ex))
        note("argument.invalid");
    else if (std::string_view(ex.what()).starts_with("Create GPU device"))
        note("graphics.device.failed");
    else if (std::string_view(ex.what()).find("GPU") != std::string_view::npos)
        note("graphics.failed");
    else
        note("runtime.exception");
}
void finish() noexcept {
    if (!active.exchange(false))
        return;
#ifdef _WIN32
    SetUnhandledExceptionFilter(previous);
    CloseHandle(stream);
    stream = INVALID_HANDLE_VALUE;
#else
    std::fclose(stream);
    stream = nullptr;
#endif
}
}  // namespace retas::studio::diagnostics
