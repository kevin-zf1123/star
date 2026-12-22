#include "retas/capacity.hpp"
#include "retas/selection_tools.hpp"
#include "retas/document.hpp"
#include "../../document/selection/selection_source.hpp"
#include "../../document/selection/selection_raster.hpp"
#include "retas/fill.hpp"
#include "retas/numeric.hpp"
#include "retas/shape_tool.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace retas {
Point selection_ratio_point(Point anchor, Point cursor, double ratio) {
    if (!std::isfinite(ratio) || ratio <= 0 || !std::isfinite(cursor.x) || !std::isfinite(cursor.y) ||
        !std::isfinite(anchor.x) || !std::isfinite(anchor.y))
        throw std::invalid_argument("Invalid selection aspect ratio or point");
    cursor.y = anchor.y + std::copysign(std::abs(cursor.x - anchor.x) * ratio, cursor.y - anchor.y);
    if (!std::isfinite(cursor.y))
        throw std::invalid_argument("Selection aspect ratio exceeds coordinate domain");
    return cursor;
}
std::array<int, 2> selection_nudge_delta(int dx, int dy, int degrees, bool mx, bool my) {
    if ((dx && dy) || (!dx && !dy) ||
        (std::abs(std::int64_t(dx)) + std::abs(std::int64_t(dy)) != 1 &&
         std::abs(std::int64_t(dx)) + std::abs(std::int64_t(dy)) != 10))
        throw std::invalid_argument("Invalid selection arrow increment");
    degrees %= 360;
    const double phi = -double(degrees) * double(0.017453292f), c = std::cos(phi), s = std::sin(phi);
    double x = (c * dx - s * dy) * (mx ? -1 : 1), y = (s * dx + c * dy) * (my ? -1 : 1);
    const bool unit = std::abs(dx) + std::abs(dy) == 1;
    if (unit && (((-degrees + 382) / 45) & 1)) {
        x *= 1.5;
        y *= 1.5;
    }
    if (unit) {
        x = std::floor(x + .5);
        y = std::floor(y + .5);
    }
    // Quarter turns are exact in the SDK matrix; avoid libm residuals before
    // the integer overload's truncation on a ten-pixel key step.
    if (degrees % 90 == 0) {
        const auto turns = (degrees / 90 + 4) % 4;
        double a = dx, b = dy;
        if (turns == 1) {
            a = dy;
            b = -dx;
        } else if (turns == 2) {
            a = -dx;
            b = -dy;
        } else if (turns == 3) {
            a = -dy;
            b = dx;
        }
        x = a * (mx ? -1 : 1);
        y = b * (my ? -1 : 1);
    }
    return {int(x), int(y)};
}
SelectionShapeMask selection_shape_mask(const SelectRectSettings& settings, Point center, Point radii, float angle,
                                        const RegionSelection& carrier, int width, int height, double dpi) {
    if (settings.shape_type < 0 || settings.shape_type > 1)
        throw std::invalid_argument("Invalid rectangular selection shape");
    const auto size = selection_carrier_size(carrier, width, height);
    const auto raw = [](double value) {
        if (!std::isfinite(value) || std::abs(value) > 67108864)
            throw std::invalid_argument("Selection geometry exceeds raw16 domain");
        return int(value * 16);
    };
    ShapeToolSettings shape;
    shape.shape_type = settings.shape_type;
    shape.create_line = 0;
    shape.create_fill = 1;
    shape.fill_color = 0xffff000000000000ull;
    auto geometry = shape_fill_geometry(
        shape,
        {raw(center.x - carrier.origin[0]), raw(center.y - carrier.origin[1]), raw(radii.x), raw(radii.y), angle}, dpi);
    const auto output = render_vector_face_geometry(geometry, {size[0], size[1], 32, dpi, 16, {}, std::nullopt, 1});
    auto mask = std::make_shared<BinaryMask>(size[0], size[1]);
    const auto bounds = output.coverage.bounds();
    for (int y = bounds.y; y < std::int64_t(bounds.y) + bounds.height; ++y)
        for (int x = bounds.x; x < std::int64_t(bounds.x) + bounds.width; ++x)
            if (output.coverage.contains(x, y))
                mask->set(x, y);
    return {bounds, std::move(mask)};
}
namespace {
struct Area {
    std::int64_t left{}, top{}, right{}, bottom{};
    bool empty() const { return left >= right || top >= bottom; }
};
Area intersection(Area a, Area b) {
    return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
}
int integer(std::int64_t value) {
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
        throw std::invalid_argument("选择筛选坐标超出支持范围。");
    return int(value);
}
int side_pixels(const Length& length, double dpi) {
    using numeric_detail::binary64;
    double value{};
    if (length.unit == 4)
        return 0;
    if (!std::isfinite(length.value))
        throw std::invalid_argument("画稿边界长度无效。");
    switch (length.unit) {
    case 0:
        if (!std::isfinite(length.reference) || length.reference <= 0)
            throw std::invalid_argument("画稿边界分辨率无效。");
        value = binary64(binary64(length.value / length.reference) * dpi);
        break;
    case 1:
        value = binary64(binary64(dpi * length.value) * 0.3937007874015748);
        break;
    case 2:
        value = binary64(binary64(dpi * length.value) * 0.03937007874015748);
        break;
    case 3:
        value = binary64(dpi * length.value);
        break;
    case 5:
        value = binary64(binary64(dpi * length.value) * 0.01388888888888889);
        break;
    case 6:
        value = binary64(binary64(dpi * length.value) * 0.00984251968503937);
        break;
    default:
        throw std::invalid_argument("画稿边界长度单位尚未支持。");
    }
    const auto result = legacy_rt_double_to_int(value);
    if (!result)
        throw std::invalid_argument("画稿边界长度超出支持范围。");
    return *result;
}
bool white(Pixel p) {
    return p.r == 65535 && p.g == 65535 && p.b == 65535;
}
bool transparent(Pixel p, bool white_key) {
    return !p.a || (white_key && white(p));
}
std::uint32_t key32(Pixel p) {
    return (std::uint32_t(p.a >> 8) << 24) | (std::uint32_t(p.r >> 8) << 16) | (std::uint32_t(p.g >> 8) << 8) |
           (p.b >> 8);
}
bool exists(const Raster& image, int x, int y) {
    return image.contains(x, y) && image.tiles.contains({x / 256, y / 256});
}
Pixel fast_sample(const Raster& image, int x, int y) {
    if (!image.contains(x, y))
        throw std::invalid_argument("选择筛选采样超出目标范围。");
    const auto tile = image.tiles.find({x / 256, y / 256});
    if (tile == image.tiles.end() || !tile->second || tile->second->size() != image.tile_bytes())
        throw std::invalid_argument("选择筛选需要可读图块；原版缺失图块采样尚无安全契约。");
    return raster_stroke_surface_pixel(image, x, y);
}
bool primary_equal(Pixel a, Pixel b, int depth, bool white_key) {
    if (depth == 2 || depth == 16 || depth == 24)
        return false;
    if (depth == 1 || depth == 8)
        return a.a == b.a;
    if (depth == 32 && white_key && transparent(a, true) && transparent(b, true))
        return true;
    return (!a.a && !b.a) || a == b;
}
void validate_source(const Plane& plane) {
    if (plane.opaque || !plane.raster || !raster_stroke_surface_supported(*plane.raster) || plane.raster->width <= 0 ||
        plane.raster->height <= 0 || plane.raster->width > retas::capacity::extent ||
        plane.raster->height > retas::capacity::extent || !std::isfinite(plane.common.resolution) ||
        plane.common.resolution <= 0 || !std::isfinite(plane.raster->resolution) || plane.raster->resolution <= 0)
        throw std::invalid_argument("选择类型筛选需要可解码的 canonical 光栅目标。");
    for (const auto& [tile, bytes] : plane.raster->tiles)
        if (tile.x < 0 || tile.y < 0 || tile.x > (plane.raster->width - 1) / 256 ||
            tile.y > (plane.raster->height - 1) / 256 || !bytes || bytes->size() != plane.raster->tile_bytes())
            throw std::invalid_argument("选择筛选图块无效。");
}
}  // namespace
bool validate_selection_mask(const DocumentData& data, const RegionSelection& selection, int mode, Rect& bounds,
                             BinaryMask& input) {
    const auto* selected_plane = data.active_plane();
    if (mode && selected_plane && (selected_plane->family & 0xf0000000u) == 0x20000000u) {
        const auto source = selection_detail::query_data(data);
        return validate_selection_mask(source, selection, mode, bounds, input);
    }
    if (mode < 0 || mode > 3)
        throw std::invalid_argument("选择类型无效。");
    if (!mode)
        return true;
    if (data.current_layer < 0 || data.current_layer >= int(data.layers.size()))
        return true;
    const auto& owner = data.layers[std::size_t(data.current_layer)];
    if (owner.family == 0x12000200 || owner.family == 0x14002000 || !(owner.family & 0x30000000u))
        return true;
    if (!(owner.family & 0x10000000u) || owner.opaque)
        throw std::invalid_argument("此图层的内嵌选择筛选目标尚未接入。");
    const auto* target = data.active_plane();
    if (!target)
        return true;
    const auto dpi = data.base.dpi;
    if (!std::isfinite(dpi) || dpi <= 0 || !std::isfinite(owner.common.resolution) || owner.common.resolution <= 0)
        throw std::invalid_argument("选择目标分辨率无效。");
    validate_source(*target);
    const auto& primary = *target->raster;
    const Raster* companion{};
    if (target->family == 0x12100001 || target->family == 0x12400001) {
        const std::uint32_t family = owner.family == 0x11000800   ? 0x11110002
                                     : owner.family == 0x10040000 ? 0x11410001
                                                                  : 0;
        if (family)
            for (const auto& plane : owner.planes)
                if (plane.family == family && plane.common.flags[1]) {
                    validate_source(plane);
                    if (plane.raster->width != primary.width || plane.raster->height != primary.height)
                        throw std::invalid_argument("不同尺寸的伴随平面选择筛选尚未接入。");
                    companion = &*plane.raster;
                    break;
                }
    }
    const auto carrier = selection_carrier_size(selection, data.base.width(), data.base.height());
    if (input.width() != carrier[0] || input.height() != carrier[1])
        throw std::invalid_argument("选择筛选遮罩尺寸不一致。");
    const auto dx = std::int64_t(selection.origin[0]) - owner.common.x,
               dy = std::int64_t(selection.origin[1]) - owner.common.y;
    const Area candidate{bounds.x, bounds.y, std::int64_t(bounds.x) + std::max(0, bounds.width),
                         std::int64_t(bounds.y) + std::max(0, bounds.height)};
    const auto admitted =
        intersection(candidate, {-std::int64_t(selection.origin[0]), -std::int64_t(selection.origin[1]),
                                 std::int64_t(data.base.width()) - selection.origin[0],
                                 std::int64_t(data.base.height()) - selection.origin[1]});
    if (admitted.empty())
        return false;
    const Area expanded{admitted.left + dx - 1, admitted.top + dy - 1, admitted.right + dx + 1,
                        admitted.bottom + dy + 1};
    const Area inner{std::int64_t(side_pixels(data.base.lengths[6], dpi)) - owner.common.x,
                     std::int64_t(side_pixels(data.base.lengths[7], dpi)) - owner.common.y,
                     std::int64_t(data.base.width()) - side_pixels(data.base.lengths[8], dpi) - owner.common.x,
                     std::int64_t(data.base.height()) - side_pixels(data.base.lengths[9], dpi) - owner.common.y};
    auto active = intersection(inner, expanded);
    if (active.empty())
        active = intersection({0, 0, primary.width, primary.height}, expanded);
    if (active.empty())
        return false;
    const int left = integer(active.left), top = integer(active.top), width = integer(active.right - active.left),
              height = integer(active.bottom - active.top);
    (void)integer(active.right);
    (void)integer(active.bottom);
    if (std::uint64_t(width) * height > retas::capacity::pixels)
        throw std::invalid_argument("选择筛选范围过大。");
    BinaryMask original(width, height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const auto sx = active.left + x - dx, sy = active.top + y - dy;
            if (sx >= 0 && sy >= 0 && sx < input.width() && sy < input.height() && input.test(int(sx), int(sy)))
                original.set(x, y);
        }
    auto remaining = original;
    BinaryMask visited(width, height);
    std::vector<std::array<int, 2>> frontier;
    std::uint64_t budget = retas::capacity::counter;
    const auto spend = [&] {
        if (!budget--)
            throw std::invalid_argument("选择筛选计算量过大，请缩小选择范围。");
    };
    constexpr std::array<std::array<int, 2>, 4> neighbors{{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}};
    const auto edge = [&](int x, int y) {
        for (const auto d : neighbors)
            if (original.contains(x + d[0], y + d[1]) && !original.test(x + d[0], y + d[1]))
                return true;
        return false;
    };
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            spend();
            if (!remaining.test(x, y) || !original.test(x, y) || !edge(x, y))
                continue;
            const auto optional = companion ? key32(fast_sample(*companion, left + x, top + y)) : 0u;
            const bool cached = (optional >> 24) != 0 && (optional & 0xffffff) != 0xffffff;
            if (cached && mode == 2)
                continue;
            Pixel seed{};
            if (!cached) {
                seed = fast_sample(primary, left + x, top + y);
                if ((mode == 2 && !selection_detail::transparent(primary, left + x, top + y, false)) ||
                    (mode == 3 && selection_detail::transparent(primary, left + x, top + y, false)))
                    continue;
            }
            const auto condition = [&](int px, int py) {
                spend();
                if (!remaining.test(px, py))
                    return false;
                if (cached)
                    return key32(fast_sample(*companion, left + px, top + py)) == optional;
                if (companion && exists(*companion, left + px, top + py) &&
                    !selection_detail::transparent(*companion, left + px, top + py, true))
                    return false;
                return primary_equal(seed, fast_sample(primary, left + px, top + py), primary.depth,
                                     target->common.opacity_mode == 5);
            };
            const bool value = condition(x, y);
            frontier.clear();
            frontier.push_back({x, y});
            int component_left = x, component_top = y, component_right = x + 1, component_bottom = y + 1;
            const auto matches = [&](int xx, int yy) { return !visited.test(xx, yy) && condition(xx, yy) == value; };
            while (!frontier.empty()) {
                const auto p = frontier.back();
                frontier.pop_back();
                if (visited.test(p[0], p[1]))
                    continue;
                int begin = p[0], end = p[0] + 1;
                while (begin > 0 && matches(begin - 1, p[1]))
                    --begin;
                while (end < width && matches(end, p[1]))
                    ++end;
                for (int xx = begin; xx < end; ++xx)
                    visited.set(xx, p[1]);
                component_left = std::min(component_left, begin);
                component_right = std::max(component_right, end);
                component_top = std::min(component_top, p[1]);
                component_bottom = std::max(component_bottom, p[1] + 1);
                for (int yy : {p[1] - 1, p[1] + 1})
                    if (yy >= 0 && yy < height) {
                        for (int xx = begin; xx < end;) {
                            if (!matches(xx, yy)) {
                                ++xx;
                                continue;
                            }
                            // One frontier entry per span keeps uniform selections compact.
                            if (frontier.size() >= frontier.max_size())
                                throw std::invalid_argument("选择筛选边界过于复杂。");
                            frontier.push_back({xx, yy});
                            do {
                                ++xx;
                            } while (xx < end && matches(xx, yy));
                        }
                    }
            }
            for (int yy = component_top; yy < component_bottom; ++yy)
                for (int xx = component_left; xx < component_right; ++xx) {
                    spend();
                    if (visited.test(xx, yy)) {
                        remaining.set(xx, yy, false);
                        visited.set(xx, yy, false);
                    }
                }
        }
    if (mode == 2 || mode == 3) {
        const auto scan = intersection(active, {0, 0, primary.width, primary.height});
        for (auto y = scan.top; y < scan.bottom; ++y)
            for (auto x = scan.left; x < scan.right; ++x) {
                spend();
                const int xx = int(x), yy = int(y);
                if (!remaining.test(xx - left, yy - top))
                    continue;
                const bool main_ink = exists(primary, xx, yy) &&
                                      !selection_detail::transparent(primary, xx, yy, target->common.opacity_mode == 5);
                const bool other_ink =
                    companion && exists(*companion, xx, yy) && !selection_detail::transparent(*companion, xx, yy, true);
                if (mode == 2 ? (main_ink || other_ink) : !(main_ink || other_ink))
                    remaining.set(xx - left, yy - top, false);
            }
    }
    const auto extent = remaining.extent({0, 0, width, height});
    if (extent.width <= 0 || extent.height <= 0)
        return false;
    const Rect result{integer(std::int64_t(left) + extent.x - dx), integer(std::int64_t(top) + extent.y - dy),
                      extent.width, extent.height};
    BinaryMask output(input.width(), input.height());
    // sub_5FBC80 destroys the input backing, then sub_5F57D0 write-locks
    // every destination block intersecting the mapped tight result rectangle.
    // Even a block containing only holes is materialized; there is no final
    // Copy/Optimize pass and no preservation of old out-of-region blocks.
    const auto mapped = intersection(
        {result.x, result.y, std::int64_t(result.x) + result.width, std::int64_t(result.y) + result.height},
        {0, 0, output.width(), output.height()});
    if (!mapped.empty())
        for (int ty = int(mapped.top / 256); ty <= int((mapped.bottom - 1) / 256); ++ty)
            for (int tx = int(mapped.left / 256); tx <= int((mapped.right - 1) / 256); ++tx)
                output.materialize_block(tx, ty);
    for (int y = extent.y; y < extent.y + extent.height; ++y)
        for (int x = extent.x; x < extent.x + extent.width; ++x)
            if (remaining.test(x, y)) {
                const auto sx = std::int64_t(left) + x - dx, sy = std::int64_t(top) + y - dy;
                if (sx >= 0 && sy >= 0 && sx < output.width() && sy < output.height())
                    output.set(int(sx), int(sy));
            }
    input = std::move(output);
    bounds = result;
    return true;
}
}  // namespace retas
