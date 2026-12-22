#include "memory.hpp"
#include <mutex>
#include <set>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <mach/mach.h>
#if TARGET_OS_OSX
#include <libproc.h>
#include <sys/resource.h>
#endif
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#elif defined(__linux__)
#include <cstdio>
#include <unistd.h>
#elif defined(__FreeBSD__)
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <unistd.h>
#endif

namespace retas::studio {
namespace {
struct Workers {
    std::mutex mutex;
    std::set<std::uint64_t> ids;
};
Workers& workers() {
    static Workers registry;
    return registry;
}
std::optional<std::uint64_t> bytes(std::uint64_t id) {
#if defined(__APPLE__)
    if (!id) {
        task_vm_info_data_t info{};
        mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
        if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS &&
            count >= TASK_VM_INFO_REV1_COUNT)
            return info.phys_footprint;
    }
#if TARGET_OS_OSX
    else {
        rusage_info_v2 info{};
        if (proc_pid_rusage(int(id), RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t*>(&info)) == 0)
            return info.ri_phys_footprint;
    }
#endif
#elif defined(_WIN32)
    auto process = id ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(id)) : GetCurrentProcess();
    if (!process)
        return {};
    PROCESS_MEMORY_COUNTERS info{};
    info.cb = sizeof(info);
    auto success = K32GetProcessMemoryInfo(process, &info, sizeof(info));
    if (id)
        CloseHandle(process);
    if (success)
        return info.WorkingSetSize;
#elif defined(__linux__)
    char file[64];
    std::snprintf(file, sizeof(file), "/proc/%llu/statm", static_cast<unsigned long long>(id ? id : getpid()));
    if (auto* input = std::fopen(file, "r")) {
        unsigned long long total{}, pages{};
        auto count = std::fscanf(input, "%llu %llu", &total, &pages);
        std::fclose(input);
        long page = sysconf(_SC_PAGESIZE);
        if (count == 2 && page > 0)
            return pages * page;
    }
#elif defined(__FreeBSD__)
    int mib[]{CTL_KERN, KERN_PROC, KERN_PROC_PID, id ? int(id) : getpid()};
    struct kinfo_proc process{};
    std::size_t n = sizeof(process);
    if (!sysctl(mib, 4, &process, &n, nullptr, 0) && n == sizeof(process))
        return std::uint64_t(process.ki_rssize) * getpagesize();
#endif
    return {};
}
}  // namespace
RenderProcessMemory::RenderProcessMemory(std::uint64_t id) : id_(id) {
    if (!id_)
        return;
    auto& list = workers();
    std::lock_guard guard(list.mutex);
    list.ids.insert(id_);
}
RenderProcessMemory::~RenderProcessMemory() {
    auto& list = workers();
    std::lock_guard guard(list.mutex);
    list.ids.erase(id_);
}
ProcessMemory process_memory() {
    ProcessMemory out;
    out.application = bytes(0);
    auto& list = workers();
    // An IPC child unregisters before releasing its process. Hold this lock
    // across the small set of queries so a PID cannot be recycled mid-sample.
    std::lock_guard guard(list.mutex);
    out.worker_count = list.ids.size();
    std::uint64_t total{};
    for (auto id : list.ids) {
        auto current = bytes(id);
        if (!current)
            return out;
        total += *current;
    }
    out.renderers = total;
    return out;
}
}  // namespace retas::studio
