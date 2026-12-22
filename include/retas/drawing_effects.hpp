#pragma once
#include <array>
namespace retas {
// Coordinates are drawing pixels. The top of the circle is zero degrees.
// An arc is attached to a specific text plane, not the user's current tool.
struct TextArc {
    unsigned radius{100}, start{}, sweep{360};
    bool inward{}, justify{};
    bool valid() const noexcept { return radius >= 1 && radius <= 65535 && start < 360 && sweep >= 1 && sweep <= 360; }
    bool operator==(const TextArc&) const = default;
};
struct ScreenTone {
    enum class Shape : unsigned { Dots, Lines, Diamonds, Crosses };
    enum class Source : unsigned { Fixed, Brightness, Alpha };
    bool enabled{};
    Shape shape{};
    Source source{};
    unsigned frequency{30}, density{50}, degrees{45};
    std::array<int, 2> offset{};
    bool valid() const noexcept {
        return shape <= Shape::Crosses && source <= Source::Alpha && frequency >= 1 && frequency <= 240 &&
               density <= 100 && degrees < 180;
    }
    bool operator==(const ScreenTone&) const = default;
};
}  // namespace retas
