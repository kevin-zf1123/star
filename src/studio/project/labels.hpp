#pragma once
#include <charconv>
#include <optional>
#include <string>
#include <string_view>

namespace retas::studio {
inline std::string ascii_lower(std::string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z')
            c = char(c + 'a' - 'A');
    return s;
}
inline std::optional<unsigned> drawing_number(std::string_view s) {
    if (s.empty())
        return {};
    unsigned value{};
    const auto [p, err] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (err != std::errc{} || p != s.data() + s.size())
        return {};
    return value;
}
inline std::optional<std::string> animation_alias(std::string_view label) {
    auto digits = label.find_first_not_of("0123456789");
    if (digits == label.npos)
        digits = label.size();
    const auto suffix = label.substr(digits);
    if (!digits || suffix.size() > 2 ||
        suffix.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ+-") != suffix.npos)
        return {};
    auto n = drawing_number(label.substr(0, digits));
    if (!n || !*n || *n > 6000)
        return {};
    return std::to_string(*n) + ascii_lower(std::string(suffix));
}
inline bool number_less(std::string_view a, std::string_view b) {
    auto take = [](std::string_view s) { return s.substr(0, s.find_first_not_of("0123456789")); };
    auto left = take(a), right = take(b);
    if (!left.empty() && !right.empty()) {
        auto tail_a = a.substr(left.size()), tail_b = b.substr(right.size());
        while (left.starts_with('0'))
            left.remove_prefix(1);
        while (right.starts_with('0'))
            right.remove_prefix(1);
        if (left.size() != right.size())
            return left.size() < right.size();
        if (left != right)
            return left < right;
        if (tail_a != tail_b)
            return tail_a < tail_b;
    }
    return a < b;
}
// ATS Symbols.IsDrawing accepts alphanumeric and kana numbers, an optional
// decimal subdivision with letter suffix, then any number of redraw marks.
inline bool portable_label(std::string_view value) {
    while (value.ends_with('\''))
        value.remove_suffix(1);
    auto dot = value.find('.');
    if (dot != value.npos) {
        auto fraction = value.substr(dot + 1);
        auto digits = fraction.find_first_not_of("0123456789");
        if (fraction.empty() || !digits ||
            (digits != fraction.npos &&
             fraction.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ", digits) !=
                 fraction.npos))
            return false;
        value = value.substr(0, dot);
    }
    if (value.empty())
        return false;
    for (std::size_t i = 0; i < value.size();) {
        auto c = static_cast<unsigned char>(value[i++]);
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
            continue;
        if (c != 0xe3 || i + 1 >= value.size())
            return false;
        auto b = static_cast<unsigned char>(value[i++]);
        auto last = static_cast<unsigned char>(value[i++]);
        if ((b & 0xc0) != 0x80 || (last & 0xc0) != 0x80)
            return false;
        const auto kana = 0x3000 + ((b & 63) << 6) + (last & 63);
        if (!((kana >= 0x3041 && kana <= 0x3096) || (kana >= 0x30a1 && kana <= 0x30fa)))
            return false;
    }
    return true;
}
}  // namespace retas::studio
