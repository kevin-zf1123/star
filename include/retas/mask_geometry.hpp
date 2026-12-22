#pragma once
#include "retas/fill.hpp"
#include "retas/viewport.hpp"
#include <limits>
#include <span>

namespace retas {
struct FilterToolRangeSettings;
struct MaskPoint {
    int x{}, y{};
    bool operator==(const MaskPoint&) const = default;
};
// CFilterTool PenType 0 stamps the one-bit temporary backing directly.
class StylosRangeBrush {
    MaskPoint down_, previous_;
    float pressure_{}, radius_{};
    bool variable_{}, stamped_{};
    double distance_{}, last_stamp_{};
    std::uint64_t work_{};
    StylosInputPlatform platform_;

public:
    StylosRangeBrush(ContinuousViewPoint owner_local, double pressure, float radius, bool variable,
                     StylosInputPlatform);
    StylosRangeBrush(ContinuousViewPoint owner_local, double pressure, const FilterToolRangeSettings&, bool metric,
                     double owner_dpi, int zoom_units, StylosInputPlatform);
    // Returns the union of this event's clipped stamp boxes, in backing pixels.
    Rect append(BinaryMask&, ContinuousViewPoint owner_local, double pressure, bool release);
};
enum class PolygonEdgeMode { HalfOpen, Inclusive };
// Native FillPolygon integer scanlines. Adds to the supplied mask. flag0
// uses half-open spans and skips horizontal replay; filter tools use flag1.
// Off-image rows retain their binary64 recurrence and count toward max_rows.
Rect mask_polygon(BinaryMask&, std::span<const MaskPoint>,
                  std::int64_t max_rows = std::numeric_limits<std::int64_t>::max(),
                  PolygonEdgeMode edge_mode = PolygonEdgeMode::Inclusive);
}  // namespace retas
