#pragma once
#include <filesystem>
#include <string>
#include <string_view>

namespace retas::studio {
namespace fs = std::filesystem;
inline std::string utf8(const fs::path& path) {
    auto u = path.u8string();
    return {reinterpret_cast<const char*>(u.data()), u.size()};
}
inline fs::path path_of(std::string_view s) {
    return fs::path(std::u8string(s.begin(), s.end()));
}
}  // namespace retas::studio
