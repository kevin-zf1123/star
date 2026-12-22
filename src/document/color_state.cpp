#include "retas/color_state.hpp"

namespace retas {
Pixel CurrentColorService::color(CurrentColorSlot slot) const {
    if (slot == CurrentColorSlot::Foreground)
        return state_.foreground;
    if (slot == CurrentColorSlot::Background)
        return state_.background;
    throw std::invalid_argument("Invalid current-color slot");
}
CurrentColorEvents CurrentColorService::set(CurrentColorSlot slot, Pixel value) {
    const auto previous = color(slot);
    if (!state_.use_alpha)
        value.a = 65535;
    if (slot == CurrentColorSlot::Foreground) {
        if (value == previous)
            return {};
        state_.foreground = value;
    } else
        state_.background = value;
    return {{3, 0}, 1};
}
CurrentColorEvents CurrentColorService::set_use_alpha(std::int32_t value) noexcept {
    state_.use_alpha = value;
    if (!value) {
        state_.foreground.a = 65535;
        state_.background.a = 65535;
        return {{3, 4}, 2};
    }
    return {{4, 0}, 1};
}
CurrentColorEvents CurrentColorService::set32(CurrentColorSlot slot, std::uint32_t value) {
    set(slot, Pixel::rgba8(value & 255, (value >> 8) & 255, (value >> 16) & 255, value >> 24));
    return {{3, 0}, 1};
}
CurrentColorEvents CurrentColorService::pick(const Palette80& palette, std::size_t index, CurrentColorSlot slot) {
    return set(slot, palette.entries.at(index));
}
CurrentColorEvents CurrentColorService::pick(const ColorChartData& chart, ColorChartPosition position,
                                             CurrentColorSlot slot) {
    return set(slot, chart.at(position).color);
}
bool CurrentColorService::assign(Palette80& palette, std::size_t index, CurrentColorSlot slot) const {
    auto& target = palette.entries.at(index);
    const auto value = color(slot);
    const bool changed = target != value;
    target = value;
    return changed;
}
bool CurrentColorService::assign(ColorChartDocument& chart, ColorChartPosition position, CurrentColorSlot slot,
                                 const std::string& label) const {
    return chart.copy_current_color(position, color(slot), label);
}
}  // namespace retas
