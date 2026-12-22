#pragma once
#include <charconv>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

namespace retas::studio::rgb_hex {
inline std::string hex(unsigned rgb) {
    char text[8];
    std::snprintf(text, sizeof(text), "#%06X", rgb & 0xffffff);
    return text;
}
inline std::optional<unsigned> parse_color(std::string_view value) {
    if (value.starts_with('#'))
        value.remove_prefix(1);
    if (value.size() != 6)
        return {};
    unsigned rgb{};
    auto [end, err] = std::from_chars(value.data(), value.data() + value.size(), rgb, 16);
    if (err != std::errc{} || end != value.data() + value.size())
        return {};
    return rgb;
}
}  // namespace retas::studio::rgb_hex
