#pragma once
#include <array>
#include <cstdint>

namespace retas::studio {
// Stored in row-major order, from the top left of the paper.
enum class PaperAnchor : std::uint8_t { TopLeft, Top, TopRight, Left, Center, Right, BottomLeft, Bottom, BottomRight };

struct PaperAlignment {
    PaperAnchor light{PaperAnchor::Center};
    PaperAnchor video{PaperAnchor::Center};
    PaperAnchor image{PaperAnchor::Center};
    PaperAnchor track{PaperAnchor::Center};
    bool operator==(const PaperAlignment&) const = default;
};

// Pixel-aligned placement keeps a one-pixel stroke sharp. For odd margins
// the extra pixel lies on the right or bottom, even when clipping a larger cel.
constexpr std::array<int, 2> paper_offset(PaperAnchor anchor, int width, int height, int source_width, int source_height) {
    const auto position = static_cast<unsigned>(anchor);
    auto shift = [](unsigned axis, int excess) { return axis == 0 ? 0 : axis == 1 ? excess / 2 : excess; };
    return {shift(position % 3, width - source_width), shift(position / 3, height - source_height)};
}
}  // namespace retas::studio
