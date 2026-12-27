#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>
namespace retas::studio {
// Keep UTF-8 boundaries intact when wrapping localized help. A long unbroken
// name can span multiple lines even when the form is in the compact layout.
inline std::vector<std::string> help_lines(std::string_view text, float width) {
    std::vector<std::string> lines;
    while (!text.empty()) {
        size_t next = 0, last = 0;
        float used = 0;
        while (next < text.size() && text[next] != '\n') {
            const auto ch = static_cast<unsigned char>(text[next]);
            const auto length = ch < 0x80 ? 1u : ch < 0xe0 ? 2u : ch < 0xf0 ? 3u : 4u;
            used += ch < 0x80 ? (ch == ' ' ? 4.f : 7.f) : 13.f;
            if (next && used > width)
                break;
            next = std::min(text.size(), next + length);
            if (ch == ' ' || ch >= 0x80)
                last = next;
        }
        if (next < text.size() && text[next] != '\n' && last)
            next = last;
        lines.emplace_back(text.substr(0, next));
        text.remove_prefix(next);
        while (text.starts_with(" "))
            text.remove_prefix(1);
        if (text.starts_with("\n"))
            text.remove_prefix(1);
    }
    return lines;
}
}  // namespace retas::studio
