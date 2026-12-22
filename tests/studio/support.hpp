#pragma once
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
namespace fs = std::filesystem;
inline void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void refused(F f, const char* message) {
    try {
        f();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}
struct Temporary {
    fs::path path;
    Temporary() {
        const auto root = fs::temp_directory_path();
        const auto prefix =
            "studio-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        // Concurrent UI tests can start on the same clock tick. Only the
        // process that created a directory may later remove it.
        for (unsigned i = 0; i < 1000; ++i) {
            path = root / (prefix + "-" + std::to_string(i));
            if (fs::create_directory(path))
                return;
        }
        throw std::runtime_error("Create temporary project");
    }
    ~Temporary() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};
