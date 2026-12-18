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
        path = fs::temp_directory_path() /
               ("studio-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        if (!fs::create_directory(path))
            throw std::runtime_error("Create temporary project");
    }
    ~Temporary() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};
