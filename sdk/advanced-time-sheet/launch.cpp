#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Process = std::unique_ptr<void, decltype(&CloseHandle)>;
std::wstring wide(const Json& value) {
    const auto& utf8 = value.get_ref<const std::string&>();
    return fs::path(std::u8string(utf8.begin(), utf8.end())).wstring();
}
struct Editor {
    Process process;
    std::string project;
};
std::map<std::string, Editor> editors;

BOOL CALLBACK focus_window(HWND window, LPARAM pid) {
    DWORD owner{};
    GetWindowThreadProcessId(window, &owner);
    if (owner != DWORD(pid) || !IsWindowVisible(window) || GetWindow(window, GW_OWNER))
        return TRUE;
    if (IsIconic(window))
        ShowWindowAsync(window, SW_RESTORE);
    SetForegroundWindow(window);
    return FALSE;
}

// Build a private environment block. Setting a process-wide credential here
// would let other tools launched by the user inherit it.
std::vector<wchar_t> environment(const Json& link) {
    const std::wstring prefix = L"STAR_ATS_";
    std::vector<std::wstring> vars;
    std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> source(GetEnvironmentStringsW(),
                                                                        FreeEnvironmentStringsW);
    if (!source)
        throw std::runtime_error("Cannot read process environment");
    for (auto p = source.get(); *p; p += wcslen(p) + 1)
        if (_wcsnicmp(p, prefix.c_str(), prefix.size()) && _wcsnicmp(p, L"STAR_SDK_TOKEN=", 15))
            vars.emplace_back(p);
    auto field = [&](const wchar_t* name, const char* key) {
        vars.push_back(prefix + name + L"=" + wide(link.at(key)));
    };
    field(L"SESSION", "session");
    field(L"PROJECT", "project");
    field(L"TOKEN", "token");
    field(L"PATH", "path");
    field(L"SHEET", "sheet");
    field(L"LIGHT_SCOPE", "lightScope");
    vars.push_back(prefix + L"LIGHT_OPACITY=" + std::to_wstring(link.at("lightOpacity").get<unsigned>()));
    vars.push_back(prefix + L"PORT=" + std::to_wstring(link.at("port").get<unsigned>()));
    std::sort(vars.begin(), vars.end(),
              [](const auto& a, const auto& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    std::vector<wchar_t> block;
    for (const auto& var : vars)
        block.insert(block.end(), var.c_str(), var.c_str() + var.size() + 1);
    block.push_back(0);
    return block;
}
}  // namespace

bool focus_editor(const std::string& session, const std::string& project) {
    for (auto it = editors.begin(); it != editors.end();)
        if (WaitForSingleObject(it->second.process.get(), 0) != WAIT_TIMEOUT)
            it = editors.erase(it);
        else
            ++it;
    auto it = editors.find(session);
    if (it == editors.end() || it->second.project != project)
        return false;
    EnumWindows(focus_window, LPARAM(GetProcessId(it->second.process.get())));
    return true;
}

bool launch_editor(const Json& link) try {
    std::wstring image(32768, 0);
    auto size = GetModuleFileNameW(nullptr, image.data(), DWORD(image.size()));
    if (!size || size >= image.size())
        return false;
    image.resize(size);
    // Both STAR.exe and the isolated extension host live in the distribution
    // root. Never execute a path supplied by an imported plugin preference.
    auto folder = fs::path(image).parent_path() / L"advanced-time-sheet";
    auto program = folder / L"AdvancedTimeSheet.exe";
    if (!fs::is_directory(fs::symlink_status(folder)) || !fs::is_regular_file(fs::symlink_status(program)))
        return false;
    auto command = L"\"" + program.wstring() + L"\" \"" + wide(link.at("path")) + L"\"";
    auto block = environment(link);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    auto ok = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT,
                             block.data(), folder.c_str(), &startup, &child);
    SecureZeroMemory(block.data(), block.size() * sizeof(wchar_t));
    if (!ok)
        return false;
    CloseHandle(child.hThread);
    editors.insert_or_assign(link.at("session").get<std::string>(),
                             Editor{Process(child.hProcess, CloseHandle), link.at("project").get<std::string>()});
    return true;
} catch (const std::exception&) {
    return false;
}
