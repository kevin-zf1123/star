#include "retas/capacity.hpp"
#include "../document/shadow_joint.hpp"
#include "../vector/vector_native_mask_scope.hpp"
#include "vector/stylos_filter_range.hpp"
#include "../vector/geometry/vector_temporary_coordinates.hpp"
#include "retas/joint_line.hpp"
#include "../canvas/raster/native_offscreen.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/numeric.hpp"
#include "../vector/edit/vector_joint_line.hpp"
#include "../document/modal_document_guard.hpp"
#include "../vector/vector_tool_output_admission.hpp"
#include "../vector/edit/vector_joint_region.hpp"
#include "../vector/geometry/vector_mask_region.hpp"
#include "../vector/geometry/vector_mask_contour.hpp"
#include "../vector/geometry/vector_boundary_gap.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
using P = MaskPoint;
bool same_length(const Length& a, const Length& b) {
    return a.unit == b.unit && std::bit_cast<std::uint64_t>(a.value) == std::bit_cast<std::uint64_t>(b.value) &&
           std::bit_cast<std::uint64_t>(a.reference) == std::bit_cast<std::uint64_t>(b.reference);
}
bool same_common(const CommonElement& a, const CommonElement& b) {
    return a.width == b.width && a.height == b.height && a.depth == b.depth &&
           std::bit_cast<std::uint64_t>(a.resolution) == std::bit_cast<std::uint64_t>(b.resolution) &&
           a.flags == b.flags && a.color == b.color && a.x == b.x && a.y == b.y &&
           same_length(a.position[0], b.position[0]) && same_length(a.position[1], b.position[1]) &&
           a.opacity == b.opacity && a.opacity_mode == b.opacity_mode && a.field_14 == b.field_14 && a.name == b.name &&
           a.suffix == b.suffix;
}
bool same_owner(const Layer& l, const Layer& source) {
    if (l.opaque != source.opaque || l.family != source.family || !same_common(l.common, source.common) ||
        l.specific != source.specific || l.suffix != source.suffix || l.plane_suffix != source.plane_suffix ||
        l.opaque_record != source.opaque_record || l.current_plane != source.current_plane ||
        l.planes.size() != source.planes.size() || l.runtime_vector_high_water != source.runtime_vector_high_water ||
        !vector_runtime_detail::face_colors_equal(l, source) ||
        l.runtime_vector_cache_present != source.runtime_vector_cache_present)
        return false;
    for (std::size_t i = 0; i < l.planes.size(); ++i) {
        const auto& p = l.planes[i];
        const auto& q = source.planes[i];
        if (p.opaque != q.opaque || p.family != q.family || !same_common(p.common, q.common) ||
            p.specific != q.specific || p.suffix != q.suffix || p.opaque_record != q.opaque_record ||
            p.raster.has_value() != q.raster.has_value())
            return false;
    }
    return true;
}
void capture_gate(const DocumentData& d, const RegionSelection& selection) {
    std::uint64_t storage{};
    vector_joint_region_detail::reserve_capture(d, storage);
    if (selection.mask) {
        const auto w = selection.mask->width(), h = selection.mask->height();
        if (w < 0 || h < 0 || w > retas::capacity::extent || h > retas::capacity::extent ||
            std::uint64_t(w) * h > retas::capacity::pixels)
            throw std::length_error("JointLine captured mask work limit");
        const auto columns = std::uint64_t(w), rows = std::uint64_t(h);
        const auto bytes = ((columns + 31) / 32) * rows * 4 + ((columns + 255) / 256) * ((rows + 255) / 256);
        if (2 * bytes > retas::capacity::bytes - storage)
            throw std::length_error("JointLine frozen mask staging storage limit");
        storage += 2 * bytes;
    }
}

bool same_mask(const BinaryMask& a, const BinaryMask& b) {
    if (a.width() != b.width() || a.height() != b.height())
        return false;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            if (a.test(x, y) != b.test(x, y))
                return false;
    for (int y = 0; y < (a.height() + 255) / 256; ++y)
        for (int x = 0; x < (a.width() + 255) / 256; ++x)
            if (a.block_present(x, y) != b.block_present(x, y))
                return false;
    return true;
}
void publish_paint(Document& document, DocumentData&& prepared, JointLineResult& result, const Layer& source,
                   std::uint64_t generation, std::uint64_t selection_generation, const RegionSelection& selection,
                   std::stop_token stop, const BinaryMask* frozen_mask = nullptr) {
    const auto current = [&] {
        return document.state_generation() == generation &&
               document.region_selection_generation() == selection_generation &&
               document.region_selection == selection && document.data.current_layer == prepared.current_layer &&
               prepared.current_layer >= 0 && prepared.current_layer < int(document.data.layers.size()) &&
               same_owner(document.data.layers[std::size_t(prepared.current_layer)], source) &&
               (!frozen_mask ||
                (document.region_selection.mask && same_mask(*document.region_selection.mask, *frozen_mask)));
    };
    if (!current())
        throw std::runtime_error("JointLine Paint source changed before publication");
    if (stop.stop_requested())
        throw std::runtime_error("JointLine Paint publication cancelled");
    const bool capture =
        (result.performed || result.storage_changed) && result.dirty.width > 0 && result.dirty.height > 0;
    if (capture)
        document.transact(
            "Joint line",
            [&](DocumentData& data) {
                if (!current() || stop.stop_requested())
                    throw std::runtime_error("JointLine Paint publication interrupted");
                data = std::move(prepared);
                if (stop.stop_requested())
                    throw std::runtime_error("JointLine Paint publication cancelled");
            },
            HistorySelection::PreserveCurrent);
    else
        document.publish_prepared_without_history(std::move(prepared), generation, stop);
    result.history_recorded = capture;
}
struct Area {
    int left{}, top{}, right{}, bottom{};
    bool empty() const { return left >= right || top >= bottom; }
    bool contains(P p) const { return p.x >= left && p.x < right && p.y >= top && p.y < bottom; }
};
Area clip(Rect r, const Raster& image, int expand = 0) {
    return {int(std::clamp<std::int64_t>(std::int64_t(r.x) - expand, 0, image.width)),
            int(std::clamp<std::int64_t>(std::int64_t(r.y) - expand, 0, image.height)),
            int(std::clamp<std::int64_t>(std::int64_t(r.x) + r.width + expand, 0, image.width)),
            int(std::clamp<std::int64_t>(std::int64_t(r.y) + r.height + expand, 0, image.height))};
}
struct Cancelled {};
struct Budget {
    std::stop_token stop;
    std::uint64_t remaining{retas::capacity::counter};
    void spend(std::uint64_t amount) {
        if (stop.stop_requested())
            throw Cancelled{};
        if (amount > remaining)
            throw std::invalid_argument("接线计算量过大，请缩小作用范围或接线距离。");
        remaining -= amount;
    }
};
bool transparent(Pixel p, bool white) {
    return !p.a || (white && p.r == 65535 && p.g == 65535 && p.b == 65535);
}
bool readable(const Raster& r) {
    return raster_stroke_surface_supported(r);
}
void validate(const Raster& image) {
    if (!readable(image) || image.width <= 0 || image.height <= 0 || image.width > retas::capacity::extent ||
        image.height > retas::capacity::extent || std::int64_t(image.width) * image.height > retas::capacity::pixels ||
        !std::isfinite(image.resolution) || image.resolution <= 0)
        throw std::invalid_argument("接线目标图像无效。");
    for (const auto& [key, bytes] : image.tiles)
        if (key.x < 0 || key.y < 0 || key.x > (image.width - 1) / 256 || key.y > (image.height - 1) / 256 || !bytes ||
            bytes->size() != image.tile_bytes())
            throw std::invalid_argument("接线图块数据无效。");
}
bool target(const Plane& plane, double) {
    return !plane.opaque && plane.raster && readable(*plane.raster) && (plane.family & 0xf0000000u) == 0x10000000u &&
           std::isfinite(plane.common.resolution) && plane.common.resolution > 0 &&
           plane.raster->resolution == plane.common.resolution;
}
bool selected(const Plane& p) {
    return p.common.flags[1] && p.common.flags[2] && !p.common.flags[0] && (p.family & 0xf0000000u) != 0x40000000u;
}
const Plane* companion(const Layer& layer, const Plane& source) {
    if (source.family != 0x12100001u)
        return nullptr;
    const auto found =
        std::find_if(layer.planes.begin(), layer.planes.end(), [](const Plane& p) { return p.family == 0x11110002u; });
    return found != layer.planes.end() && found->common.flags[1] ? &*found : nullptr;
}
// sub_57F880 uses IsTransparent(true) for the main-line evidence plane.
// The 16-bit native adapter checks the first byte, not a uint16 coverage value.
bool evidence(const Raster& r, int x, int y) {
    if (!r.contains(x, y))
        return false;
    const auto found = r.tiles.find({x / 256, y / 256});
    if (found == r.tiles.end())
        return false;
    if (r.depth == 32 || r.depth == 64)
        return !transparent(r.pixel(x, y), true);
    if (r.depth == 24)
        return !selection_detail::transparent(r, x, y, true);
    const auto offset = std::size_t(y % 256) * 256 + x % 256;
    const auto& bytes = *found->second;
    if (r.depth == 8 || r.depth == 16)
        return bytes[offset * (r.depth / 8)] != 0;
    const auto maximum = (1u << r.depth) - 1;
    return ((bytes[offset * r.depth / 8] >> (8 - r.depth - (offset * r.depth) % 8)) & maximum) == maximum;
}
constexpr std::array<P, 8> neighbors{{{-1, -1}, {-1, 0}, {-1, 1}, {0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}}};
constexpr std::array<unsigned char, 18> patterns{0x08, 0x10, 0x20, 0x40, 0x80, 0x01, 0x02, 0x04, 0x0c,
                                                 0x18, 0x30, 0x60, 0xc0, 0x81, 0x03, 0x06, 0x0e, 0x83};
constexpr std::array<P, 18> directions{{{0, -1},
                                        {-1, -1},
                                        {-1, 0},
                                        {-1, 1},
                                        {0, 1},
                                        {1, 1},
                                        {1, 0},
                                        {1, -1},
                                        {0, -1},
                                        {0, -1},
                                        {-1, 0},
                                        {-1, 0},
                                        {0, 1},
                                        {0, 1},
                                        {1, 0},
                                        {1, 0},
                                        {1, -1},
                                        {1, 1}}};
// sub_57DB80/sub_57E600 encode positions in a 13x13 array centered at 6,6.
constexpr std::array<std::array<int, 13>, 16> offsets{
    {{58, 57, 59, 45, 44, 46, 32, 31, 33, 30, 34, 43, 47},
     {56, 69, 57, 42, 55, 43, 28, 41, 29, 54, 30, 68, 44},
     {82, 95, 69, 81, 94, 68, 80, 93, 67, 106, 41, 107, 55},
     {108, 95, 109, 120, 107, 121, 132, 119, 133, 106, 134, 94, 122},
     {110, 109, 111, 123, 122, 124, 136, 135, 137, 134, 138, 121, 125},
     {112, 111, 99, 126, 125, 113, 140, 139, 127, 138, 114, 124, 100},
     {86, 99, 73, 87, 100, 74, 88, 101, 75, 114, 62, 113, 61},
     {60, 59, 73, 48, 47, 61, 36, 35, 49, 34, 62, 46, 74},
     {58, 57, 59, 45, 44, 46, 33, 32, 34, 31, 47, 19, 60},
     {58, 57, 59, 45, 44, 46, 32, 31, 33, 30, 19, 43, 56},
     {82, 95, 69, 81, 68, 94, 80, 93, 67, 79, 54, 55, 56},
     {82, 95, 69, 81, 68, 94, 80, 93, 67, 79, 106, 107, 108},
     {110, 109, 111, 123, 122, 124, 136, 135, 137, 149, 134, 121, 108},
     {110, 109, 111, 123, 122, 124, 136, 135, 137, 149, 138, 125, 112},
     {86, 99, 73, 87, 74, 100, 88, 75, 101, 89, 114, 113, 112},
     {86, 99, 73, 87, 74, 100, 88, 75, 101, 89, 62, 61, 60}}};
constexpr std::array<std::array<int, 31>, 2> special{
    {{60, 59,  73, 58, 86, 57, 99, 48, 47, 61, 46, 74, 45,  87, 44, 100,
      43, 113, 36, 35, 49, 34, 62, 33, 75, 32, 88, 31, 101, 30, 114},
     {112, 99,  111, 86,  110, 73,  109, 126, 113, 125, 100, 124, 87,  123, 74, 122,
      61,  121, 140, 127, 139, 114, 138, 101, 137, 88,  136, 75,  135, 62,  134}}};
int three(const BinaryMask& snapshot, Area roi, P axis, P first, P second) {
    if (!roi.contains(axis) || snapshot.test(axis.x, axis.y) || !roi.contains(first))
        return 0;
    if (snapshot.test(first.x, first.y))
        return 1;
    return roi.contains(second) && snapshot.test(second.x, second.y) ? 2 : 0;
}
int direction(const BinaryMask& snapshot, Area roi, P p, int kind) {
    int value{};
    switch (kind) {
    case 0:
        value = three(snapshot, roi, {p.x, p.y + 2}, {p.x - 1, p.y + 2}, {p.x + 1, p.y + 2});
        return value == 1 ? 1 : value == 2 ? 7 : kind;
    case 2:
        value = three(snapshot, roi, {p.x + 2, p.y}, {p.x + 2, p.y - 1}, {p.x + 2, p.y + 1});
        return value == 1 ? 3 : value == 2 ? 1 : kind;
    case 4:
        value = three(snapshot, roi, {p.x, p.y - 2}, {p.x - 1, p.y - 2}, {p.x + 1, p.y - 2});
        return value == 1 ? 5 : value == 2 ? 3 : kind;
    case 6:
        value = three(snapshot, roi, {p.x - 2, p.y}, {p.x - 2, p.y - 1}, {p.x - 2, p.y + 1});
        return value == 1 ? 5 : value == 2 ? 7 : kind;
    default:
        return kind;
    }
}
std::optional<P> search(const BinaryMask& snapshot, Area roi, P p, int kind, int gap, Budget& budget) {
    const std::span<const int> probes =
        kind < 16 ? std::span<const int>(offsets[kind]) : std::span<const int>(special[kind - 16]);
    for (int step = 0; step < gap + (kind >= 16); ++step)
        for (int code : probes) {
            budget.spend(1);
            const P q{p.x + directions[kind].x * step + code % 13 - 6, p.y + directions[kind].y * step + code / 13 - 6};
            if (roi.contains(q) && snapshot.test(q.x, q.y))
                return q;
        }
    return {};
}
void draw_connector(BinaryMask& mask, P a, P b, int width, Budget& budget) {
    if (!width)
        return;
    const int dx = b.x - a.x, dy = b.y - a.y;
    if (width == 1) {
        const int ax = std::abs(dx), ay = std::abs(dy), sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
        const bool x_major = ax >= ay;
        const int major = x_major ? ax : ay, minor = x_major ? ay : ax;
        int error = 2 * minor - major;
        budget.spend(std::uint64_t(major) + 1);
        for (int i = 0; i <= major; ++i) {
            mask.set(a.x, a.y);
            if (i == major)
                break;
            if (error >= 0) {
                if (x_major)
                    a.y += sy;
                else
                    a.x += sx;
                error -= 2 * major;
            }
            if (x_major)
                a.x += sx;
            else
                a.y += sy;
            error += 2 * minor;
        }
        return;
    }
    const auto corners = [&](P p) {
        const int left = p.x - width / 2, top = p.y - width / 2;
        return std::array<P, 4>{
            {{left, top}, {left + width - 1, top}, {left + width - 1, top + width - 1}, {left, top + width - 1}}};
    };
    const auto A = corners(a), B = corners(b);
    std::array<P, 6> vertices;
    if (dx >= 0 && dy >= 0)
        vertices = {A[0], A[1], B[1], B[2], B[3], A[3]};
    else if (dx < 0 && dy >= 0)
        vertices = {B[0], A[0], A[1], A[2], B[2], B[3]};
    else if (dx <= 0 && dy < 0)
        vertices = {B[0], B[1], A[1], A[2], A[3], B[3]};
    else
        vertices = {A[0], B[0], B[1], B[2], A[2], A[3]};
    budget.spend(std::uint64_t(std::abs(dx) + width) * std::uint64_t(std::abs(dy) + width));
    mask_polygon(mask, vertices);
}
void process(Plane& plane, const Plane* line, Area roi, int gap, int width, const BinaryMask* mask,
             const std::optional<Rect>& endpoint_bounds, JointLineResult& result, Budget& budget,
             const std::optional<RasterSelection>& selection) {
    auto& image = *plane.raster;
    BinaryMask snapshot(image.width, image.height), scratch(image.width, image.height);
    const bool white = plane.common.opacity_mode == 5;
    for (int y = roi.top; y < roi.bottom; ++y) {
        budget.spend(0);
        for (int x = roi.left; x < roi.right; ++x)
            if ((image.depth < 8 ? evidence(image, x, y) : !selection_detail::transparent(image, x, y, white)) ||
                (line && evidence(*line->raster, x, y)))
                snapshot.set(x, y);
    }
    const auto allowed_area = endpoint_bounds ? clip(*endpoint_bounds, image) : roi;
    const auto allowed = [&](P p) {
        return allowed_area.contains(p) && (!mask || mask->test(p.x, p.y)) &&
               (!selection || selection->contains(p.x, p.y));
    };
    bool performed{};
    for (int y = roi.top + 1; y < roi.bottom - 1; ++y) {
        budget.spend(0);
        for (int x = roi.left + 1; x < roi.right - 1; ++x) {
            const P p{x, y};
            if (!snapshot.test(x, y) || !allowed(p))
                continue;
            unsigned pattern{};
            for (std::size_t n = 0; n < neighbors.size(); ++n)
                if (snapshot.test(x + neighbors[n].x, y + neighbors[n].y))
                    pattern |= 1u << n;
            const auto found = std::find(patterns.begin(), patterns.end(), pattern);
            if (found == patterns.end())
                continue;
            const auto kind = int(found - patterns.begin()), adjusted = direction(snapshot, roi, p, kind);
            auto q = search(snapshot, roi, p, adjusted, gap, budget);
            if (!q && adjusted != kind)
                q = search(snapshot, roi, p, kind, gap, budget);
            if (!q || !allowed(*q))
                continue;
            auto color = image.depth <= 8 ? Pixel{0, 0, 0, 65535} : raster_stroke_surface_pixel(image, x, y);
            if (!color.a)
                color = raster_stroke_surface_pixel(image, q->x, q->y);
            if (!color.a)
                continue;
            // Scratch accumulates between connectors; only their endpoint AABB
            // is copied back, including any earlier scratch bits inside that box.
            const Area box{std::min(x, q->x), std::min(y, q->y), std::max(x, q->x) + 1, std::max(y, q->y) + 1};
            budget.spend(std::uint64_t(box.right - box.left) * (box.bottom - box.top));
            draw_connector(scratch, p, *q, width, budget);
            for (int yy = box.top; yy < box.bottom; ++yy)
                for (int xx = box.left; xx < box.right; ++xx) {
                    if (!scratch.test(xx, yy) || !selection_detail::transparent(image, xx, yy, white))
                        continue;
                    if (offscreen_detail::store_color(image, xx, yy, color))
                        ++result.changed_pixels;
                }
            ++result.connectors;
            performed = true;
            if (!result.performed) {
                result.dirty = {box.left, box.top, box.right - box.left, box.bottom - box.top};
                result.performed = true;
            } else {
                const auto& old = result.dirty;
                const int left = std::min(old.x, box.left), top = std::min(old.y, box.top);
                result.dirty = {left, top, std::max(old.x + old.width, box.right) - left,
                                std::max(old.y + old.height, box.bottom) - top};
            }
        }
    }
    if (performed)
        plane.pixels_changed = true;
}
void high_process(Plane& plane, const Layer& owner, Rect work, double gap_float, double width_float,
                  const BinaryMask* mask, const std::optional<Rect>& endpoint_bounds, JointLineResult& result,
                  Budget& operation, const std::optional<RasterSelection>& selection,
                  const vector_probe_detail::Scope* native_scope) {
    using numeric_detail::binary64;
    using vector_probe_detail::Scope;
    auto& image = *plane.raster;
    const double ratio = binary64(image.resolution / owner.common.resolution),
                 forward = binary64(binary64(owner.common.resolution / image.resolution) * 16),
                 inverse = binary64(1 / forward);
    const auto integer = [](double n) {
        if (!std::isfinite(n) || n < INT32_MIN || n > INT32_MAX)
            throw std::invalid_argument("High JointLine geometry exceeds int32");
        return int(n);
    };
    const auto raw = [&](std::int64_t n) { return integer(double(n) * 16); };
    const double draw_factor = binary64(image.resolution / binary64(owner.common.resolution * 16));
    const int gap = integer(std::trunc(binary64(gap_float * 16))),
              width = integer(std::trunc(binary64(width_float * ratio)));
    if (!gap)
        return;
    if (gap > 46340 || width > 4096)
        throw std::length_error("High JointLine radius exceeds bounded domain");
    const int left = integer(std::trunc(binary64(work.x * ratio))), top = integer(std::trunc(binary64(work.y * ratio))),
              right = integer(std::trunc(binary64((double(work.x) + work.width) * ratio))),
              bottom = integer(std::trunc(binary64((double(work.y) + work.height) * ratio)));
    if (std::int64_t(right) - left > INT32_MAX || std::int64_t(bottom) - top > INT32_MAX)
        throw std::invalid_argument("High JointLine ROI extent exceeds int32");
    const auto roi = clip({left, top, right - left, bottom - top}, image);
    if (roi.empty())
        return;
    std::uint64_t storage{}, used{};
    const vector_probe_detail::Budget budget{used, operation.stop};
    vector_material_detail::charge(storage, ((std::uint64_t(image.width) + 31) / 32) * image.height * 4 + 4096 * 512,
                                   retas::capacity::bytes, "High JointLine scratch storage limit");
    operation.spend(((std::uint64_t(image.width) + 31) / 32) * image.height);
    BinaryMask dimensions(image.width, image.height);
    Area extent{INT32_MAX, INT32_MAX, 0, 0};
    for (const auto& [tile, bytes] : image.tiles) {
        (void)bytes;
        const int x0 = tile.x * 256, y0 = tile.y * 256, x1 = std::min(image.width, x0 + 256),
                  y1 = std::min(image.height, y0 + 256);
        operation.spend(std::uint64_t(x1 - x0) * (y1 - y0));
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const auto value = selection_detail::raw_pixel(image, x, y);
                const bool present = image.depth == 24 || (image.depth == 16   ? (value & 255) != 0
                                                           : image.depth == 32 ? (value >> 24) != 0
                                                           : image.depth == 64 ? (value >> 48) != 0
                                                                               : value != 0);
                if (present) {
                    extent.left = std::min(extent.left, x);
                    extent.top = std::min(extent.top, y);
                    extent.right = std::max(extent.right, x + 1);
                    extent.bottom = std::max(extent.bottom, y + 1);
                }
            }
    }
    Scope contours;
    contours.configured = true;
    contours.mask = &dimensions;
    contours.forward = forward;
    contours.inverse = inverse;
    if (!extent.empty()) {
        const Area clipped{std::max(extent.left, roi.left), std::max(extent.top, roi.top),
                           std::min(extent.right, roi.right), std::min(extent.bottom, roi.bottom)};
        if (!clipped.empty())
            extent = clipped;
        contours.mask_bounds = {extent.left, extent.top, extent.right - extent.left, extent.bottom - extent.top};
        contours.bounds = {integer(std::floor(binary64(extent.left * forward))),
                           integer(std::floor(binary64(extent.top * forward))),
                           integer(std::floor(binary64(extent.right * forward))),
                           integer(std::floor(binary64(extent.bottom * forward)))};
    }
    auto traced = vector_mask_detail::trace_raster(contours, image, storage, budget);
    if (traced.lines.empty()) {
        operation.spend(used);
        return;
    }
    VectorPaintArchive a;
    a.base = std::move(traced.graph);
    a.face_high_water.fill(-1);
    Layer scratch;
    scratch.family = 0x21200000;
    scratch.common = owner.common;
    scratch.current_plane = 0;
    a.border.common = scratch.common;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    a.border.common.resolution = binary64(owner.common.resolution * 16);
    a.border.vertices = std::move(traced.vertices);
    a.border.models = std::move(traced.models);
    Plane paint, line;
    paint.family = 0x22100001;
    paint.common = a.border.common;
    Writer p;
    for (int i = 0; i < 3; ++i)
        p.i32(0);
    paint.specific = p.data;
    line.family = 0x21110001;
    line.common = paint.common;
    Writer lines;
    lines.i32(int(traced.lines.size()));
    for (int id : traced.lines)
        lines.i32(id);
    line.specific = lines.data;
    scratch.planes = {paint, line};
    std::uint64_t wire{},
        nodes = a.base.vertices.size() + a.base.scales.size() + a.base.models.size() + a.base.subcurves.size() +
                a.base.lines.size() + a.base.crosspoints.size(),
        refs = a.border.vertices.size() + a.border.models.size() + traced.lines.size();
    for (const auto& v : a.base.vertices)
        refs += v.value.subcurves.size();
    for (const auto& m : a.base.models)
        refs += m.value.subcurves.size();
    for (const auto& l : a.base.lines)
        refs += l.value.members.size();
    wire = 128 * nodes + 4 * refs;
    vector_graph_detail::Editor edit(a.base, &a, scratch, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs,
                                     storage, used, operation.stop);
    edit.owner.lines = traced.lines;
    vector_boundary_detail::Integrator context(edit);
    context.create_region();
    std::map<int, std::size_t> planes;
    for (int id : traced.lines)
        planes.emplace(id, 1);
    const auto converted = vector_mask_detail::materialize_samples(context, traced.lines, planes, 0, 0, false);
    const std::set<int> excluded(converted.selected_regions.begin(), converted.selected_regions.end());
    Scope scope;
    std::optional<BinaryMask> merged;
    const auto gate = endpoint_bounds.value_or(work);
    if (native_scope)
        scope = *native_scope;
    else if (selection) {
        const auto area = clip(gate, Raster(owner.common.width, owner.common.height, 1, owner.common.resolution));
        const auto words = ((std::uint64_t(owner.common.width) + 31) / 32) * owner.common.height;
        operation.spend(words + std::uint64_t(std::max(0, area.right - area.left)) *
                                    std::uint64_t(std::max(0, area.bottom - area.top)));
        vector_material_detail::charge(storage, words * 4, retas::capacity::bytes,
                                       "High JointLine merged reference mask storage limit");
        merged.emplace(owner.common.width, owner.common.height);
        for (int y = area.top; y < area.bottom; ++y) {
            operation.spend(0);
            for (int x = area.left; x < area.right; ++x)
                if (selection->contains(x, y) && (!mask || mask->test(x, y)))
                    merged->set(x, y);
        }
        scope = Scope::masked(*merged, 16, {0, 0}, gate, budget);
    } else if (mask)
        scope = Scope::masked(*mask, 16, {0, 0}, gate, budget);
    else
        scope = Scope::rectangle({raw(gate.x), raw(gate.y), raw(std::int64_t(gate.x) + gate.width),
                                  raw(std::int64_t(gate.y) + gate.height)});
    bool performed{};
    for (int id = a.border.regions.empty() ? -1 : a.border.regions.front(); id >= 0;
         id = context.region_successor(id)) {
        budget.charge(128);
        if (excluded.contains(id))
            continue;
        if (std::ranges::find(a.regions, id, &VectorPoolRecord<VectorArchiveRegion>::index) == a.regions.end())
            continue;
        const auto joined = vector_boundary_detail::close_raster_gaps(context, id, gap, scope);
        performed |= joined.processed;
    }
    const auto coverage_words = ((std::uint64_t(image.width) + 31) / 32) * image.height;
    operation.spend(coverage_words);
    vector_material_detail::charge(storage, coverage_words * 4, retas::capacity::bytes,
                                   "High JointLine coverage storage limit");
    BinaryMask coverage(image.width, image.height);
    Area damage{INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN};
    std::uint64_t writes{};
    for (int id : edit.owner.models) {
        budget.charge(128);
        const auto model = edit.model(id);
        if (!(model.flags & 0x40))
            continue;
        const auto& start = edit.vertex(edit.sub(model.subcurves.front()).vertex_a);
        const auto& end = edit.vertex(edit.sub(model.subcurves.back()).vertex_b);
        const P first{integer(std::trunc(binary64(start.x * draw_factor))),
                      integer(std::trunc(binary64(start.y * draw_factor)))},
            last{integer(std::trunc(binary64(end.x * draw_factor))),
                 integer(std::trunc(binary64(end.y * draw_factor)))};
        draw_connector(coverage, first, last, width, operation);
        const Area box{std::min(first.x, last.x) - width, std::min(first.y, last.y) - width,
                       std::max(first.x, last.x) + (first.x == last.x) + width,
                       std::max(first.y, last.y) + (first.y == last.y) + width};
        damage.left = std::min(damage.left, box.left);
        damage.top = std::min(damage.top, box.top);
        damage.right = std::max(damage.right, box.right);
        damage.bottom = std::max(damage.bottom, box.bottom);
        ++writes;
    }
    if (writes) {
        const auto clipped =
            clip({damage.left, damage.top, damage.right - damage.left, damage.bottom - damage.top}, image);
        operation.spend(std::uint64_t(clipped.right - clipped.left) * (clipped.bottom - clipped.top));
        for (int y = clipped.top; y < clipped.bottom; ++y)
            for (int x = clipped.left; x < clipped.right; ++x)
                if (coverage.test(x, y) && offscreen_detail::store_color(image, x, y, Pixel{0, 0, 0, 65535}))
                    ++result.changed_pixels;
    }
    const double back = binary64(owner.common.resolution / image.resolution);
    const int dl = writes ? integer(std::trunc(binary64(damage.left * back))) : 0,
              dt = writes ? integer(std::trunc(binary64(damage.top * back))) : 0,
              dr = writes ? integer(std::trunc(binary64(damage.right * back))) : 0,
              db = writes ? integer(std::trunc(binary64(damage.bottom * back))) : 0;
    if (dr == INT32_MAX || db == INT32_MAX || std::int64_t(dr) + 1 - dl > INT32_MAX ||
        std::int64_t(db) + 1 - dt > INT32_MAX)
        throw std::invalid_argument("High JointLine damage exceeds int32");
    const Rect current{dl, dt, dr + 1 - dl, db + 1 - dt};
    if (result.dirty.width <= 0 || result.dirty.height <= 0)
        result.dirty = current;
    else {
        const auto old = result.dirty;
        const auto l = std::min(old.x, current.x), t = std::min(old.y, current.y);
        result.dirty = {l, t, std::max(old.x + old.width, current.x + current.width) - l,
                        std::max(old.y + old.height, current.y + current.height) - t};
    }
    result.performed |= performed;
    if (performed) {
        result.connectors += writes;
        plane.pixels_changed = true;
    }
    operation.spend(used);
}

}  // namespace
void join_shadow_boundary(Plane& plane, double gap, std::stop_token stop) {
    if (!std::isfinite(gap) || gap < 0 || gap > 4096)
        throw std::invalid_argument("Invalid shadow joint distance");
    if (!plane.raster || plane.family != 0x11410001)
        throw std::invalid_argument("Missing shadow boundary");
    validate(*plane.raster);
    if (int(gap) == 0)
        return;
    Budget budget{stop};
    JointLineResult result;
    const auto& raster = *plane.raster;
    const auto roi = clip({0, 0, raster.width, raster.height}, raster, 1);
    try {
        budget.spend(((std::uint64_t(raster.width) + 31) / 32) * raster.height * 2);
        budget.spend(std::uint64_t(roi.right - roi.left) * (roi.bottom - roi.top) * 10);
        process(plane, nullptr, roi, int(gap), 1, nullptr, {}, result, budget, {});
    } catch (const Cancelled&) {
        throw std::runtime_error("Shadow joint cancelled");
    }
}
bool can_apply_joint_line(const DocumentData& data, const JointLineSettings& settings, LineEditCaller caller) {
    if (data.current_layer >= 0 && data.current_layer < int(data.layers.size()) &&
        vector_joint_region_detail::family(data.layers[std::size_t(data.current_layer)].family))
        return vector_joint_region_detail::owner(data, caller);
    if (data.active_plane() && (data.active_plane()->family & 0xf0000000u) == 0x20000000u)
        return vector_joint_detail::owner(data, settings, caller);
    const bool tool = caller == LineEditCaller::Tool;
    if ((tool && settings.gather_vector_edge) || data.current_layer < 0 ||
        data.current_layer >= int(data.layers.size()) || !std::isfinite(data.base.dpi) || data.base.dpi <= 0)
        return false;
    const auto& layer = data.layers[std::size_t(data.current_layer)];
    const auto* current = data.active_plane();
    if (layer.opaque || !layer.common.flags[1] || (tool && layer.common.flags[0]) || (layer.family & 0x40000000u) ||
        layer.common.resolution != data.base.dpi || !current ||
        (tool && (!current->common.flags[1] || current->common.flags[0])) || current->common.opacity_mode == 4 ||
        !target(*current, data.base.dpi))
        return false;
    for (const auto& plane : layer.planes)
        if (selected(plane)) {
            if (!target(plane, data.base.dpi))
                return false;
            if (const auto* line = companion(layer, plane);
                line &&
                (line->opaque || !line->raster || !readable(*line->raster) || !std::isfinite(line->common.resolution) ||
                 line->common.resolution <= 0 || line->raster->resolution != line->common.resolution))
                return false;
        }
    return true;
}
static JointLineResult apply_joint_line_impl(DocumentData& data, const JointLineSettings& settings, bool metric,
                                             const std::optional<Rect>& bounds, const BinaryMask* mask,
                                             const std::optional<Rect>& endpoint_bounds, std::stop_token stop,
                                             LineEditCaller caller, const std::optional<RasterSelection>& selection,
                                             const vector_probe_detail::Scope* high_scope) {
    JointLineResult result;
    try {
        if (data.current_layer >= 0 && data.current_layer < int(data.layers.size()) &&
            vector_joint_region_detail::family(data.layers[std::size_t(data.current_layer)].family))
            return vector_joint_region_detail::apply(data, settings, metric, bounds, mask, endpoint_bounds, stop,
                                                     caller, selection);
        if (data.active_plane() && (data.active_plane()->family & 0xf0000000u) == 0x20000000u)
            return vector_joint_detail::apply(data, settings, metric, bounds, mask, endpoint_bounds, stop, caller,
                                              selection);
        if (!can_apply_joint_line(data, settings, caller))
            throw std::invalid_argument("接线需要可见、已解码且元数据一致的标准光栅目标；汇集矢量端点需要矢量目标。");
        const auto& layer = data.layers[std::size_t(data.current_layer)];
        if (mask && (mask->width() != layer.common.width || mask->height() != layer.common.height))
            throw std::invalid_argument("接线范围遮罩尺寸无效。");
        if (metric
                ? (!std::isfinite(settings.gap_mm) || settings.gap_mm < .1 || settings.gap_mm > 5 ||
                   !std::isfinite(settings.line_width_mm) || settings.line_width_mm < .01 || settings.line_width_mm > 2)
                : (settings.gap_px < 1 || settings.gap_px > 50 || settings.line_width_px < 1 ||
                   settings.line_width_px > 20))
            throw std::invalid_argument("接线距离或线宽超出支持范围。");
        Budget budget{stop};
        budget.spend(0);
        using numeric_detail::binary64;
        const auto convert = [&](double mm, int px) {
            const double value = metric ? binary64(binary64(data.base.dpi * mm) * 0.03937007874015748) : double(px);
            if (!std::isfinite(value) || value < 0 || value > 4096)
                throw std::invalid_argument("接线距离或线宽超出支持的计算范围。");
            return value;
        };
        const double gap_float = convert(settings.gap_mm, settings.gap_px),
                     width_float = convert(settings.line_width_mm, settings.line_width_px);
        const int gap = int(gap_float), width = int(width_float);
        const auto work = bounds.value_or(Rect{0, 0, layer.common.width, layer.common.height});
        if (work.width <= 0 || work.height <= 0)
            return result;
        for (const auto& plane : layer.planes)
            if (selected(plane)) {
                validate(*plane.raster);
                const auto* line = companion(layer, plane);
                if (line)
                    validate(*line->raster);
                if (plane.common.resolution > layer.common.resolution)
                    continue;
                const auto roi = clip(work, *plane.raster, 1);
                if (roi.empty())
                    continue;
                // Our masks have dense word storage even for a tiny work ROI;
                // charge initialization across all targets before allocating any.
                budget.spend(((std::uint64_t(plane.raster->width) + 31) / 32) * plane.raster->height * 2);
                budget.spend(std::uint64_t(roi.right - roi.left) * (roi.bottom - roi.top) * (line ? 11 : 10));
            }
        auto staged = data;
        auto& owner = staged.layers[std::size_t(staged.current_layer)];
        for (auto& plane : owner.planes)
            if (selected(plane)) {
                if (plane.common.resolution > owner.common.resolution) {
                    high_process(plane, owner, work, gap_float, width_float, mask, endpoint_bounds, result, budget,
                                 selection, high_scope);
                    continue;
                }
                if (!gap)
                    continue;
                const auto roi = clip(work, *plane.raster, 1);
                if (roi.empty())
                    continue;
                process(plane, companion(owner, plane), roi, gap, width, mask, endpoint_bounds, result, budget,
                        selection);
            }
        budget.spend(0);
        if (result.performed)
            data = std::move(staged);
        return result;
    } catch (const Cancelled&) {
        result = {};
        result.cancelled = true;
        return result;
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = e.what();
        }
        return result;
    }
}
JointLineResult apply_joint_line(DocumentData& data, const JointLineSettings& settings, bool metric,
                                 const std::optional<Rect>& bounds, const BinaryMask* mask,
                                 const std::optional<Rect>& endpoints, std::stop_token stop, LineEditCaller caller,
                                 const std::optional<RasterSelection>& selection) {
    return apply_joint_line_impl(data, settings, metric, bounds, mask, endpoints, stop, caller, selection, nullptr);
}
static JointLineResult execute_drawing_joint(Document& document, const JointLineSettings& settings, bool metric,
                                             const std::optional<Rect>& bounds, const BinaryMask* mask,
                                             const std::optional<Rect>& endpoints,
                                             const std::optional<RasterSelection>& projected, bool canvas,
                                             std::stop_token stop, StylosInputPlatform platform,
                                             vector_joint_detail::JoinPreview* preview = nullptr) {
    JointLineResult result;
    try {
        if (stop.stop_requested())
            throw Cancelled{};
        if (!stylos_filter_detail::is_drawing(document.data) || !can_apply_joint_line(document.data, settings))
            throw std::invalid_argument("Stylos join needs an editable drawing line plane");
        if (document.has_floating_selection() || document.has_floating_transform() || document.has_frame_move() ||
            document.has_vanishing_point_move())
            throw std::invalid_argument("Finish the active document operation before joining");
        const auto& owner = document.data.layers[std::size_t(document.data.current_layer)].common;
        const auto attached_generation = document.attached_temporary_generation();
        std::shared_ptr<const AttachedTemporaryLayers> cleared;
        auto candidate = document.data;
        vector_joint_detail::ToolHistory history;
        history.input_platform = platform;
        history.preview = preview;
        if (canvas) {
            const auto carrier = vector_temporary_detail::common(document, owner);
            cleared = vector_temporary_detail::cleared(document, carrier, 1, false);
            stylos_filter_detail::Range range;
            if (!range.prepare(document, carrier, *bounds, mask, {}, stop)) {
                vector_temporary_detail::publish_if_current(document, cleared, attached_generation);
                return result;
            }
            const auto scope = range.bind(owner, carrier, stylos_filter_detail::Tool::Join, stop);
            result = vector_joint_detail::apply(candidate, settings, metric, range.bounds, nullptr, {}, stop,
                                                LineEditCaller::Tool, {}, &scope, range.work, nullptr, range.storage,
                                                &history);
        } else
            result = vector_joint_detail::apply(candidate, settings, metric, bounds, mask, endpoints, stop,
                                                LineEditCaller::Tool, projected, nullptr, 0, nullptr, 0, &history);
        if (preview || !result.handled || result.cancelled)
            return result;
        if (!result.storage_changed && !result.performed) {
            if (cleared)
                vector_temporary_detail::publish_if_current(document, cleared, attached_generation);
            return result;
        }
        if (history.verify_endpoint_output && result.storage_changed) {
            // Validate the final peer: a temporary anchor may have retired in a
            // later merge. The original and the typed history still own storage.
            std::uint64_t held = history.before->retained_bytes() + history.after->retained_bytes();
            modal_detail::data_charge(document.data, held);
            modal_detail::data_charge(candidate, held);
            const auto& output = candidate.layers.at(std::size_t(candidate.current_layer));
            vector_tool_output_detail::admit_output(output, nullptr, held, history.work, stop,
                                                    vector_tool_output_detail::PaintProfile::StylosDrawing,
                                                    &history.after->graph());
        }
        const auto raw = history.raw;
        const bool capture = !history.planes.empty() && raw.left < raw.right && raw.top < raw.bottom;
        if (capture) {
            BatchContentTarget target;
            target.layer = std::size_t(candidate.current_layer);
            target.vector_content = true;
            target.vector_draw_history = true;
            target.vector_damage = std::array{raw.left, raw.top, raw.right, raw.bottom};
            target.vector_draw_planes.assign(history.planes.begin(), history.planes.end());
            target.original_drawing = &*history.before;
            target.encoded_drawing = &*history.after;
            document.publish_batch_content(
                std::move(candidate), std::span{&target, 1}, true, "Joint line", stop,
                {history.before->retained_bytes() + history.after->retained_bytes(), history.work});
        } else
            document.publish_prepared_without_history(std::move(candidate), document.state_generation(), stop);
        if (cleared)
            vector_temporary_detail::publish_if_current(document, cleared, attached_generation);
        result.history_recorded = capture;
    } catch (const Cancelled&) {
        result = {};
        result.cancelled = true;
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = e.what();
        }
    }
    return result;
}
JointLineResult execute_joint_line(Document& document, const JointLineSettings& settings, bool metric,
                                   const std::optional<Rect>& bounds, const BinaryMask* mask,
                                   const std::optional<Rect>& endpoint_bounds, std::stop_token stop,
                                   LineEditCaller caller, const std::optional<RasterSelection>& selection) {
    if (caller == LineEditCaller::Tool && stylos_filter_detail::is_drawing(document.data))
        return execute_drawing_joint(document, settings, metric, bounds, mask, endpoint_bounds, selection, false, stop,
                                     StylosInputPlatform::Win32);
    JointLineResult result;
    try {
        if (stop.stop_requested())
            throw Cancelled{};
        if (document.has_floating_selection() || document.has_floating_transform() || document.has_frame_move() ||
            document.has_vanishing_point_move())
            throw std::invalid_argument("JointLine requires settled document sessions");
        if (document.data.current_layer >= 0 && document.data.current_layer < int(document.data.layers.size()) &&
            vector_joint_region_detail::family(document.data.layers[std::size_t(document.data.current_layer)].family)) {
            if (!vector_joint_region_detail::owner(document.data, caller))
                throw std::invalid_argument("JointLine requires supported Paint212/Select208 caller/target state");
            const auto generation = document.state_generation(),
                       selection_generation = document.region_selection_generation();
            const auto witness = document.region_selection;
            capture_gate(document.data, witness);
            const auto source = document.data.layers.at(std::size_t(document.data.current_layer));
            auto prepared = document.data;
            result =
                apply_joint_line(prepared, settings, metric, bounds, mask, endpoint_bounds, stop, caller, selection);
            if (!result.handled || result.cancelled || (!result.performed && !result.storage_changed))
                return result;
            publish_paint(document, std::move(prepared), result, source, generation, selection_generation, witness,
                          stop);
            return result;
        }
        auto candidate = document;
        result =
            apply_joint_line(candidate.data, settings, metric, bounds, mask, endpoint_bounds, stop, caller, selection);
        if (!result.handled || result.cancelled)
            return result;
        const bool paint =
            candidate.data.current_layer >= 0 && candidate.data.current_layer < int(candidate.data.layers.size()) &&
            vector_joint_region_detail::family(candidate.data.layers[std::size_t(candidate.data.current_layer)].family);
        const bool capture = (result.performed || (paint && result.storage_changed)) && result.dirty.width > 0 &&
                             result.dirty.height > 0;
        if (!capture && !result.storage_changed)
            return result;
        if (stop.stop_requested())
            throw Cancelled{};
        if (capture)
            candidate.commit(document.data, "Joint line", HistorySelection::PreserveCurrent);
        if (stop.stop_requested())
            throw Cancelled{};
        document = std::move(candidate);
        result.history_recorded = capture;
        return result;
    } catch (const Cancelled&) {
        result = {};
        result.cancelled = true;
        return result;
    } catch (const std::exception& ex) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = ex.what();
        }
        return result;
    }
}
JointLineResult vector_joint_detail::preview_join(Document& document, const JointLineSettings& settings, bool metric,
                                                  Rect bounds, const BinaryMask* mask, StylosInputPlatform platform,
                                                  std::stop_token stop, JoinPreview& preview) {
    return execute_drawing_joint(document, settings, metric, bounds, mask, {}, {}, true, stop, platform, &preview);
}
JointLineResult execute_stylos_joint_line(Document& document, const JointLineSettings& settings, bool metric,
                                          Rect bounds, const BinaryMask* mask, std::stop_token stop,
                                          StylosInputPlatform platform) {
    return execute_drawing_joint(document, settings, metric, bounds, mask, {}, {}, true, stop, platform);
}
static JointLineResult execute_joint_line_menu_frozen(Document& document, const JointLineSettings& settings,
                                                      bool metric, const JointLineMenuPacket& packet,
                                                      std::stop_token stop, const RegionSelection& selection,
                                                      const RegionSelection& witness) {
    JointLineResult result;
    try {
        if (stop.stop_requested())
            throw Cancelled{};
        if (document.has_floating_selection() || document.has_floating_transform() || document.has_frame_move() ||
            document.has_vanishing_point_move())
            throw std::invalid_argument("JointLine menu requires settled document sessions");
        // 66DA60 snapshots the reference owner, stored rectangle and state.
        // It clips in reference pixels before581340 translates into raw units.
        const auto& data = document.data;
        if (!can_apply_joint_line(data, settings, LineEditCaller::Menu))
            throw std::invalid_argument("Unsupported native JointLine menu target");
        const auto& owner = data.layers.at(std::size_t(data.current_layer));
        const auto& c = owner.common;
        const bool vector = (data.active_plane()->family & 0xf0000000u) == 0x20000000u;
        if (packet.alternate_edit_mode && !vector)
            throw std::invalid_argument("JointLine alternate menu mode requires a vector target");
        const int state = int(selection.state);
        if (state < 0 || state > 4)
            throw std::invalid_argument("JointLine menu invalid captured selection state");
        const auto carrier = selection_carrier_size(selection, data.base.width(), data.base.height());
        if (carrier[0] < 0 || carrier[1] < 0 || carrier[0] > retas::capacity::extent ||
            carrier[1] > retas::capacity::extent)
            throw std::invalid_argument("JointLine menu reference carrier exceeds bounded dimensions");
        const auto origin = packet.reference_origin.value_or(selection.origin);
        Rect reference =
            state ? packet.reference_bounds.value_or(selection.bounds) : Rect{0, 0, carrier[0], carrier[1]};
        if (reference.width < 0 || reference.height < 0)
            throw std::invalid_argument("JointLine menu invalid reference rectangle");
        const auto coordinate = [](std::int64_t n) {
            if (n < INT32_MIN || n > INT32_MAX)
                throw std::invalid_argument("JointLine menu translated coordinate outside signed32");
            return int(n);
        };
        const auto dx = std::int64_t(origin[0]) - c.x, dy = std::int64_t(origin[1]) - c.y;
        const auto left = std::max<std::int64_t>(reference.x, -dx), top = std::max<std::int64_t>(reference.y, -dy);
        const auto right =
                       std::min<std::int64_t>(std::int64_t(reference.x) + reference.width, std::int64_t(c.width) - dx),
                   bottom = std::min<std::int64_t>(std::int64_t(reference.y) + reference.height,
                                                   std::int64_t(c.height) - dy);
        if (left >= right || top >= bottom)
            return result;
        reference = {coordinate(left), coordinate(top), coordinate(right - left), coordinate(bottom - top)};
        const Rect local{coordinate(left + dx), coordinate(top + dy), reference.width, reference.height};
        std::uint64_t setup_work{}, setup_storage{};
        if (vector_joint_region_detail::family(owner.family) && selection.mask) {
            const auto w = std::uint64_t(selection.mask->width()), h = std::uint64_t(selection.mask->height());
            setup_work = 3 * w * h + 4 * ((w + 31) / 32) * h;
            setup_storage = 2 * (((w + 31) / 32) * h * 4 + ((w + 255) / 256) * ((h + 255) / 256));
        }
        const vector_probe_detail::Budget budget{setup_work, stop};
        vector_probe_detail::Scope scope;
        const auto raw = [&](std::int64_t n) { return coordinate(n * 16); };
        std::optional<RasterSelection> raster_selection;
        if (state >= 3) {
            if (!selection.mask)
                throw std::invalid_argument("JointLine menu mask selection requires actual reference carrier");
            if (vector) {
                scope = vector_menu_scope_detail::selection(selection, {dx, dy}, reference, c.resolution,
                                                            selection_carrier_dpi(selection, data.base.dpi), budget);
            } else {
                // 57FA60 translates the work rectangle by delta, but its
                // MoveCursor gates also read mask[p+delta] (not p-delta).
                // They have no extra stored-rectangle point gate; the inflated
                // work scan and each target offscreen supply that boundary.
                int width{}, height{};
                for (const auto& p : owner.planes)
                    if (p.raster) {
                        width = std::max(width, p.raster->width);
                        height = std::max(height, p.raster->height);
                    }
                auto captured = selection;
                captured.origin = {coordinate(std::int64_t(c.x) - dx), coordinate(std::int64_t(c.y) - dy)};
                captured.bounds = {coordinate(dx), coordinate(dy), width, height};
                raster_selection = project_selection(captured, {c.x, c.y}, width, height);
                scope =
                    vector_probe_detail::Scope::masked(*selection.mask, 16, {raw(dx), raw(dy)}, std::nullopt, budget);
                const auto e = scope.mask_bounds;
                const auto l = std::max<std::int64_t>(e.x, local.x), t = std::max<std::int64_t>(e.y, local.y),
                           r = std::min<std::int64_t>(std::int64_t(e.x) + e.width, std::int64_t(local.x) + local.width),
                           b = std::min<std::int64_t>(std::int64_t(e.y) + e.height,
                                                      std::int64_t(local.y) + local.height);
                if (l < r && t < b) {
                    scope.mask_bounds = {coordinate(l), coordinate(t), coordinate(r - l), coordinate(b - t)};
                    scope.bounds = {raw(l + dx), raw(t + dy), raw(r + dx), raw(b + dy)};
                }

                if (!raster_selection || !raster_selection->has_materialized_mask())
                    throw std::invalid_argument("JointLine menu could not bind raster reference mask");
            }
        } else if (vector) {
            // 581340 shape mode binds61F770's rectangle at target DPI. That
            // helper scales edges only; unlike5C76E0 it adds no owner delta.
            scope = vector_joint_region_detail::family(owner.family)
                        ? vector_probe_detail::Scope::rectangle({raw(local.x), raw(local.y),
                                                                 raw(std::int64_t(local.x) + local.width),
                                                                 raw(std::int64_t(local.y) + local.height)})
                        : vector_probe_detail::Scope::rectangle({raw(left), raw(top), raw(right), raw(bottom)});
        }
        if (vector && vector_joint_region_detail::family(owner.family)) {
            const auto generation = document.state_generation(),
                       selection_generation = document.region_selection_generation();
            capture_gate(document.data, selection);
            const auto source = owner;
            auto prepared = document.data;
            result = vector_joint_region_detail::apply(prepared, settings, metric, local, nullptr, {}, stop,
                                                       LineEditCaller::Menu, {}, &scope, setup_work, setup_storage);
            if (!result.handled || result.cancelled || (!result.performed && !result.storage_changed))
                return result;
            if (result.dirty.width > 0 && result.dirty.height > 0) {
                result.dirty.x = coordinate(std::int64_t(result.dirty.x) + c.x);
                result.dirty.y = coordinate(std::int64_t(result.dirty.y) + c.y);
            }
            publish_paint(document, std::move(prepared), result, source, generation, selection_generation, witness,
                          stop, selection.mask.get());
            return result;
        }
        auto candidate = document;
        if (vector)
            result = vector_joint_detail::apply(candidate.data, settings, metric, local, nullptr, {}, stop,
                                                LineEditCaller::Menu, {}, &scope, setup_work);
        else
            result = apply_joint_line_impl(candidate.data, settings, metric, local, nullptr, {}, stop,
                                           LineEditCaller::Menu, raster_selection, state >= 3 ? &scope : nullptr);
        if (!result.handled || result.cancelled)
            return result;
        if (!result.performed && !result.storage_changed)
            return result;
        // 455EA0 adds owner origin after the worker returned owner pixels.
        if (result.dirty.width > 0 && result.dirty.height > 0) {
            result.dirty.x = coordinate(std::int64_t(result.dirty.x) + c.x);
            result.dirty.y = coordinate(std::int64_t(result.dirty.y) + c.y);
        }
        if (stop.stop_requested())
            throw Cancelled{};
        const bool capture =
            (result.performed || (vector_joint_region_detail::family(owner.family) && result.storage_changed)) &&
            result.dirty.width > 0 && result.dirty.height > 0;
        if (capture)
            candidate.commit(document.data, "Joint line", HistorySelection::PreserveCurrent);
        if (stop.stop_requested())
            throw Cancelled{};
        document = std::move(candidate);
        result.history_recorded = capture;
        return result;
    } catch (const Cancelled&) {
        result = {};
        result.cancelled = true;
        return result;
    } catch (const std::exception& ex) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = ex.what();
        }
        return result;
    }
}
JointLineResult execute_joint_line_menu(Document& document, const JointLineSettings& settings, bool metric,
                                        const JointLineMenuPacket& packet, std::stop_token stop) {
    try {
        const auto witness = document.region_selection;
        auto selection = witness;
        if (vector_joint_region_detail::owner(document.data, LineEditCaller::Menu)) {
            capture_gate(document.data, selection);
            if (selection.mask)
                selection.mask = std::make_shared<const BinaryMask>(*selection.mask);
        }
        return execute_joint_line_menu_frozen(document, settings, metric, packet, stop, selection, witness);
    } catch (const std::exception& e) {
        JointLineResult r;
        if (stop.stop_requested())
            r.cancelled = true;
        else {
            r.handled = false;
            r.error = e.what();
        }
        return r;
    }
}

struct JointLineSession::State {
    Document* document;
    Layer source;
    RegionSelection selection;
    std::shared_ptr<const BinaryMask> frozen_mask;
    JointLineSettings settings;
    bool metric;
    JointLineMenuPacket packet;
    int layer_index;
    double dpi;
    std::array<int, 2> page;
    std::uint64_t generation, selection_generation;
    State(Document& d, JointLineSettings s, bool m, const JointLineMenuPacket& p)
        : document(&d), source(d.data.layers.at(std::size_t(d.data.current_layer))), selection(d.region_selection),
          settings(std::move(s)), metric(m), packet(p), layer_index(d.data.current_layer), dpi(d.data.base.dpi),
          page{d.data.base.width(), d.data.base.height()}, generation(d.state_generation()),
          selection_generation(d.region_selection_generation()) {
        if (selection.mask)
            frozen_mask = std::make_shared<const BinaryMask>(*selection.mask);
    }
    bool current() const {
        const auto& d = *document;
        if (d.state_generation() != generation || d.region_selection_generation() != selection_generation ||
            d.region_selection != selection || d.data.current_layer != layer_index || layer_index < 0 ||
            layer_index >= int(d.data.layers.size()) || d.data.base.dpi != dpi || d.data.base.width() != page[0] ||
            d.data.base.height() != page[1] || d.has_floating_selection() || d.has_floating_transform() ||
            d.has_frame_move() || d.has_vanishing_point_move())
            return false;
        const auto& l = d.data.layers.at(std::size_t(layer_index));
        return same_owner(l, source) && (!frozen_mask || same_mask(*selection.mask, *frozen_mask));
    }
};
JointLineSession::JointLineSession(Document& d, JointLineSettings s, bool metric, const JointLineMenuPacket& p) {
    if (d.has_floating_selection() || d.has_floating_transform() || d.has_frame_move() ||
        d.has_vanishing_point_move() || !vector_joint_region_detail::owner(d.data, LineEditCaller::Menu))
        throw std::invalid_argument("JointLine session requires settled supported Paint212/Select208 target");
    capture_gate(d.data, d.region_selection);
    state_ = std::make_unique<State>(d, std::move(s), metric, p);
}
JointLineSession::~JointLineSession() = default;
void JointLineSession::cancel() noexcept {
    state_.reset();
}
JointLineResult JointLineSession::finish(std::stop_token stop) {
    JointLineResult result;
    if (!state_) {
        result.handled = false;
        result.error = "JointLine session is terminal";
        return result;
    }
    auto state = std::move(state_);
    if (stop.stop_requested()) {
        result.cancelled = true;
        return result;
    }
    try {
        if (!state->current()) {
            result.handled = false;
            result.stale = true;
            result.error = "JointLine captured source or selection changed";
            return result;
        }
        auto selection = state->selection;
        if (state->frozen_mask)
            selection.mask = state->frozen_mask;
        return execute_joint_line_menu_frozen(*state->document, state->settings, state->metric, state->packet, stop,
                                              selection, state->selection);
    } catch (const std::exception& e) {
        result.handled = false;
        result.error = e.what();
        return result;
    }
}

}  // namespace retas
