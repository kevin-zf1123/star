#pragma once
#include "windows_batch_fixtures.hpp"
#include <cstring>
#include <cwchar>
#include <utility>

// Change only this contract executable's imports. Product calls still execute
// real Win32 APIs; deterministic failures exercise actual publication recovery.
extern "C" BOOL(WINAPI* __imp_FlushFileBuffers)(HANDLE);
extern "C" BOOL(WINAPI* __imp_SetFileInformationByHandle)(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD);
namespace windows_batch_hook {
inline int mode{}, renames{};
inline DWORD failure{};
inline std::filesystem::path output, moved, backup, foreign;
inline std::array<wchar_t, 32768> temporary{}, retained{};
inline auto flush = __imp_FlushFileBuffers;
inline auto information = __imp_SetFileInformationByHandle;
struct Import {
    void** address;
    void* previous;
    Import(void** slot, void* replacement) : address(slot), previous(*slot) {
        DWORD old{};
        if (!::VirtualProtect(address, sizeof(void*), PAGE_READWRITE, &old))
            throw std::runtime_error("test import protection");
        ::InterlockedExchangePointer(address, replacement);
        DWORD ignored{};
        ::VirtualProtect(address, sizeof(void*), old, &ignored);
    }
    ~Import() {
        DWORD old{};
        if (::VirtualProtect(address, sizeof(void*), PAGE_READWRITE, &old)) {
            ::InterlockedExchangePointer(address, previous);
            DWORD ignored{};
            ::VirtualProtect(address, sizeof(void*), old, &ignored);
        }
    }
    Import(const Import&) = delete;
    Import& operator=(const Import&) = delete;
};
inline BOOL WINAPI on_flush(HANDLE file) {
    const auto result = flush(file);
    if (!result || mode < 1 || mode > 2)
        return result;
    const int action = std::exchange(mode, 0);
    if (action == 1) {
        if (!::MoveFileExW(output.c_str(), moved.c_str(), 0))
            failure = ::GetLastError();
        else if (!::CreateDirectoryW(output.c_str(), nullptr))
            failure = ::GetLastError();
    } else {
        if (!::GetFinalPathNameByHandleW(file, temporary.data(), DWORD(temporary.size()),
                                         FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) ||
            !::MoveFileExW(temporary.data(), backup.c_str(), 0) ||
            !::CreateSymbolicLinkW(temporary.data(), foreign.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE))
            failure = ::GetLastError();
    }
    return result;
}
inline BOOL WINAPI on_information(HANDLE file, FILE_INFO_BY_HANDLE_CLASS kind, LPVOID data, DWORD size) {
    if (mode >= 3 && kind == FileRenameInfo) {
        ++renames;
        auto* record = static_cast<FILE_RENAME_INFO*>(data);
        if (renames == 1) {
            const auto result = information(file, kind, data, size);
            if (result) {
                const auto count = record->FileNameLength / sizeof(wchar_t);
                std::copy_n(record->FileName, count, retained.begin());
                retained[count] = 0;
            }
            return result;
        }
        if (renames == 2) {
            if (mode == 5 && !::CreateDirectoryW(output.c_str(), nullptr))
                failure = ::GetLastError();
            ::SetLastError(ERROR_ACCESS_DENIED);
            return FALSE;
        }
        if (renames == 3 && mode == 4) {
            ::SetLastError(ERROR_ACCESS_DENIED);
            return FALSE;
        }
    }
    return information(file, kind, data, size);
}
}  // namespace windows_batch_hook
