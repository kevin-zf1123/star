#include "command_support.hpp"
#include <chrono>
#include <fstream>
#include <random>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace test_cli {
std::string utf8(const std::filesystem::path& p) {
    const auto text = p.u8string();
    return {text.begin(), text.end()};
}
std::string executable(const char* argv1) {
#ifdef _WIN32
    int count{};
    auto values = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!values || count < 2)
        throw std::runtime_error("Missing program path");
    auto name = utf8(values[1]);
    LocalFree(values);
    return name;
#else
    return argv1;
#endif
}
std::string hex(std::string_view data) {
    std::string result;
    const char* digits = "0123456789abcdef";
    for (unsigned char byte : data) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}
std::string unhex(std::string_view data) {
    if (data.size() % 2)
        throw std::invalid_argument("Odd fixture length");
    std::string result;
    for (auto p = data.data(), end = p + data.size(); p != end; p += 2) {
        unsigned byte{};
        auto [last, ec] = std::from_chars(p, p + 2, byte, 16);
        if (last != p + 2 || ec != std::errc{})
            throw std::invalid_argument("Invalid fixture byte");
        result += char(byte);
    }
    return result;
}
std::string repeated(std::string_view s, int count) {
    std::string text;
    for (int i = 0; i < count; ++i)
        text += s;
    return text;
}
std::string Arguments::join(std::string_view separator) const {
    std::string text;
    for (const auto& arg : *this) {
        if (!text.empty())
            text += separator;
        text += arg;
    }
    return text;
}
TemporaryDirectory::TemporaryDirectory() {
    // Production normalizes output paths, including the /var alias on macOS.
    const auto parent = std::filesystem::canonical(std::filesystem::temp_directory_path());
    std::random_device random;
    for (int i = 0; i < 64; ++i) {
        root_ = parent / std::format("star-test-{:08x}{:08x}", random(), random());
        if (std::filesystem::create_directory(root_))
            return;
    }
    throw std::runtime_error("Cannot allocate scratch directory");
}
TemporaryDirectory::~TemporaryDirectory() {
    std::error_code error;
    if (!keep_)
        std::filesystem::remove_all(root_, error);
}
namespace {
std::string read_output(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot read CLI output");
    return {std::istreambuf_iterator<char>(input), {}};
}
#ifdef _WIN32
struct Handle {
    HANDLE value;
    ~Handle() {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};
// Quote each argument for the Windows C runtime, including empty arguments,
// literal double quotes and trailing runs of backslashes.
std::wstring quote(std::wstring_view s) {
    std::wstring text = L"\"";
    std::size_t slashes{};
    for (auto ch : s) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        text.append(ch == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        text += ch;
        slashes = 0;
    }
    text.append(2 * slashes, L'\\');
    return text + L'"';
}
#else
struct Descriptor {
    int value;
    ~Descriptor() {
        if (value >= 0)
            close(value);
    }
};
#endif
}  // namespace
Result invoke(const std::string& program, const Arguments& args, const std::filesystem::path& cwd) {
    TemporaryDirectory temp;
    const auto out = temp.root() / "out", err = temp.root() / "err";
    int code{};
#ifdef _WIN32
    const auto exe = path(program);
    std::wstring command = quote(exe.native());
    for (const auto& s : args)
        command += L" " + quote(path(s).native());
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
    Handle output{CreateFileW(out.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &attributes, CREATE_NEW, 0, nullptr)};
    Handle errors{CreateFileW(err.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &attributes, CREATE_NEW, 0, nullptr)};
    Handle input{
        CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes, OPEN_EXISTING, 0, nullptr)};
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdOutput = output.value;
    start.hStdError = errors.value;
    start.hStdInput = input.value;
    PROCESS_INFORMATION child{};
    if (output.value == INVALID_HANDLE_VALUE || errors.value == INVALID_HANDLE_VALUE ||
        input.value == INVALID_HANDLE_VALUE ||
        !CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                        cwd.empty() ? nullptr : cwd.c_str(), &start, &child))
        throw std::runtime_error("Cannot launch CLI, Windows error " + std::to_string(GetLastError()));
    Handle process{child.hProcess}, thread{child.hThread};
    if (WaitForSingleObject(process.value, 30000) != WAIT_OBJECT_0) {
        TerminateProcess(process.value, 1);
        WaitForSingleObject(process.value, 5000);
        throw std::runtime_error("CLI timeout");
    }
    DWORD status{};
    if (!GetExitCodeProcess(process.value, &status) || status >= 0x80000000u)
        throw std::runtime_error("Abnormal CLI termination " + std::to_string(status));
    code = int(status);
    CloseHandle(output.value);
    CloseHandle(errors.value);
    output.value = errors.value = nullptr;
#else
    std::vector<char*> argv{const_cast<char*>(program.c_str())};
    for (auto& arg : args)
        argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    Descriptor output{open(out.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600)};
    Descriptor errors{open(err.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600)};
    Descriptor input{open("/dev/null", O_RDONLY | O_CLOEXEC)};
    if (output.value < 0 || errors.value < 0 || input.value < 0)
        throw std::runtime_error("Cannot redirect CLI output");
    auto* const executable = program.c_str();
    auto* const directory = cwd.empty() ? nullptr : cwd.c_str();
    auto* const values = argv.data();
    const auto pid = fork();
    if (pid < 0)
        throw std::runtime_error("Cannot fork CLI");
    if (pid == 0) {
        if ((directory && chdir(directory)) || dup2(input.value, 0) < 0 || dup2(output.value, 1) < 0 ||
            dup2(errors.value, 2) < 0)
            _exit(126);
        execv(executable, values);
        _exit(127);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    int status{};
    for (;;) {
        const auto rc = waitpid(pid, &status, WNOHANG);
        if (rc == pid)
            break;
        if (rc < 0 && errno != EINTR)
            throw std::runtime_error("Cannot collect CLI exit status");
        if (std::chrono::steady_clock::now() >= deadline) {
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            throw std::runtime_error("CLI timeout");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) >= 126)
        throw std::runtime_error("CLI failed to start or crashed: " + read_output(err));
    code = WEXITSTATUS(status);
#endif
    return {code, read_output(out), read_output(err)};
}
}  // namespace test_cli
