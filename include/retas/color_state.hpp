#pragma once
#include "color_chart.hpp"
#include "palette.hpp"

namespace retas {
// Native RCRgbColor64/PFF packing; independent of BGRA raster storage.
constexpr std::uint64_t color_state_word(Pixel p) noexcept {
    return std::uint64_t(p.r) | (std::uint64_t(p.g) << 16) | (std::uint64_t(p.b) << 32) | (std::uint64_t(p.a) << 48);
}
constexpr Pixel color_state_pixel(std::uint64_t p) noexcept {
    return {std::uint16_t(p), std::uint16_t(p >> 16), std::uint16_t(p >> 32), std::uint16_t(p >> 48)};
}
struct CurrentColorState {
    Pixel foreground{0, 0, 0, 65535}, background{65535, 65535, 65535, 65535};
    std::int32_t use_alpha{};
    bool operator==(const CurrentColorState&) const = default;
};
enum class CurrentColorSlot { Foreground, Background };
struct CurrentColorEvents {
    // Original application messages, in publication order. The caller dispatches
    // them after the complete state mutation; the core invokes no callbacks.
    std::array<int, 2> messages{};
    unsigned count{};
    bool operator==(const CurrentColorEvents&) const = default;
};
class CurrentColorService {
    CurrentColorState state_;

public:
    explicit CurrentColorService(CurrentColorState state = {}) : state_(state) {}
    const CurrentColorState& state() const noexcept { return state_; }
    Pixel color(CurrentColorSlot) const;
    CurrentColorEvents set(CurrentColorSlot, Pixel);
    // Native byte-color AABBGGRR writers always publish message3, including
    // an unchanged foreground. Each byte expands to a 16-bit lane by *257.
    CurrentColorEvents set32(CurrentColorSlot, std::uint32_t);
    CurrentColorEvents set_use_alpha(std::int32_t value) noexcept;
    CurrentColorEvents pick(const Palette80&, std::size_t index, CurrentColorSlot);
    CurrentColorEvents pick(const ColorChartData&, ColorChartPosition, CurrentColorSlot);
    bool assign(Palette80&, std::size_t index, CurrentColorSlot) const;
    // Chart mode bit4 inhibits current-color-to-item editing. The name remains
    // unchanged; accepted edits use the Chart document's own typed history.
    bool assign(ColorChartDocument&, ColorChartPosition, CurrentColorSlot,
                const std::string& label = "Set chart color") const;
};
}  // namespace retas
