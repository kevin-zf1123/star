#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace retas::studio {
// All measurements are in canvas pixels. Keep the half-pixel centre of an
// odd-sized CSP page when computing its four independent margins.
struct AnimationPaper {
    struct Box {
        double x{}, y{}, width{}, height{};
    };
    double width{1920}, height{1080};
    double drawing_width{1920}, drawing_height{1080};
    double offset_x{}, offset_y{};
    std::array<double, 4> margins{}, safe{};  // left, top, right, bottom
    unsigned anchor{4};                       // row-major from top left
    bool drawing{true}, action{}, show{true}, show_action{true};
    unsigned designation{1};
    std::uint32_t flags{0x10002};
    bool operator==(const AnimationPaper&) const = default;
    Box drawing_box() const {
        return {margins[0], margins[1], drawing ? drawing_width : width, drawing ? drawing_height : height};
    }
    Box base_box() const {
        auto b = drawing_box();
        return {b.x + (b.width - width) * (anchor % 3) * .5 + (drawing ? offset_x : 0),
                b.y + (b.height - height) * (anchor / 3) * .5 + (drawing ? offset_y : 0), width, height};
    }
    Box action_box() const {
        auto b = base_box();
        return {b.x + safe[0], b.y + safe[1], b.width - safe[0] - safe[2], b.height - safe[1] - safe[3]};
    }
    double paper_width() const {
        auto b = drawing_box();
        return b.x + b.width + margins[2];
    }
    double paper_height() const {
        auto b = drawing_box();
        return b.y + b.height + margins[3];
    }
    bool valid() const {
        auto dimension = [](double n) { return n > 0 && n <= 65535 && std::isfinite(n); };
        auto distance = [](double n) { return std::isfinite(n) && std::abs(n) <= 65535; };
        auto inner = action_box();
        return anchor < 9 && designation <= 1 && dimension(width) && dimension(height) && dimension(drawing_width) &&
               dimension(drawing_height) && distance(offset_x) && distance(offset_y) &&
               std::ranges::all_of(margins, distance) && std::ranges::all_of(safe, distance) &&
               dimension(paper_width()) && dimension(paper_height()) &&
               (!action || (inner.width > 0 && inner.height > 0));
    }
};
}  // namespace retas::studio
