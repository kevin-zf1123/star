#include "retas/capacity.hpp"
#include "retas/stamp_tool.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include "retas/numeric.hpp"
#include "retas/fill.hpp"
#include "../document/modal_document_guard.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>

namespace retas {
namespace {
constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter;
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Stamp cancelled");
}
void charge(std::uint64_t& n, std::uint64_t amount, std::uint64_t cap, const char* message) {
    if (amount > cap - n)
        throw std::length_error(message);
    n += amount;
}
using modal_detail::data_charge;
using modal_detail::data_same;
using modal_detail::frozen;
const Plane* plane(const Document& d, std::size_t li, std::size_t pi) {
    if (li >= d.data.layers.size() || pi >= d.data.layers[li].planes.size())
        return nullptr;
    return &d.data.layers[li].planes[pi];
}
void surface_layout(const DocumentData& data, std::size_t li, std::size_t pi, bool target) {
    const auto& l = data.layers.at(li);
    const auto* p = &l.planes.at(pi);
    if (l.opaque || l.family != 0x10000100 || p->opaque || (p->family & 0xf0000000) != 0x10000000 ||
        (p->common.opacity_mode != 1 && p->common.opacity_mode != 4 && p->common.opacity_mode != 5) || !p->raster)
        throw std::invalid_argument("Stamp requires normal physical raster planes");
    const auto& r = *p->raster;
    const auto dpi = data.base.dpi;
    const bool packed = r.color_order == 0 && (r.depth == 1 || r.depth == 2 || r.depth == 8 || r.depth == 16);
    const bool rgb = r.depth == 24 && r.color_order == 4;
    if ((!r.can_edit() && !packed && !rgb) || r.width <= 0 || r.height <= 0 || r.width > retas::capacity::extent ||
        r.height > retas::capacity::extent || std::uint64_t(r.width) * r.height > retas::capacity::pixels ||
        p->common.width != r.width || p->common.height != r.height || p->common.depth != r.depth ||
        !std::isfinite(dpi) || dpi <= 0 || l.common.resolution != dpi || !std::isfinite(p->common.resolution) ||
        p->common.resolution <= 0 || r.resolution != p->common.resolution)
        throw std::invalid_argument("Stamp requires canonical1/2/8/16/24/32/64 sources and targets");
    if (target &&
        (l.common.flags[0] || !l.common.flags[1] || !l.common.flags[2] || p->common.flags[0] || !p->common.flags[1]))
        throw std::invalid_argument("Stamp requires a visible editable target without floating content");
    for (const auto& [key, tile] : r.tiles)
        if (key.x < 0 || key.y < 0 || std::int64_t(key.x) * 256 >= r.width || std::int64_t(key.y) * 256 >= r.height ||
            !tile || tile->size() != r.tile_bytes())
            throw std::invalid_argument("Stamp malformed raster tile");
}
void surface(const Document& d, std::size_t li, std::size_t pi, bool target) {
    if (!plane(d, li, pi))
        throw std::invalid_argument("Stamp plane binding is unavailable");
    if (target && (d.has_floating_selection() || d.has_floating_transform()))
        throw std::invalid_argument("Stamp has a floating target");
    surface_layout(d.data, li, pi, target);
}
float f32(double value) {
    volatile float stored = float(value);
    return stored;
}
float event_strength(const StampToolSettings& s, double pressure) {
    if (!s.pressure_on && !s.pressure_on_opacity)
        return 1;
    if (!std::isfinite(pressure) || pressure < 0 || pressure > 1)
        throw std::invalid_argument("Stamp active pressure must be finite[0,1]");
    return f32(pressure);
}
float base_radius(const StampToolSettings& s, double dpi, bool millimeters) {
    if (s.pattern > 1 || (s.pattern == 1 && (s.hardness < 0 || s.hardness > 100)))
        throw std::invalid_argument("Stamp supports Pattern0/1, active hardness0..100");
    double radius{};
    if (millimeters) {
        if (!std::isfinite(s.width_mm) || s.width_mm < 0)
            throw std::invalid_argument("Stamp active millimeter width must be finite and nonnegative");
        radius = numeric_detail::binary64(numeric_detail::binary64(dpi * s.width_mm) *
                                          std::bit_cast<double>(0x3f942850a142850aull));
    } else {
        if (s.width_px < 0)
            throw std::invalid_argument("Negative stamp width");
        radius = double(s.width_px >> 1);
    }
    if (!std::isfinite(radius) || radius < 0 || radius > std::numeric_limits<float>::max())
        throw std::invalid_argument("Stamp radius is not representable as F32");
    const float result = f32(radius);
    if (double(result) * 2 > std::numeric_limits<float>::max())
        throw std::invalid_argument("Stamp spacing diameter exceeds F32");
    return result;
}
float expanded_radius(float radius, float sample, int hardness, bool size_pressure) {
    float result = f32(numeric_detail::binary64(double(radius) * double(size_pressure ? sample : 1.0f)));
    if (hardness < 100) {
        const auto r = numeric_detail::binary64;
        const double factor =
            r(r(r(double(100 - hardness) * double(std::bit_cast<float>(0x3c23d70au))) * double(0.75f)) + 1.0);
        result = f32(r(double(result) * factor));
    }
    // Native cumulative F32 pressure can be slightly negative at release.
    // Keep its signed radius/source inset; only unsafe derived domains reject.
    const double diameter = std::trunc(double(result) * 2);
    if (!std::isfinite(diameter) || diameter < INT32_MIN || diameter >= INT32_MAX)
        throw std::invalid_argument("Stamp diameter plus map border exceeds int32");
    if (hardness < 100 && diameter + 1 <= 0)
        throw std::invalid_argument("Stamp Gaussian map size must be positive");
    return result;
}
unsigned gaussian_weight(StampPoint center, int x, int y, int map_size, int hardness, unsigned initial) {
    if (hardness >= 100)
        return initial;
    // Native CreateGaussTbl(64), using the project binary64/libm policy for
    // its f2xm1/fscale exponential. No original-runtime FPU golden is claimed.
    static const auto table = []() {
        std::array<unsigned, 193> result{};
        for (unsigned i = 0; i < result.size(); ++i) {
            result[i] = unsigned(std::trunc(numeric_detail::binary64(4096.0 * std::exp(-double(i * i) / 8192.0))));
        }
        return result;
    }();
    const auto index = [&](int p, int c) {
        return 192 * std::max<std::int64_t>(0, 2 * std::abs(std::int64_t(p) - c) - 1) / map_size;
    };
    const auto ix = index(x, center.x), iy = index(y, center.y);
    if (ix > 192 || iy > 192)
        throw std::invalid_argument("Stamp Gaussian map exceeds native193-entry domain");
    const unsigned product = (table[std::size_t(ix)] * table[std::size_t(iy)]) >> 12;
    const float scale = f32(std::min(double(map_size) * 0.0625, 1.0));
    const unsigned filtered =
        unsigned(std::trunc(numeric_detail::binary64(double(product * 127) * double(scale)))) >> 12;
    const unsigned base = 255 - unsigned(hardness * 255 / 100);
    return base ? std::min(initial, filtered * initial / base) : initial;
}
Bytes& stamp_tile(Raster& raster, int x, int y) {
    auto& tile = raster.tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<Bytes>(raster.tile_bytes(), raster.depth == 24 ? 255 : 0);
    else if (tile.use_count() != 1)
        tile = std::make_shared<Bytes>(*tile);
    return *tile;
}
void set_coverage(Raster& raster, int x, int y, unsigned value) {
    auto& bytes = stamp_tile(raster, x, y);
    const auto p = std::size_t(y % 256) * 256 + std::size_t(x % 256);
    if (raster.depth == 8) {
        bytes[p] = std::uint8_t(value);
        return;
    }
    const unsigned bits = raster.depth, shift = 8 - bits - bits * (p % (8 / bits));
    const auto mask = std::uint8_t(((1u << bits) - 1) << shift);
    // Set8BitColor2 uses JNB at127, unlike Set8BitColor1's strict>127.
    const bool set = bits == 2 ? value >= 127 : value > 127;
    if (set)
        bytes[p * bits / 8] |= mask;
    else
        bytes[p * bits / 8] &= std::uint8_t(~mask);
}
void set_rgb(Raster& raster, int x, int y, Pixel source) {
    auto& bytes = stamp_tile(raster, x, y);
    const auto p = std::size_t(y % 256) * 256 + std::size_t(x % 256);
    const unsigned red = source.r >> 8, green = source.g >> 8, blue = source.b >> 8;
    if (raster.depth == 16) {
        bytes[p * 2] = 255;
        bytes[p * 2 + 1] = std::uint8_t((red + 4 * green + 2 * blue) / 7);
    } else {
        bytes[p * 3] = std::uint8_t(blue);
        bytes[p * 3 + 1] = std::uint8_t(green);
        bytes[p * 3 + 2] = std::uint8_t(red);
    }
}
Pixel two_bit_color(unsigned code) {
    return code == 3 ? Pixel{0, 0, 0, 65535} : code == 2 ? Pixel{65535, 65535, 65535, 65535} : Pixel{0, 0, 0, 0};
}
Pixel target_pixel(const Raster& raster, int x, int y) {
    if (raster.depth == 32 || raster.depth == 64)
        return raster.pixel(x, y);
    if (!raster.contains(x, y))
        return {0, 0, 0, 0};
    const auto found = raster.tiles.find({x / 256, y / 256});
    if (found == raster.tiles.end())
        return {0, 0, 0, 0};
    const auto p = std::size_t(y % 256) * 256 + std::size_t(x % 256);
    const auto& bytes = *found->second;
    if (raster.depth == 2)
        return two_bit_color((bytes[p / 4] >> (6 - 2 * (p % 4))) & 3u);
    if (raster.depth == 1)
        return {0, 0, 0, std::uint16_t((bytes[p / 8] & (0x80u >> (p % 8))) ? 65535 : 0)};
    if (raster.depth == 16)
        return Pixel::rgba8(bytes[p * 2 + 1], bytes[p * 2 + 1], bytes[p * 2 + 1], bytes[p * 2]);
    if (raster.depth == 24)
        return Pixel::rgba8(bytes[p * 3 + 2], bytes[p * 3 + 1], bytes[p * 3]);
    return {0, 0, 0, std::uint16_t(unsigned(bytes[p]) * 257)};
}
int mapped_integer(double value) {
    const double truncated = std::trunc(numeric_detail::binary64(value));
    if (!std::isfinite(truncated) || truncated < std::numeric_limits<int>::min() ||
        truncated > std::numeric_limits<int>::max())
        throw std::invalid_argument("Stamp DPI coordinate exceeds int32");
    return int(truncated);
}
StampPoint plane_point(StampPoint point, double owner_dpi, double plane_dpi) {
    const double ratio = numeric_detail::binary64(plane_dpi / owner_dpi);
    if (!std::isfinite(ratio) || ratio <= 0)
        throw std::invalid_argument("Stamp DPI ratio is outside bounded domain");
    StampPoint mapped{mapped_integer(numeric_detail::binary64(double(point.x) * ratio)),
                      mapped_integer(numeric_detail::binary64(double(point.y) * ratio))};
    return mapped;
}
std::uint32_t color32(Pixel p) {
    return std::uint32_t(p.r >> 8) | (std::uint32_t(p.g >> 8) << 8) | (std::uint32_t(p.b >> 8) << 16) |
           (std::uint32_t(p.a >> 8) << 24);
}
std::uint32_t begin_reference32(const Raster& raster, StampPoint point) {
    // 56FBB0 read-locks and FULL-moves before Get64BitColor. An absent
    // cursor returns ccrTransmit64Bit (BLACK/A0), unlike DoSrc's cErase
    // WHITE/A0 fallback and a live RW mask's allocated clear pixels.
    if (!raster.contains(point.x, point.y) || !raster.tiles.contains({point.x / 256, point.y / 256}))
        return 0;
    return color32(target_pixel(raster, point.x, point.y));
}
std::uint64_t mask_bytes(int width, int height) {
    return ((std::uint64_t(width) + 31) / 32) * height * 4 +
           ((std::uint64_t(width) + 255) / 256) * ((std::uint64_t(height) + 255) / 256) + sizeof(BinaryMask);
}
Rect unite(Rect a, Rect b) {
    if (!b.width || !b.height)
        return a;
    if (!a.width || !a.height)
        return b;
    const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
// A source row starts with SetCurrentBlock's logical bounds check. Once
// bound, NextCursorX stays in the full physical256 block (including right
// padding) until crossing256; an unbound cursor retries each next position.
struct SourceCursor {
    const Raster& raster;
    std::int64_t x{}, y{};
    int block_x{};
    bool bound{};
    const Bytes* tile{};
    SourceCursor(const Raster& r, std::int64_t sx, std::int64_t sy) : raster(r), x(sx), y(sy) { bind(); }
    void bind() {
        bound = x >= 0 && y >= 0 && x < raster.width && y < raster.height;
        tile = nullptr;
        if (bound) {
            block_x = int(x) / 256;
            const auto found = raster.tiles.find({block_x, int(y) / 256});
            if (found != raster.tiles.end())
                tile = found->second.get();
        }
    }
    Pixel sample() const {
        if (!tile) {
            if (raster.depth != 32 && raster.depth != 64)
                throw std::invalid_argument("Stamp packed/RGB source samples require bound physical backing");
            return {};
        }
        const auto p = std::size_t(y % 256) * 256 + std::size_t(x - std::int64_t(block_x) * 256);
        const auto& b = *tile;
        if (raster.depth == 1)
            return {0, 0, 0, std::uint16_t((b[p / 8] & (0x80u >> (p % 8))) ? 65535 : 0)};
        if (raster.depth == 2)
            return two_bit_color((b[p / 4] >> (6 - 2 * (p % 4))) & 3u);
        if (raster.depth == 8)
            return {0, 0, 0, std::uint16_t(unsigned(b[p]) * 257)};
        if (raster.depth == 16)
            return Pixel::rgba8(b[p * 2 + 1], b[p * 2 + 1], b[p * 2 + 1], b[p * 2]);
        if (raster.depth == 24)
            return Pixel::rgba8(b[p * 3 + 2], b[p * 3 + 1], b[p * 3]);
        if (raster.depth == 32)
            return Pixel::rgba8(b[p * 4 + 2], b[p * 4 + 1], b[p * 4], b[p * 4 + 3]);
        const auto word = [&](std::size_t n) { return std::uint16_t(unsigned(b[n]) | (unsigned(b[n + 1]) << 8)); };
        return {word(p * 8 + 4), word(p * 8 + 2), word(p * 8), word(p * 8 + 6)};
    }
    void next() {
        ++x;
        if (!bound || x < std::int64_t(block_x) * 256 || x >= std::int64_t(block_x + 1) * 256)
            bind();
    }
};
StampToolResult failure(std::stop_token stop, const std::exception& e) {
    StampToolResult r;
    if (stop.stop_requested()) {
        r.handled = true;
        r.cancelled = true;
    } else
        r.error = e.what();
    return r;
}
}  // namespace
struct StampTool::State {
    std::shared_ptr<Document> source;
    const Plane* source_plane{};
    std::size_t source_layer{}, source_index{};
    StampPoint anchor{}, first{};
    std::weak_ptr<Document> destination;
    const Plane* destination_plane{};
    std::uint64_t epoch{};
};
struct StampToolSession::Impl {
    std::shared_ptr<StampTool::State> state;
    std::shared_ptr<Document> destination, source_document;
    std::size_t li{}, pi{}, sli{}, spi{};
    const Plane* target{};
    const Plane* source_plane{};
    DocumentData before, source_before;
    Raster source, scratch, initial;
    RegionSelection selection, selected;
    std::unique_ptr<BinaryMask> selection_candidate;
    StampPoint selection_cursor{-1, -1};
    std::array<std::int64_t, 2> selection_offset{};
    double target_ratio{1}, selection_ratio{1};
    std::uint32_t reference{};
    const BinaryMask* mask_identity{};
    StampPoint previous{}, delta{};
    StampToolSettings settings;
    float radius{}, previous_strength{1};
    StampPoint destination_cursor{-1, -1};
    TileCoord destination_block{};
    bool destination_bound{};
    std::uint64_t generation{}, source_generation{}, selection_generation{}, grid_generation{}, guide_generation{},
        epoch{}, work{}, guard_work{}, retained{}, dabs{}, changed{};
    double cumulative{}, last_distance{};
    Rect dirty{};
    bool terminal{}, published{};
    bool current() {
        charge(work, guard_work, max_work, "Stamp validation work overflow");
        if (terminal || state->epoch != epoch || plane(*destination, li, pi) != target ||
            plane(*source_document, sli, spi) != source_plane || destination->state_generation() != generation ||
            source_document->state_generation() != source_generation ||
            destination->region_selection_generation() != selection_generation ||
            destination->grid_generation() != grid_generation || destination->guide_generation() != guide_generation ||
            destination->has_floating_selection())
            return false;
        const auto& live = destination->region_selection;
        if (live.state != selection.state || live.bounds != selection.bounds || live.origin != selection.origin ||
            live.carrier_size != selection.carrier_size || live.carrier_dpi != selection.carrier_dpi ||
            live.mask.get() != mask_identity)
            return false;
        if (live.mask) {
            if (live.mask->width() != selection.mask->width() || live.mask->height() != selection.mask->height())
                return false;
            for (int y = 0; y < live.mask->height(); ++y)
                for (int x = 0; x < live.mask->width(); ++x)
                    if (live.mask->test(x, y) != selection.mask->test(x, y))
                        return false;
            for (int y = 0; y < (live.mask->height() + 255) / 256; ++y)
                for (int x = 0; x < (live.mask->width() + 255) / 256; ++x)
                    if (live.mask->block_present(x, y) != selection.mask->block_present(x, y))
                        return false;
        }
        return data_same(destination->data, before) &&
               data_same(source_document->data, source_document == destination ? before : source_before);
    }
    StampToolResult result() const {
        StampToolResult r;
        r.handled = r.accepted = true;
        r.dirty = dirty;
        r.dabs_emitted = dabs;
        r.changed_pixels = changed;
        return r;
    }
    StampToolResult stale() {
        terminal = true;
        auto r = result();
        r.accepted = false;
        r.stale = true;
        r.error = "Stamp captured source or destination changed";
        return r;
    }
    void bind_destination() {
        const auto p = destination_cursor;
        destination_bound = scratch.contains(p.x, p.y);
        if (destination_bound) {
            destination_block = {p.x / 256, p.y / 256};
            if (scratch.depth <= 24)
                (void)stamp_tile(scratch, p.x, p.y);
            else
                scratch.set_pixel(p.x, p.y, scratch.pixel(p.x, p.y));
        }
    }
    void move_destination(StampPoint p) {
        destination_cursor = p;
        bind_destination();
    }
    void next_destination_x() {
        ++destination_cursor.x;
        if (!destination_bound || destination_cursor.x < destination_block.x * 256 ||
            destination_cursor.x >= (destination_block.x + 1) * 256)
            bind_destination();
    }
    void next_destination_y() {
        ++destination_cursor.y;
        if (!destination_bound || destination_cursor.y < destination_block.y * 256 ||
            destination_cursor.y >= (destination_block.y + 1) * 256)
            bind_destination();
    }
    int selection_x(int x) const {
        return mapped_integer(
            numeric_detail::binary64(double(std::int64_t(x) - selection_offset[0]) * selection_ratio));
    }
    int selection_y(int y) const {
        const auto p = legacy_rt_double_to_int(
            numeric_detail::binary64(double(std::int64_t(y) - selection_offset[1]) * selection_ratio));
        if (!p)
            throw std::invalid_argument("Stamp selection Y exceeds int32");
        return *p;
    }
    void bind_selection() {
        if (selection_candidate->contains(selection_cursor.x, selection_cursor.y))
            selection_candidate->materialize_block(selection_cursor.x / 256, selection_cursor.y / 256);
    }
    void move_masks_y(int y) {
        // Every record moves Y, even when an earlier selection predicate will
        // reject the pixel before the later live-target X query is reached.
        if (selection_candidate) {
            selection_cursor.y = selection_y(y);
            bind_selection();
        }
        // The native live mask references the SAME offscreen as DST. Its
        // current X includes all destination Move/NextX/NextY operations.
        if (settings.mask_mode)
            move_destination({destination_cursor.x, y});
    }
    bool mask_free(int x) {
        if (selection_candidate) {
            selection_cursor.x = selection_x(x);
            bind_selection();
            if (!selection_candidate->test(selection_cursor.x, selection_cursor.y))
                return false;
        }
        if (!settings.mask_mode)
            return true;
        move_destination({x, destination_cursor.y});
        const auto current = color32(target_pixel(scratch, x, destination_cursor.y));
        if (before.layers[li].planes[pi].common.opacity_mode == 4)
            return (current & 0xff000000u) == (reference & 0xff000000u);
        return current == reference || (!(current & 0xff000000u) && !(reference & 0xff000000u)) ||
               (before.layers[li].planes[pi].common.opacity_mode == 5 && (current & 0xffffffu) == 0xffffffu &&
                (reference & 0xffffffu) == 0xffffffu);
    }
    void dab(StampPoint p, float sample, std::stop_token stop) {
        const int hardness = settings.pattern ? settings.hardness : 100;
        const float effective = expanded_radius(radius, sample, hardness, settings.pressure_on != 0);
        const int raw_diameter = int(std::trunc(double(effective) * 2)), side = std::max(1, raw_diameter),
                  map_size = raw_diameter + 1;
        const auto ox = std::int64_t(p.x) - side / 2, oy = std::int64_t(p.y) - side / 2;
        const int l = int(std::clamp<std::int64_t>(ox, 0, scratch.width)),
                  t = int(std::clamp<std::int64_t>(oy, 0, scratch.height));
        const int r = int(std::clamp<std::int64_t>(ox + side, l, scratch.width)),
                  b = int(std::clamp<std::int64_t>(oy + side, t, scratch.height));
        if (l >= r || t >= b) {
            ++dabs;
            return;
        }
        if (settings.pattern == 1 && (ox < INT32_MIN || ox + side - 1 > INT32_MAX))
            throw std::invalid_argument("Stamp circle span exceeds int32");
        const int source_x = mapped_integer(numeric_detail::binary64(double(delta.x) + p.x - double(effective)));
        const int source_y = mapped_integer(numeric_detail::binary64(double(delta.y) + p.y - double(effective)));
        const unsigned opacity =
            unsigned(std::int32_t(std::trunc(double(settings.pressure_on_opacity ? sample : 1.0f) * 255.0))) & 255u;
        const unsigned initial_weight = scratch.depth == 32 ? opacity : opacity * 257;
        const auto terminal = before.layers[li].planes[pi].common.opacity_mode == 4
                                  ? RasterStrokeTerminal::AlphaWeightCopy
                                  : RasterStrokeTerminal::WeightCopy;
        if (l < r && t < b) {
            if (settings.pattern == 1)
                move_destination({destination_cursor.x, t});
            for (int y = t; y < b; ++y) {
                poll(stop);
                if (settings.pattern == 0)
                    move_destination({l, y});
                move_masks_y(y);
                int first = l, last = r - 1;
                if (settings.pattern == 1) {
                    const auto span = raster_stroke_detail::circle_span(int(ox), side, int(std::int64_t(y) - oy));
                    first = std::max(first, span[0]);
                    last = std::min(last, span[1]);
                }
                if (first <= last) {
                    move_destination({first, y});
                    // Square's caller already clipped its origin; CircleFill
                    // keeps the ORIGINAL integer origin while clipping spans.
                    const auto qx = std::int64_t(source_x) + first - (settings.pattern == 1 ? ox : l);
                    const auto qy = std::int64_t(source_y) + y - (settings.pattern == 1 ? oy : t);
                    SourceCursor cursor(source, qx, qy);
                    for (int x = first; x <= last; ++x) {
                        if (mask_free(x)) {
                            // Native Do8Bit consumes normalized source alpha, not
                            // the independent opacity weight; both copy terminals
                            // call the depth-specific Set8BitColor writer.
                            const auto source_sample = cursor.sample();
                            if (scratch.depth <= 8)
                                set_coverage(scratch, x, y,
                                             gaussian_weight(p, x, y, map_size, hardness, source_sample.a >> 8));
                            // Native Do24 uses the unweighted normalized source RGB
                            // even with Gaussian/AlphaWeightCopy and source alpha0.
                            else if (scratch.depth == 16 || scratch.depth == 24)
                                set_rgb(scratch, x, y, source_sample);
                            else {
                                const auto old = scratch.pixel(x, y);
                                const unsigned weight = gaussian_weight(p, x, y, map_size, hardness, initial_weight);
                                scratch.set_pixel(x, y,
                                                  raster_stroke_mix_pixel(old, source_sample, scratch.depth, terminal,
                                                                          std::uint16_t(weight)));
                            }
                        }
                        next_destination_x();
                        cursor.next();
                    }
                }
                if (settings.pattern == 1)
                    next_destination_y();
            }
        }
        dirty = unite(dirty, {l, t, r - l, b - t});
        ++dabs;
    }
    void walk(StampPoint end, float endpoint_strength, std::stop_token stop) {
        const auto ax = std::abs(std::int64_t(end.x) - previous.x), ay = std::abs(std::int64_t(end.y) - previous.y),
                   major = std::max(ax, ay), minor = std::min(ax, ay);
        if (major > retas::capacity::count)
            throw std::length_error("Stamp segment count overflow");
        charge(work, (std::uint64_t(major) + 1) * 2, max_work, "Stamp pressure preflight size overflow");
        const float increment =
            major ? f32(double(f32(double(endpoint_strength) - previous_strength)) / double(major)) : 0;
        const int hardness = settings.pattern ? settings.hardness : 100;
        // F32 repeated additions can drift past the endpoint. Scan the ACTUAL
        // sequence before footprint conversion/COW allocation, without clamping.
        float sample = previous_strength;
        int max_side = 1;
        for (std::int64_t step = 0; step <= major; ++step) {
            if (!(step % 256))
                poll(stop);
            const auto r = expanded_radius(radius, sample, hardness, settings.pressure_on != 0);
            max_side = std::max(max_side, std::max(1, int(std::trunc(double(r) * 2))));
            sample = f32(double(sample) + increment);
        }
        const auto w = std::uint64_t(std::min(max_side, scratch.width));
        const auto h = std::uint64_t(std::min(max_side, scratch.height));
        const auto per_dab = 1 + w * h * 3 + w + h;
        const auto steps = std::uint64_t(major) + 1;
        if (per_dab > (max_work - work) / steps)
            throw std::length_error("Stamp work overflow");
        work += steps * per_dab;
        const auto left =
            std::clamp<std::int64_t>(std::min(previous.x, end.x) - std::int64_t(max_side / 2), 0, scratch.width);
        const auto top =
            std::clamp<std::int64_t>(std::min(previous.y, end.y) - std::int64_t(max_side / 2), 0, scratch.height);
        const auto right = std::clamp<std::int64_t>(std::max(previous.x, end.x) - std::int64_t(max_side / 2) + max_side,
                                                    left, scratch.width);
        const auto bottom = std::clamp<std::int64_t>(
            std::max(previous.y, end.y) - std::int64_t(max_side / 2) + max_side, top, scratch.height);
        const auto cursor_right = right < scratch.width ? right + 1 : right;
        const auto cursor_bottom = settings.pattern == 1 && bottom < scratch.height ? bottom + 1 : bottom;
        if (selection_candidate && right > left && bottom > top) {
            (void)selection_x(int(left));
            (void)selection_x(int(right - 1));
            (void)selection_y(int(top));
            (void)selection_y(int(bottom - 1));
        }
        std::uint64_t reserve{};
        const auto tile_charge = [&](int tx, int ty) {
            poll(stop);
            const auto tile = scratch.tiles.find({tx, ty});
            if (tile == scratch.tiles.end() || tile->second.use_count() != 1)
                charge(reserve, scratch.tile_bytes() + 96, max_bytes, "Stamp pair storage overflow");
        };
        if (right > left && bottom > top)
            for (int ty = int(top) / 256; ty <= int(cursor_bottom - 1) / 256; ++ty) {
                for (int tx = int(left) / 256; tx <= int(cursor_right - 1) / 256; ++tx)
                    tile_charge(tx, ty);
                // CircleFill first MoveCursor uses the preceding dab's current X.
                // Only that old-X column can lie outside this pair's footprint.
                if (settings.pattern == 1 && destination_cursor.x >= 0 && destination_cursor.x < scratch.width) {
                    const int tx = destination_cursor.x / 256;
                    if (tx < int(left) / 256 || tx > int(cursor_right - 1) / 256)
                        tile_charge(tx, ty);
                }
            }
        charge(retained, reserve, max_bytes, "Stamp retained COW storage overflow");
        const double interval = settings.interval > 0 ? numeric_detail::binary64(double(settings.interval) * 0.01) : 0;
        const float twice = f32(double(radius) * 2);
        const int sx = previous.x < end.x ? 1 : -1, sy = previous.y < end.y ? 1 : -1;
        StampPoint p = previous;
        std::int64_t error = -major;
        sample = previous_strength;
        const auto segment = std::sqrt(double(ax) * double(ax) + double(ay) * double(ay));
        for (std::int64_t step = 0; step <= major; ++step) {
            poll(stop);
            const double spacing = numeric_detail::binary64(
                numeric_detail::binary64(double(twice) * double(settings.pressure_on ? sample : 1.0f)) * interval);
            const auto dx = double(std::int64_t(p.x) - previous.x), dy = double(std::int64_t(p.y) - previous.y);
            const double distance = numeric_detail::binary64(cumulative + std::sqrt(dx * dx + dy * dy));
            const auto since = legacy_rt_double_to_int(numeric_detail::binary64(distance - last_distance));
            if (!since)
                throw std::length_error("Stamp spacing distance exceeds int32");
            if (!dabs || double(*since) >= spacing) {
                dab(p, sample, stop);
                last_distance = distance;
            }
            if (step == major)
                break;
            if (ax >= ay) {
                p.x += sx;
                error += 2 * minor;
                if (error >= 0) {
                    error -= 2 * major;
                    p.y += sy;
                }
            } else {
                p.y += sy;
                error += 2 * minor;
                if (error >= 0) {
                    error -= 2 * major;
                    p.x += sx;
                }
            }
            sample = f32(double(sample) + increment);
        }
        cumulative = numeric_detail::binary64(cumulative + segment);
        previous = end;
        previous_strength = endpoint_strength;
        charge(work, std::uint64_t(dirty.width) * dirty.height, max_work, "Stamp final difference work overflow");
        changed = 0;
        for (int y = dirty.y; y < dirty.y + dirty.height; ++y) {
            poll(stop);
            for (int x = dirty.x; x < dirty.x + dirty.width; ++x)
                if (target_pixel(initial, x, y) != target_pixel(scratch, x, y))
                    ++changed;
        }
    }
};
StampTool::StampTool() : state_(std::make_shared<State>()) {
}
void StampTool::capture(std::shared_ptr<Document> source, std::size_t li, std::size_t pi, StampPoint anchor) {
    if (!source)
        throw std::invalid_argument("Stamp source Document is null");
    surface(*source, li, pi, false);
    anchor = plane_point(anchor, source->data.layers[li].common.resolution, plane(*source, li, pi)->common.resolution);
    const auto* p = plane(*source, li, pi);
    const auto& r = *p->raster;
    if (r.depth != 32 && r.depth != 64 &&
        (!r.contains(anchor.x, anchor.y) || !r.tiles.contains({anchor.x / 256, anchor.y / 256})))
        throw std::invalid_argument("Stamp packed/RGB capture requires bound physical backing");
    state_->source = std::move(source);
    state_->source_plane = p;
    state_->source_layer = li;
    state_->source_index = pi;
    state_->anchor = anchor;
    state_->destination.reset();
    state_->destination_plane = nullptr;
    ++state_->epoch;
}
void StampTool::clear() noexcept {
    state_->source.reset();
    state_->source_plane = nullptr;
    state_->destination.reset();
    state_->destination_plane = nullptr;
    ++state_->epoch;
}
bool StampTool::has_source() const noexcept {
    return bool(state_->source);
}
std::unique_ptr<StampToolSession> StampTool::begin(std::shared_ptr<Document> destination,
                                                   const StampToolSettings& settings, StampPoint start,
                                                   std::stop_token stop) {
    return begin_sample(std::move(destination), settings, start, 1, false, stop);
}
std::unique_ptr<StampToolSession> StampTool::begin_sample(std::shared_ptr<Document> destination,
                                                          const StampToolSettings& requested, StampPoint start,
                                                          double pressure, bool millimeters, std::stop_token stop) {
    poll(stop);
    if (!destination || !state_->source)
        throw std::invalid_argument("Stamp needs captured source and destination");
    const auto settings = requested;
    const auto source = state_->source;
    const auto epoch = state_->epoch;
    const auto sli = state_->source_layer, spi = state_->source_index;
    const auto* source_plane = state_->source_plane;
    const auto generation = destination->state_generation(), source_generation = source->state_generation();
    const auto selection_generation = destination->region_selection_generation();
    const auto grid_generation = destination->grid_generation(), guide_generation = destination->guide_generation();
    const auto selection = destination->region_selection;
    const auto& d = destination->data;
    if (d.current_layer < 0 || std::size_t(d.current_layer) >= d.layers.size() ||
        d.layers[std::size_t(d.current_layer)].current_plane < 0)
        throw std::invalid_argument("Stamp active target unavailable");
    const auto li = std::size_t(d.current_layer), pi = std::size_t(d.layers[li].current_plane);
    surface(*destination, li, pi, true);
    const auto radius = base_radius(settings, plane(*destination, li, pi)->common.resolution, millimeters);
    const auto strength = event_strength(settings, pressure);
    (void)expanded_radius(radius, strength, settings.pattern ? settings.hardness : 100, settings.pressure_on != 0);
    surface(*source, sli, spi, false);
    if (plane(*source, sli, spi) != source_plane)
        throw std::invalid_argument("Stamp captured source plane replaced");
    start = plane_point(start, d.layers[li].common.resolution, plane(*destination, li, pi)->common.resolution);
    const auto previous_destination = state_->destination.lock();
    const auto* target = plane(*destination, li, pi);
    if (previous_destination == destination && state_->destination_plane != target)
        throw std::invalid_argument("Stamp destination plane changed; capture again");
    const auto first = previous_destination == destination ? state_->first : start;
    const auto dx = std::int64_t(state_->anchor.x) - first.x, dy = std::int64_t(state_->anchor.y) - first.y;
    if (dx < std::numeric_limits<int>::min() || dx > std::numeric_limits<int>::max() ||
        dy < std::numeric_limits<int>::min() || dy > std::numeric_limits<int>::max())
        throw std::invalid_argument("Stamp source offset exceeds int32");
    std::uint64_t source_bytes{};
    data_charge(d, source_bytes);
    if (source != destination)
        data_charge(source->data, source_bytes);
    std::uint64_t mask_work{};
    if (destination->region_selection.mask) {
        const auto& mask = *destination->region_selection.mask;
        if (mask.width() < 0 || mask.height() < 0)
            throw std::invalid_argument("Stamp malformed selection carrier");
        mask_work = std::uint64_t(mask.width()) * mask.height();
        if (mask_work > max_work)
            throw std::length_error("Stamp selection snapshot work overflow");
        charge(source_bytes,
               ((std::uint64_t(mask.width()) + 31) / 32) * mask.height() * 4 +
                   ((std::uint64_t(mask.width()) + 255) / 256) * ((std::uint64_t(mask.height()) + 255) / 256) +
                   sizeof(BinaryMask),
               max_bytes, "Stamp selection storage overflow");
    }
    std::array<int, 2> selection_size{};
    std::uint64_t selection_storage{};
    if (destination->region_selection.active()) {
        const auto state = destination->region_selection.state;
        if (state < SelectionLayerState::FullPlane || state > SelectionLayerState::VectorIndicated)
            throw std::invalid_argument("Stamp invalid selection state");
        if (!destination->region_selection.mask && state != SelectionLayerState::FullPlane &&
            state != SelectionLayerState::Rectangle)
            throw std::invalid_argument("Stamp active mask state requires actual bitmap");
        selection_size = selection_carrier_size(destination->region_selection, d.base.width(), d.base.height());
        selection_storage = mask_bytes(selection_size[0], selection_size[1]);
        mask_work = std::uint64_t(selection_size[0]) * selection_size[1];
    }
    std::uint64_t retained{};
    charge(retained, source_bytes, max_bytes, "Stamp source storage overflow");
    charge(retained, source_bytes, max_bytes, "Stamp frozen storage overflow");
    charge(retained, source_bytes, max_bytes, "Stamp transient snapshot aliases size overflow");
    if (selection_storage)
        for (int copy = 0; copy < 3; ++copy)
            charge(retained, selection_storage, max_bytes, "Stamp prepared selection aliases size overflow");
    const auto raster_charge = [&](const Raster& r) {
        charge(retained, sizeof(Raster) + r.tiles.size() * 96ull, max_bytes,
               "Stamp retained raster metadata size overflow");
        for (const auto& [key, tile] : r.tiles) {
            (void)key;
            charge(retained, tile->size(), max_bytes, "Stamp retained logical tile aliases size overflow");
        }
    };
    raster_charge(*target->raster);
    raster_charge(*target->raster);
    raster_charge(*source_plane->raster);
    std::uint64_t work{};
    if (settings.pattern == 1 && settings.hardness < 100)
        charge(work, 193, max_work, "Stamp Gaussian setup size overflow");
    charge(work, source_bytes / 8 + 1, max_work, "Stamp snapshot work overflow");
    charge(work, mask_work, max_work, "Stamp bitmap preparation work overflow");
    poll(stop);
    auto verify = [&] {
        poll(stop);
        if (state_->epoch != epoch || state_->source != source || destination->state_generation() != generation ||
            source->state_generation() != source_generation ||
            destination->region_selection_generation() != selection_generation ||
            destination->grid_generation() != grid_generation || destination->guide_generation() != guide_generation ||
            plane(*destination, li, pi) != target || plane(*source, sli, spi) != source_plane ||
            destination->region_selection.mask != selection.mask)
            throw std::logic_error("Stamp binding changed during capture");
        surface(*destination, li, pi, true);
        surface(*source, sli, spi, false);
        if (destination->data.current_layer != int(li) || destination->data.layers[li].current_plane != int(pi))
            throw std::logic_error("Stamp target moved during capture");
    };
    auto i = std::make_unique<StampToolSession::Impl>();
    verify();
    i->before = frozen(d, stop);
    verify();
    if (source != destination) {
        i->source_before = frozen(source->data, stop);
        verify();
    }
    i->destination = destination;
    i->source_document = source;
    i->state = state_;
    i->li = li;
    i->pi = pi;
    i->sli = sli;
    i->spi = spi;
    i->target = target;
    i->source_plane = source_plane;
    surface_layout(i->before, li, pi, true);
    surface_layout(source == destination ? i->before : i->source_before, sli, spi, false);
    const auto& input = (source == destination ? i->before : i->source_before).layers.at(sli).planes.at(spi);
    const auto& owner = i->before.layers.at(li);
    const auto& output = owner.planes.at(pi);
    if (!input.raster || !output.raster)
        throw std::logic_error("Stamp plane changed during capture");
    i->source = *input.raster;
    i->scratch = *output.raster;
    i->initial = i->scratch;
    i->settings = settings;
    i->radius = radius;
    i->previous_strength = strength;
    i->previous = start;
    i->delta = {int(dx), int(dy)};
    i->generation = generation;
    i->source_generation = source_generation;
    i->selection = selection;
    i->mask_identity = selection.mask.get();
    if (selection.mask)
        i->selection.mask = std::make_shared<const BinaryMask>(*selection.mask);
    i->selection_generation = selection_generation;
    i->grid_generation = grid_generation;
    i->guide_generation = guide_generation;
    i->epoch = epoch;
    i->work = work;
    i->guard_work = source_bytes / 4 + mask_work + 1;
    i->retained = retained;
    i->target_ratio = numeric_detail::binary64(owner.common.resolution / output.common.resolution);
    i->selection_ratio = numeric_detail::binary64(i->before.base.dpi / output.common.resolution);
    if (!std::isfinite(i->target_ratio) || i->target_ratio <= 0 || !std::isfinite(i->selection_ratio) ||
        i->selection_ratio <= 0)
        throw std::invalid_argument("Stamp invalid inverse DPI ratio");
    i->reference = begin_reference32(i->initial, start);
    i->selected = i->selection;
    if (selection_storage) {
        i->selection_offset = {std::int64_t(i->selection.origin[0]) - owner.common.x,
                               std::int64_t(i->selection.origin[1]) - owner.common.y};
        i->selected.carrier_size = selection_size;
        i->selection_candidate = i->selection.mask ? std::make_unique<BinaryMask>(*i->selection.mask)
                                                   : std::make_unique<BinaryMask>(selection_size[0], selection_size[1]);
        if (!i->selection.mask) {
            const auto bounds = i->selection.bounds;
            const int left = int(std::clamp<std::int64_t>(bounds.x, 0, selection_size[0])),
                      top = int(std::clamp<std::int64_t>(bounds.y, 0, selection_size[1]));
            const int right = int(std::clamp<std::int64_t>(std::int64_t(bounds.x) + std::max(0, bounds.width), left,
                                                           selection_size[0])),
                      bottom = int(std::clamp<std::int64_t>(std::int64_t(bounds.y) + std::max(0, bounds.height), top,
                                                            selection_size[1]));
            for (int y = top; y < bottom; ++y) {
                poll(stop);
                for (int x = left; x < right; ++x)
                    i->selection_candidate->set(x, y);
            }
        }
    }
    auto session = std::unique_ptr<StampToolSession>(new StampToolSession(std::move(i)));
    verify();
    if (!session->impl_->current())
        throw std::logic_error("Stamp contents changed during capture");
    state_->destination = destination;
    state_->destination_plane = target;
    state_->first = first;
    return session;
}
StampToolSession::StampToolSession(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {
}
StampToolSession::~StampToolSession() = default;
void StampToolSession::cancel() noexcept {
    if (impl_->published)
        return;
    impl_->terminal = true;
    impl_->scratch = Raster{};
}
Raster StampToolSession::raster() const {
    const auto& input = impl_->terminal && !impl_->published ? impl_->initial : impl_->scratch;
    std::uint64_t output_bytes = impl_->retained;
    charge(output_bytes, sizeof(Raster) + input.tiles.size() * 96ull, max_bytes,
           "Stamp preview metadata size overflow");
    for (const auto& [key, tile] : input.tiles) {
        (void)key;
        charge(output_bytes, tile->size(), max_bytes, "Stamp preview retained bytes overflow");
    }
    Raster result = input;
    for (auto& [key, tile] : result.tiles) {
        (void)key;
        tile = std::make_shared<Bytes>(*tile);
    }
    return result;
}
StampToolResult StampToolSession::update(StampPoint p, std::stop_token stop) {
    return update_sample(p, 1, stop);
}
StampToolResult StampToolSession::update_sample(StampPoint p, double pressure, std::stop_token stop) {
    try {
        if (!impl_->current())
            return impl_->stale();
        poll(stop);
        p = plane_point(p, impl_->before.layers[impl_->li].common.resolution, impl_->scratch.resolution);
        if (p != impl_->previous)
            impl_->walk(p, event_strength(impl_->settings, pressure), stop);
        return impl_->result();
    } catch (const std::exception& e) {
        cancel();
        return failure(stop, e);
    }
}
StampToolResult StampToolSession::finish(StampPoint p, std::stop_token stop) {
    try {
        if (!impl_->current())
            return impl_->stale();
        poll(stop);
        p = plane_point(p, impl_->before.layers[impl_->li].common.resolution, impl_->scratch.resolution);
        impl_->walk(p, impl_->settings.pressure_on || impl_->settings.pressure_on_opacity ? 0.0f : 1.0f, stop);
        auto r = impl_->result();
        if (!impl_->dirty.width || !impl_->dirty.height) {
            impl_->terminal = true;
            return r;
        }
        const auto& owner = impl_->before.layers[impl_->li].common;
        const int left = mapped_integer(numeric_detail::binary64(double(r.dirty.x) * impl_->target_ratio)),
                  top = mapped_integer(numeric_detail::binary64(double(r.dirty.y) * impl_->target_ratio));
        const int right = mapped_integer(
                      numeric_detail::binary64(double(std::int64_t(r.dirty.x) + r.dirty.width) * impl_->target_ratio)),
                  bottom = mapped_integer(
                      numeric_detail::binary64(double(std::int64_t(r.dirty.y) + r.dirty.height) * impl_->target_ratio));
        const auto x = std::int64_t(owner.x) + left, y = std::int64_t(owner.y) + top,
                   width = std::int64_t(right) - left, height = std::int64_t(bottom) - top;
        if (x < std::numeric_limits<int>::min() || y < std::numeric_limits<int>::min() ||
            x + width > std::numeric_limits<int>::max() || y + height > std::numeric_limits<int>::max() ||
            width > std::numeric_limits<int>::max() || height > std::numeric_limits<int>::max())
            throw std::invalid_argument("Stamp document damage exceeds int32");
        r.document_damage = {int(x), int(y), int(width), int(height)};
        poll(stop);
        if (!impl_->current())
            return impl_->stale();
        auto& target = impl_->destination->data.layers[impl_->li].planes[impl_->pi];
        const bool old_changed = target.pixels_changed;
        std::uint64_t publication_bytes = impl_->retained;
        charge(publication_bytes, sizeof(Raster) + impl_->scratch.tiles.size() * 96ull, max_bytes,
               "Stamp publication metadata size overflow");
        for (const auto& [key, tile] : impl_->scratch.tiles) {
            (void)key;
            charge(publication_bytes, tile->size(), max_bytes, "Stamp publication logical aliases size overflow");
        }
        Raster publication = impl_->scratch;
        if (impl_->selection_candidate)
            impl_->selected.mask = std::make_shared<const BinaryMask>(std::move(*impl_->selection_candidate));
        poll(stop);
        if (!impl_->current())
            return impl_->stale();
        poll(stop);
        std::swap(*target.raster, publication);
        target.pixels_changed = true;
        try {
            if (impl_->selection_candidate)
                impl_->destination->commit_raster_selection(std::move(impl_->before), impl_->selection, impl_->selected,
                                                            "Stamp");
            else
                impl_->destination->commit(std::move(impl_->before), "Stamp", HistorySelection::PreserveCurrent);
        } catch (...) {
            std::swap(*target.raster, publication);
            target.pixels_changed = old_changed;
            throw;
        }
        impl_->terminal = impl_->published = true;
        r.performed = true;
        return r;
    } catch (const std::exception& e) {
        cancel();
        return failure(stop, e);
    }
}
}  // namespace retas
