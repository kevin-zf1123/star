#pragma once
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace retas::cli_detail {
// Floating-point from_chars requires a newer runtime than our Apple targets.
// Use the classic locale on all hosts and consume exactly one entire argument.
template <class T> T number(std::string_view text) {
    T value{};
    if constexpr (std::is_floating_point_v<T>) {
        std::istringstream input{std::string(text)};
        input.imbue(std::locale::classic());
        if (text.starts_with('+') || !(input >> std::noskipws >> value) || !input.eof() || !std::isfinite(value))
            throw std::invalid_argument("Invalid floating-point argument");
    } else {
        const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (ec != std::errc{} || ptr != text.data() + text.size())
            throw std::invalid_argument("Invalid numeric argument");
    }
    return value;
}
}  // namespace retas::cli_detail
