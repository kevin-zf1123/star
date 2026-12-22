#pragma once
#include <algorithm>
#include "batch_text.hpp"
#include <filesystem>
#include <stdexcept>
#ifdef _WIN32
#include "batch_windows.hpp"
#endif

namespace retas::batch_path_detail {
inline std::filesystem::path safe_path(const std::filesystem::path& requested, bool unicode = false) {
    const auto text = batch_text_detail::utf8(requested);
    if (std::any_of(text.begin(), text.end(),
                    [unicode](unsigned char c) { return c == 0 || c == 13 || (!unicode && c > 127); }))
        throw std::invalid_argument("BatchSet typed text requires ASCII without NUL/CR");
    if (unicode)
        (void)batch_text_detail::decode(text, {65001});
    if (requested.empty())
        throw std::invalid_argument("Empty batch path");
    const auto path = std::filesystem::absolute(requested).lexically_normal();
#ifdef _WIN32
    batch_windows::path_components(path);
#endif
    std::filesystem::path part;
    for (const auto& c : path) {
        part /= c;
        const auto state = std::filesystem::symlink_status(part);
        if (std::filesystem::is_symlink(state)) {
            const auto target = std::filesystem::read_symlink(part);
            const bool system = (part == "/tmp" && (target == "private/tmp" || target == "/private/tmp")) ||
                                (part == "/var" && (target == "private/var" || target == "/private/var"));
            if (!system)
                throw std::invalid_argument("Batch caller symlink is unsupported");
        }
    }
    return std::filesystem::weakly_canonical(path);
}
}  // namespace retas::batch_path_detail
