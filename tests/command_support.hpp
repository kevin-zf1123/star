#pragma once
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <format>
#include <stdexcept>
#include <string>
#include <vector>

namespace test_cli {
std::string utf8(const std::filesystem::path& path);
inline std::filesystem::path path(std::string_view s) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
std::string executable(const char* argv1);
std::string hex(std::string_view data);
std::string unhex(std::string_view data);
std::string repeated(std::string_view s, int count);
template <typename T> std::string number(T value, int base = 10) {
    if constexpr (std::is_floating_point_v<T>)
        return std::format("{:.6g}", value);
    else {
        char buffer[80];
        const auto [last, ec] = std::to_chars(buffer, buffer + sizeof(buffer), +value, base);
        if (ec != std::errc{})
            throw std::runtime_error("Cannot encode CLI argument");
        return {buffer, last};
    }
}

struct Arguments : std::vector<std::string> {
    using vector::vector;
    Arguments& operator<<(std::string value) {
        push_back(std::move(value));
        return *this;
    }
    Arguments& operator<<(const Arguments& values) {
        insert(end(), values.begin(), values.end());
        return *this;
    }
    Arguments& operator+=(const Arguments& values) { return *this << values; }
    bool contains(std::string_view value) const { return std::find(begin(), end(), value) != end(); }
    friend Arguments operator+(Arguments a, const Arguments& b) {
        a << b;
        return a;
    }
    std::size_t index(std::string_view s) const {
        const auto i = std::find(begin(), end(), s);
        if (i == end())
            throw std::out_of_range("Missing option " + std::string(s));
        return i - begin();
    }
    std::string join(std::string_view separator) const;
};

class TemporaryDirectory {
    std::filesystem::path root_;
    bool keep_{};

public:
    TemporaryDirectory();
    ~TemporaryDirectory();
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    void keep() { keep_ = true; }
    const std::filesystem::path& root() const { return root_; }
    std::string path() const { return utf8(root_); }
    std::string file(std::string_view name) const { return utf8(root_ / test_cli::path(name)); }
};

// A timeout, signal or launch failure always fails the test, independently
// of whether the command under test is expected to return an error code.
struct Result {
    int code;
    std::string out, error;
};
Result invoke(const std::string& program, const Arguments& args, const std::filesystem::path& cwd = {});
}  // namespace test_cli
