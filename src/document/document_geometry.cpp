#include "retas/capacity.hpp"
#include "retas/document_geometry.hpp"
#include "retas/floating.hpp"
#include "retas/numeric.hpp"
#include "modal_document_guard.hpp"
#include "../canvas/raster/resolution_raster_internal.hpp"
#include "vector_document_geometry.hpp"
#include "../canvas/raster/raster_layer_expansion.hpp"
#include "../canvas/overlay_lengths.hpp"
#include "../vector/vector_indication.hpp"
#include "paper_setting_internal.hpp"
#include "canvas_bounds.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>

namespace retas {
namespace {
using modal_detail::poll;
int checked(std::int64_t v) {
    if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max())
        throw std::overflow_error("Document geometry exceeds signed pixel coordinates");
    return int(v);
}
struct Edges {
    int left, top, right, bottom;
};
Edges edges(Rect r) {
    if (r.width < 0 || r.height < 0)
        throw std::invalid_argument("Negative document geometry extent");
    return {r.x, r.y, checked(std::int64_t(r.x) + r.width), checked(std::int64_t(r.y) + r.height)};
}
Rect rect(Edges e) {
    return {e.left, e.top, checked(std::int64_t(e.right) - e.left), checked(std::int64_t(e.bottom) - e.top)};
}
int scaled(int v, double ratio) {
    const double product = numeric_detail::binary64(double(v) * ratio);
    const double integer = std::trunc(product);
    if (!std::isfinite(integer) || integer < std::numeric_limits<int>::min() ||
        integer > std::numeric_limits<int>::max())
        throw std::overflow_error("Plane geometry exceeds signed pixel coordinates");
    return int(integer);  // __ftol2 truncates each edge independently.
}
bool text_owner(std::uint32_t f) {
    return f == 0x40000800 || f == 0x48040800;
}
bool raster_owner(std::uint32_t f) {
    switch (f) {
    case 0x10000100:
    case 0x10010000:
    case 0x10000400:
    case 0x10008000:
    case 0x10020000:
    case 0x10040000:
    case 0x11000800:
    case 0x12000200:
    case 0x14002000:
    case 0x11001000:
    case 0x18004000:
        return true;
    default:
        return false;
    }
}
bool raster_plane(std::uint32_t f) {
    switch (f) {
    case 0x10000001:
    case 0x11110002:
    case 0x11410001:
    case 0x11210001:
    case 0x11220001:
    case 0x11240001:
    case 0x12100001:
    case 0x12400001:
    case 0x11110001:
        return true;
    default:
        return false;
    }
}
bool runtime_same(const GridState& a, const GridState& b, const GuideState& c, const GuideState& d) {
    using modal_detail::bits;
    using modal_detail::length;
    if (!bits(a.dpi, b.dpi) || a.origin != b.origin || a.subdivisions != b.subdivisions || a.enabled != b.enabled ||
        !length(a.spacing, b.spacing) || !bits(c.dpi, d.dpi) || c.origin != d.origin || c.enabled != d.enabled ||
        c.records.size() != d.records.size())
        return false;
    for (std::size_t i = 0; i < 2; ++i)
        if (!length(a.position[i], b.position[i]) || !length(c.position[i], d.position[i]))
            return false;
    for (std::size_t i = 0; i < c.records.size(); ++i)
        if (!length(c.records[i].position, d.records[i].position) ||
            c.records[i].orientation != d.records[i].orientation || c.records[i].marker != d.records[i].marker)
            return false;
    return true;
}
bool sources_same(const std::shared_ptr<const std::vector<FloatingSource>>& a,
                  const std::shared_ptr<const std::vector<FloatingSource>>& b) {
    if (bool(a) != bool(b) || (a && a->size() != b->size()))
        return false;
    if (a)
        for (std::size_t i = 0; i < a->size(); ++i)
            if ((*a)[i].layer != (*b)[i].layer || (*a)[i].planes != (*b)[i].planes)
                return false;
    return true;
}
void validate_raster(const Plane& p) {
    if (p.opaque || !raster_plane(p.family) || !p.raster)
        throw std::invalid_argument("Unsupported document geometry plane family");
    const auto& r = *p.raster;
    const bool color = (r.depth == 32 || r.depth == 64), rgb = r.depth == 24;
    if ((r.depth != 1 && r.depth != 2 && r.depth != 8 && r.depth != 16 && !rgb && !color) ||
        r.color_order != (color ? 3
                          : rgb ? 4
                                : 0))
        throw std::invalid_argument("Document geometry crop requires a native normal offscreen storage profile");
    if (r.width < 1 || r.height < 1 || r.width > retas::capacity::extent || r.height > retas::capacity::extent ||
        static_cast<std::uint64_t>(r.width) * r.height > retas::capacity::pixels || !std::isfinite(r.resolution) ||
        r.resolution <= 0 || r.width != p.common.width || r.height != p.common.height || r.depth != p.common.depth ||
        !modal_detail::bits(r.resolution, p.common.resolution))
        throw std::invalid_argument("Invalid geometry raster metadata");
    for (const auto& [key, tile] : r.tiles)
        if (key.x < 0 || key.y < 0 || std::int64_t(key.x) * 256 >= r.width || std::int64_t(key.y) * 256 >= r.height ||
            !tile || tile->size() != r.tile_bytes())
            throw std::invalid_argument("Invalid geometry raster tile");
    if (!p.specific.empty()) {
        Reader old(p.specific);
        (void)old.section();
    }
}
void validate(const DocumentData& d, std::uint64_t& allocation, std::uint64_t& work, std::stop_token stop,
              bool native_metadata = false) {
    if (d.unrestored_external_content)
        throw std::invalid_argument("Unrestored external content cannot change document geometry");
    for (const auto& l : d.layers) {
        poll(stop);
        if (l.opaque || (!raster_owner(l.family) && l.family != 0x40001000 && !text_owner(l.family) &&
                         !vector_geometry_detail::owner(l.family) && !(native_metadata && l.family == 0x40000200)))
            throw std::invalid_argument("Unsupported document geometry layer family");
        if (!std::isfinite(l.common.resolution) || l.common.resolution <= 0)
            throw std::invalid_argument("Invalid geometry layer metadata");
        if (vector_geometry_detail::owner(l.family)) {
            vector_geometry_detail::validate(l, allocation, work, stop);
            continue;
        }
        for (const auto& p : l.planes) {
            if ((l.family == 0x40001000 && (p.family == 0x40001008 || p.family == 0x40002008)) ||
                (text_owner(l.family) && p.family == 0x40000004) ||
                (native_metadata && l.family == 0x40000200 && p.family == 0x40000010)) {
                if (p.opaque || p.raster || !std::isfinite(p.common.resolution) || p.common.resolution <= 0)
                    throw std::invalid_argument("Invalid geometry frame child");
            } else
                validate_raster(p);
        }
    }
}
Bytes empty_tile(const Raster& r) {
    Bytes b(r.tile_bytes(), 0);
    if (r.depth == 24)
        std::fill(b.begin(), b.end(), 255);
    if (r.depth == 32 || r.depth == 64) {
        const int bytes = r.depth / 8;
        for (std::size_t i = 0; i < b.size(); i += bytes)
            std::fill_n(b.begin() + i, r.depth == 32 ? 3 : 6, 255);
    }
    return b;
}
Raster crop(const Raster& source, Edges e, std::uint64_t& allocation, std::uint64_t& work, std::stop_token stop,
            bool sparse = false) {
    Raster out(checked(std::int64_t(e.right) - e.left), checked(std::int64_t(e.bottom) - e.top), source.depth,
               source.resolution);
    if (sparse)
        out.color_order = source.color_order;
    const int left = std::max(0, e.left), top = std::max(0, e.top), right = std::min(source.width, e.right),
              bottom = std::min(source.height, e.bottom);
    if (e.left == 0 && e.top == 0 && out.width == source.width && out.height == source.height)
        return source;
    if (left >= right || top >= bottom)
        return out;
    modal_detail::charge(work, std::uint64_t(right - left) * (bottom - top), modal_detail::max_work,
                         "Document geometry crop exceeds representable size samples");
    modal_detail::charge(allocation, out.tile_bytes(), modal_detail::max_bytes,
                         "Document geometry scratch storage overflow");
    const auto initialize = empty_tile(out);
    const int bytes = out.depth / 8;
    const auto ensure = [&](int x, int y) -> Bytes& {
        const TileCoord key{x / 256, y / 256};
        auto it = out.tiles.find(key);
        if (it == out.tiles.end()) {
            modal_detail::charge(allocation, out.tile_bytes() + 96, modal_detail::max_bytes,
                                 "Document geometry storage overflow");
            it = out.tiles.emplace(key, std::make_shared<Bytes>(initialize)).first;
        }
        return *it->second;
    };
    for (int ty = top / 256; ty <= (bottom - 1) / 256; ++ty)
        for (int tx = left / 256; tx <= (right - 1) / 256; ++tx) {
            poll(stop);
            const int sx0 = std::max(left, tx * 256), sy0 = std::max(top, ty * 256),
                      sx1 = std::min(right, tx * 256 + 256), sy1 = std::min(bottom, ty * 256 + 256);
            const auto it = source.tiles.find({tx, ty});
            if (sparse && it == source.tiles.end())
                continue;
            if (sparse && (!it->second || it->second->size() != source.tile_bytes()))
                throw std::invalid_argument("Invalid canvas tile");
            // Native same-format Copy(mode1) writes default samples for a missing
            // partial block; an aligned whole missing block remains unallocated.
            if ((out.depth == 1 || out.depth == 2 || out.depth == 8 || out.depth == 32) && it == source.tiles.end() &&
                e.left % 256 == 0 && e.top % 256 == 0 && sx1 - sx0 == 256 && sy1 - sy0 == 256)
                continue;
            for (int sy = sy0; sy < sy1; ++sy) {
                poll(stop);
                for (int sx = sx0; sx < sx1;) {
                    const int dx = sx - e.left, dy = sy - e.top, n = std::min(sx1 - sx, 256 - dx % 256);
                    auto& target = ensure(dx, dy);
                    if (out.depth < 8) {
                        const unsigned mask = (1u << out.depth) - 1;
                        for (int i = 0; i < n; ++i) {
                            const auto sp = std::size_t(sy % 256) * 256 + (sx + i) % 256,
                                       dp = std::size_t(dy % 256) * 256 + (dx + i) % 256;
                            const auto ss = 8 - out.depth - (sp * out.depth) % 8,
                                       ds = 8 - out.depth - (dp * out.depth) % 8;
                            unsigned sample = it == source.tiles.end()
                                                  ? 0
                                                  : (unsigned((*it->second)[sp * out.depth / 8]) >> ss) & mask;
                            if (!sparse && out.depth == 2 && e.left % 256 != 0 && sample == 1)
                                sample = 0;  // Get2BitColorFast normalizes undefined code1.
                            auto& value = target[dp * out.depth / 8];
                            value = std::uint8_t((unsigned(value) & ~(mask << ds)) | (sample << ds));
                        }
                    } else if (it != source.tiles.end()) {
                        const auto src = (std::size_t(sy % 256) * 256 + sx % 256) * bytes,
                                   dst = (std::size_t(dy % 256) * 256 + dx % 256) * bytes;
                        std::copy_n(it->second->begin() + src, std::size_t(n) * bytes, target.begin() + dst);
                    }
                    sx += n;
                }
            }
            if (sparse)
                continue;
            const bool present = it != source.tiles.end(), x_aligned = e.left % 256 == 0, y_aligned = e.top % 256 == 0;
            const bool optimized = out.depth == 1 || out.depth == 2 || out.depth == 32;
            const bool next_x = (!x_aligned && (present ? (optimized || out.depth == 8)
                                                        : (out.depth == 8 || out.depth == 16 || out.depth == 24))) ||
                                (!present && out.depth == 64);
            const int end_x = sx1 - e.left, end_y = sy1 - e.top;
            if (next_x && end_x % 256 == 0 && end_x < out.width) {
                for (int sy = sy0; sy < sy1; ++sy)
                    (void)ensure(end_x, sy - e.top);
            }
            if (optimized && x_aligned && !(y_aligned && sx1 - sx0 == 256) && end_y % 256 == 0 && end_y < out.height)
                (void)ensure(sx0 - e.left, end_y);
        }
    return out;
}
bool signaling_nan(double value) {
    const auto bits = std::bit_cast<std::uint64_t>(value);
    return (bits & 0x7ff0000000000000ull) == 0x7ff0000000000000ull && (bits & 0x000fffffffffffffull) &&
           !(bits & 0x0008000000000000ull);
}
void copy_length(Length& destination, const Length& source) {
    destination.value = source.value;
    if (source.unit != -2)
        destination.unit = source.unit;
    if (source.reference > 0)
        destination.reference = source.reference;
}
int origin_pixels(const Length& length, double dpi) {
    using numeric_detail::binary64;
    double value{};
    switch (length.unit) {
    case 0:
        if (length.reference == 0)
            return 0;
        if (!std::isfinite(length.reference))
            throw std::invalid_argument("Invalid active resolution Frame origin reference");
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
        return 0;  // Native unit4 and unknown units take the zero branch.
    }
    if (!std::isfinite(length.value))
        throw std::invalid_argument("Invalid active resolution Frame origin value");
    const auto result = legacy_rt_double_to_int(value);
    if (!result)
        throw std::invalid_argument("Resolution Frame origin exceeds numeric domain");
    return *result;
}
enum class ResizeMode { Generic, Fit, Paper };
void resize(DocumentData& d, Rect target, const std::array<Length, 2>& dimensions, std::uint64_t& allocation,
            std::stop_token stop, ResizeMode mode = ResizeMode::Generic, std::uint64_t* work_used = nullptr) {
    const bool native = mode != ResizeMode::Generic;
    std::uint64_t local_work{};
    auto& work = work_used ? *work_used : local_work;
    validate(d, allocation, work, stop, native);
    const auto t = edges(target);
    for (auto& l : d.layers) {
        poll(stop);
        const bool vector = vector_geometry_detail::owner(l.family);
        Edges child_target = t;  // 62E240 ->620690 passes global edges to vector children.
        if (!vector || native)
            child_target = {checked(std::int64_t(t.left) - l.common.x), checked(std::int64_t(t.top) - l.common.y),
                            checked(std::int64_t(t.right) - l.common.x), checked(std::int64_t(t.bottom) - l.common.y)};
        if (vector)
            vector_geometry_detail::crop(l, rect(child_target), allocation, work, stop);
        for (auto& p : l.planes) {
            poll(stop);
            const double ratio = numeric_detail::binary64(p.common.resolution / l.common.resolution);
            if (!std::isfinite(ratio) || ratio <= 0)
                throw std::invalid_argument("Invalid geometry plane resolution ratio");
            const Edges pe{scaled(child_target.left, ratio), scaled(child_target.top, ratio),
                           scaled(child_target.right, ratio), scaled(child_target.bottom, ratio)};
            const auto pr = rect(pe);
            if (pr.width < 0 || pr.height < 0 ||
                ((native ? bool(p.raster) : !vector) && (pr.width < 1 || pr.height < 1)))
                throw std::invalid_argument("Geometry crop produced an empty plane");
            if (p.raster) {
                p.raster = crop(*p.raster, pe, allocation, work, stop);
                p.pixels_changed = true;
            }
            p.common.width = pr.width;
            p.common.height = pr.height;
        }
        l.common.width = target.width;
        l.common.height = target.height;
        if (native && l.family == 0x40001000) {
            // 61EE50 calls620690 -> Frame SetPoint(0), then restores cachedXY.
            d.base.lengths[2] = {
                double(checked(std::int64_t(origin_pixels(d.base.lengths[2], d.base.dpi)) - l.common.x)), 0,
                d.base.dpi};
            d.base.lengths[3] = {
                double(checked(std::int64_t(origin_pixels(d.base.lengths[3], d.base.dpi)) - l.common.y)), 0,
                d.base.dpi};
        }
        if (l.family != 0x40001000 && !text_owner(l.family))
            l.common.x = l.common.y = 0;
    }
    copy_length(d.base.lengths[0], dimensions[0]);
    copy_length(d.base.lengths[1], dimensions[1]);
    if (mode != ResizeMode::Fit && d.base.frame_mode == 0) {
        copy_length(d.base.lengths[4], dimensions[0]);
        copy_length(d.base.lengths[5], dimensions[1]);
        d.base.lengths[2] = {double(target.width / 2), 0, d.base.dpi};
        d.base.lengths[3] = {double(target.height / 2), 0, d.base.dpi};
    }
}
void fit_resize(DocumentData& d, bool& indication_active, Rect target, std::uint64_t& allocation,
                std::stop_token stop) {
    std::uint64_t work{};
    validate(d, allocation, work, stop, true);
    vector_indication_detail::clear_marks(d, indication_active, allocation, work, stop);
    indication_active = false;
    const int dx = checked(-std::int64_t(target.x)), dy = checked(-std::int64_t(target.y));
    const int old_width = d.base.width(), old_height = d.base.height();
    if (dx || dy)
        for (auto& l : d.layers) {
            poll(stop);
            if (l.family == 0x40001000) {
                l.common.x = checked(std::int64_t(l.common.x) + dx);
                l.common.y = checked(std::int64_t(l.common.y) + dy);
                d.base.lengths[2] = {double(checked(std::int64_t(origin_pixels(d.base.lengths[2], d.base.dpi)) + dx)),
                                     0, d.base.dpi};
                d.base.lengths[3] = {double(checked(std::int64_t(origin_pixels(d.base.lengths[3], d.base.dpi)) + dy)),
                                     0, d.base.dpi};
            } else
                layer_move_detail::move_geometry_layer(l, dx, dy, old_width, old_height, allocation, work, stop);
        }
    const std::array<Length, 2> dimensions{
        {{double(target.width), 0, d.base.dpi}, {double(target.height), 0, d.base.dpi}}};
    resize(d, {0, 0, target.width, target.height}, dimensions, allocation, stop, ResizeMode::Fit, &work);
    for (std::size_t i = 0; i < 2; ++i) {
        d.base.lengths[14 + i] = dimensions[i];
        d.base.lengths[2 + i] = {
            double(checked(std::int64_t(origin_pixels(d.base.lengths[2 + i], d.base.dpi)) + (i ? dy : dx))), 0,
            d.base.dpi};
    }
}
void resolution(DocumentData& d, const ImageResolutionRequest& request, bool change, std::uint64_t& allocation,
                std::stop_token stop, bool paper = false, std::uint64_t* work_used = nullptr) {
    const double old_dpi = d.base.dpi, effective = request.resample ? request.dpi : old_dpi;
    const int old_width = d.base.width(), old_height = d.base.height();
    if (change) {
        resolution_detail::Budget budget{allocation, work_used ? *work_used : 0, stop};
        validate(d, budget.bytes, budget.work, stop, paper);
        for (auto& l : d.layers) {
            poll(stop);
            const double root_dpi = l.common.resolution;
            const bool vector = vector_geometry_detail::owner(l.family);
            if (vector)
                vector_geometry_detail::resolution(l, old_width, old_height, request.pixel_width, request.pixel_height,
                                                   effective, budget.bytes, budget.work, stop);
            for (auto& p : l.planes) {
                poll(stop);
                const double ratio = numeric_detail::binary64(p.common.resolution / root_dpi);
                if (!std::isfinite(ratio) || ratio <= 0)
                    throw std::invalid_argument("Invalid resolution plane ratio");
                const int width = scaled(request.pixel_width, ratio), height = scaled(request.pixel_height, ratio);
                const double dpi = numeric_detail::binary64(effective * ratio);
                if (width < 0 || height < 0 || ((paper ? bool(p.raster) : !vector) && (width == 0 || height == 0)) ||
                    !std::isfinite(dpi) || dpi <= 0)
                    throw std::invalid_argument("Resolution produced invalid plane geometry");
                if (p.raster) {
                    const Rect source{checked(-std::int64_t(l.common.x) - p.common.x),
                                      checked(-std::int64_t(l.common.y) - p.common.y), scaled(old_width, ratio),
                                      scaled(old_height, ratio)};
                    p.raster = resolution_detail::resample(*p.raster, source, width, height, dpi, budget);
                    p.pixels_changed = true;
                    p.common.x = p.common.y = 0;
                }
                p.common.width = width;
                p.common.height = height;
                p.common.resolution = dpi;
            }
            if (l.family == 0x40001000) {
                // Serialized Frame owners load with runtime suppression +100=0.
                // This is not a visibility/lock flag. SetPoint adjusts the page
                // origin using OLD document DPI, before the worker updates it.
                const int x = checked(std::int64_t(origin_pixels(d.base.lengths[2], old_dpi)) - l.common.x);
                const int y = checked(std::int64_t(origin_pixels(d.base.lengths[3], old_dpi)) - l.common.y);
                d.base.lengths[2] = {double(x), 0, old_dpi};
                d.base.lengths[3] = {double(y), 0, old_dpi};
            }
            if (!text_owner(l.family))
                l.common.x = l.common.y = 0;
            l.common.width = request.pixel_width;
            l.common.height = request.pixel_height;
            l.common.resolution = effective;
        }
        allocation = budget.bytes;
        if (work_used)
            *work_used = budget.work;
    }
    const std::array<Length, 2> page{
        {{double(request.pixel_width), 0, effective}, {double(request.pixel_height), 0, effective}}};
    copy_length(d.base.lengths[0], page[0]);
    copy_length(d.base.lengths[1], page[1]);
    d.base.dpi = effective;
    if (d.base.frame_mode == 0) {
        copy_length(d.base.lengths[4], page[0]);
        copy_length(d.base.lengths[5], page[1]);
        d.base.lengths[2] = {double(request.pixel_width / 2), 0, effective};
        d.base.lengths[3] = {double(request.pixel_height / 2), 0, effective};
    }
    copy_length(d.base.lengths[14], request.width);
    copy_length(d.base.lengths[15], request.height);
    d.base.dialog_dpi = request.dpi;
}
int paper_round(double value) {
    const auto n = legacy_rt_double_to_int(value);
    if (!n)
        throw std::invalid_argument("Paper Setting number exceeds signed pixels");
    return *n;
}
void paper_extent(int w, int h) {
    if (w < 1 || h < 1 || w > retas::capacity::extent || h > retas::capacity::extent ||
        static_cast<std::uint64_t>(w) * h > retas::capacity::pixels)
        throw std::invalid_argument("Paper Setting extent exceeds supported raster domain");
}
Rect paper_canvas(const BaseInfo& b, const PaperSettingRequest& r) {
    const int fw = overlay_detail::pixels(b.lengths[4], b.dpi), fh = overlay_detail::pixels(b.lengths[5], b.dpi);
    const int w = checked(std::int64_t(paper_round(numeric_detail::binary64(double(fw) * r.ratio_x))) +
                          overlay_detail::pixels(b.lengths[6], b.dpi) + overlay_detail::pixels(b.lengths[8], b.dpi));
    const int h = checked(std::int64_t(paper_round(numeric_detail::binary64(double(fh) * r.ratio_y))) +
                          overlay_detail::pixels(b.lengths[7], b.dpi) + overlay_detail::pixels(b.lengths[9], b.dpi));
    paper_extent(w, h);
    const int dx = checked(std::int64_t(b.width()) - w), dy = checked(std::int64_t(b.height()) - h);
    int x{}, y{};
    switch (r.canvas_anchor) {
    case 2:
        x = dx / 2;
        break;
    case 3:
        x = dx;
        break;
    case 4:
        x = dx;
        y = dy / 2;
        break;
    case 5:
        x = dx;
        y = dy;
        break;
    case 6:
        x = dx / 2;
        y = dy;
        break;
    case 7:
        y = dy;
        break;
    case 8:
        y = dy / 2;
        break;
    case 9:
        x = dx / 2;
        y = dy / 2;
        break;
    default:
        break;
    }
    const Rect target{x, y, w, h};
    (void)edges(target);
    return target;
}
bool paper_place(DocumentData& d, int position) {
    auto& b = d.base;
    if (b.frame_mode == 0) {
        b.lengths[2] = {double(b.width() / 2), 0, b.dpi};
        b.lengths[3] = {double(b.height() / 2), 0, b.dpi};
        return true;
    }
    const auto owner = std::ranges::find_if(d.layers, [](const Layer& l) { return l.family == 0x40001000; });
    if (owner == d.layers.end())
        return false;
    if (owner->opaque)
        throw std::invalid_argument("Paper placement requires a decoded Frame owner");
    const auto origin = std::ranges::find_if(owner->planes, [](const Plane& p) { return p.family == 0x40001008; });
    if (origin == owner->planes.end())
        return false;
    if (origin->opaque || origin->raster)
        throw std::invalid_argument("Paper placement requires an ordinary Origin child");
    const int w = overlay_detail::pixels(b.lengths[4], b.dpi), h = overlay_detail::pixels(b.lengths[5], b.dpi);
    if (w < 0 || h < 0)
        throw std::invalid_argument("Negative Paper current Frame extent");
    const int l = overlay_detail::pixels(b.lengths[6], b.dpi), t = overlay_detail::pixels(b.lengths[7], b.dpi),
              right = checked(std::int64_t(b.width()) - overlay_detail::pixels(b.lengths[8], b.dpi)),
              bottom = checked(std::int64_t(b.height()) - overlay_detail::pixels(b.lengths[9], b.dpi));
    int left = l, top = t;
    if (position == 2 || position == 3)
        left = checked(std::int64_t(right) - w);
    if (position == 3 || position == 4)
        top = checked(std::int64_t(bottom) - h);
    if (position == 5) {
        // Translate the current rectangle by the difference of its signed
        // centers, then compute the translated center (odd/negative matters).
        left = checked(std::int64_t(origin_pixels(b.lengths[2], b.dpi)) - w / 2);
        top = checked(std::int64_t(origin_pixels(b.lengths[3], b.dpi)) - h / 2);
        const int oldx = checked(std::int64_t(left) * 2 + w) / 2, oldy = checked(std::int64_t(top) * 2 + h) / 2;
        left = checked(std::int64_t(left) + checked(std::int64_t(l) + right) / 2 - oldx);
        top = checked(std::int64_t(top) + checked(std::int64_t(t) + bottom) / 2 - oldy);
    }
    const int x = checked(std::int64_t(left) * 2 + w) / 2, y = checked(std::int64_t(top) * 2 + h) / 2;
    b.lengths[2] = {double(x), 0, b.dpi};
    b.lengths[3] = {double(y), 0, b.dpi};
    return true;
}
void paper_apply(DocumentData& d, bool& active, const std::filesystem::path& path, paper_setting_detail::Context& c,
                 std::uint64_t& storage, std::stop_token stop) {
    std::uint64_t work{};
    vector_indication_detail::clear_marks(d, active, storage, work, stop);
    active = false;
    const auto target = paper_canvas(d.base, c.request);
    c.outcome.canvas_target = target;
    c.outcome.canvas_changed = target.width != d.base.width() || target.height != d.base.height();
    c.outcome.resolution_applied = c.request.scale_percent != d.base.scale;
    std::optional<DocumentData> backup_source;
    bool backup_needed = c.outcome.canvas_changed;
    if (c.request.backup && (c.outcome.canvas_changed || c.outcome.resolution_applied)) {
        modal_detail::data_charge(d, storage);
        backup_source = modal_detail::frozen(d, stop);
    }
    if (c.outcome.canvas_changed)
        resize(d, target, {{{double(target.width), 0, d.base.dpi}, {double(target.height), 0, d.base.dpi}}}, storage,
               stop, ResizeMode::Paper, &work);
    if (c.outcome.resolution_applied) {
        const double old = d.base.scale, factor = numeric_detail::binary64(old / c.request.scale_percent);
        const int w = paper_round(numeric_detail::binary64(d.base.width() * factor)),
                  h = paper_round(numeric_detail::binary64(d.base.height() * factor));
        paper_extent(w, h);
        const double dpi =
            numeric_detail::binary64(numeric_detail::binary64(d.base.dpi / c.request.scale_percent) * old);
        if (!std::isfinite(dpi) || dpi <= 0)
            throw std::invalid_argument("Invalid Paper resolution");
        const bool change = w != d.base.width() || h != d.base.height() || dpi != d.base.dpi;
        backup_needed |= change;
        const ImageResolutionRequest request{{double(w), 0, dpi}, {double(h), 0, dpi}, dpi, w, h, true};
        resolution(d, request, change, storage, stop, true, &work);
        d.base.scale = c.request.scale_percent;
    }
    c.outcome.frame_position_applied = paper_place(d, c.request.frame_position);
    if (backup_source && backup_needed)
        c.backup = paper_setting_detail::prepare_backup(*backup_source, path, *c.frozen_options, storage, work, stop);
    c.outcome.accepted = true;
}
}  // namespace
Raster canvas_detail::reframe(const Raster& source, Rect bounds, std::stop_token stop) {
    std::uint64_t bytes{}, work{};
    return crop(source, edges(bounds), bytes, work, stop, true);
}
TrimPacket trim_packet(const RegionSelection& s) {
    return {s.bounds, s.origin, static_cast<std::int32_t>(s.state)};
}
bool can_trim_document(const TrimPacket& p) noexcept {
    return p.state != 0;
}
Rect image_size_target(const BaseInfo& base, const ImageSizeRequest& request) {
    if (signaling_nan(request.width.reference) || signaling_nan(request.height.reference))
        throw std::invalid_argument("Signaling NaN dimension reference is outside the geometry profile");
    auto proposed = base;
    proposed.lengths[0] = request.width;
    proposed.lengths[1] = request.height;
    const int w = proposed.width(), h = proposed.height();
    if (w < 64 || h < 64 || w > 20000 || h > 20000)
        throw std::invalid_argument("ImageSize dimensions must be64..20000 pixels");
    if (request.placement < 1 || request.placement > 10)
        throw std::invalid_argument("Invalid ImageSize placement");
    const int dx = base.width() - w, dy = base.height() - h;
    int x{}, y{};
    switch (request.placement) {
    case 2:
        x = dx / 2;
        break;
    case 3:
        x = dx;
        break;
    case 4:
        x = dx;
        y = dy / 2;
        break;
    case 5:
        x = dx;
        y = dy;
        break;
    case 6:
        x = dx / 2;
        y = dy;
        break;
    case 7:
        y = dy;
        break;
    case 8:
        y = dy / 2;
        break;
    case 9:
        x = dx / 2;
        y = dy / 2;
        break;
    case 10:
        x = checked(-std::int64_t(request.custom[0]));
        y = checked(-std::int64_t(request.custom[1]));
        break;
    default:
        break;
    }
    Rect result{x, y, w, h};
    (void)edges(result);
    return result;
}
std::optional<Rect> trim_document_target(const BaseInfo& base, const TrimPacket& packet) {
    const auto c = edges(packet.candidate);
    const int w = base.width(), h = base.height();
    const int x = checked(-std::int64_t(packet.carrier_origin[0])),
              y = checked(-std::int64_t(packet.carrier_origin[1]));
    const Edges result{std::max(c.left, x), std::max(c.top, y), std::min(c.right, checked(std::int64_t(w) + x)),
                       std::min(c.bottom, checked(std::int64_t(h) + y))};
    if (result.left >= result.right || result.top >= result.bottom)
        return {};
    return rect(result);
}
bool can_fit_camera_frame(const DocumentData& d) noexcept {
    return std::ranges::any_of(d.layers, [](const Layer& l) { return l.family == 0x40001000; });
}
std::optional<Rect> fit_camera_frame_target(const DocumentData& d, std::stop_token stop) {
    poll(stop);
    const auto owner = std::ranges::find_if(d.layers, [](const Layer& l) { return l.family == 0x40001000; });
    if (owner == d.layers.end())
        return {};
    if (owner->opaque || owner->planes.size() > retas::capacity::count || !std::isfinite(d.base.dpi) || d.base.dpi <= 0)
        throw std::invalid_argument("Invalid Fit Camera Frame source");
    Edges bounds{};
    bool nonempty{};
    const auto index = std::size_t(owner - d.layers.begin());
    for (std::size_t i = 0; i < owner->planes.size(); ++i) {
        poll(stop);
        if (!(owner->planes[i].family & 0xf000u))
            continue;
        const auto geometry = frame_geometry(d, {index, i}, false);
        Edges box{INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN};
        for (auto p : geometry.corners) {
            box.left = std::min(box.left, p.x);
            box.top = std::min(box.top, p.y);
            box.right = std::max(box.right, p.x);
            box.bottom = std::max(box.bottom, p.y);
        }
        if (box.left >= box.right || box.top >= box.bottom)
            continue;
        if (!nonempty) {
            bounds = box;
            nonempty = true;
        } else {
            bounds = {std::min(bounds.left, box.left), std::min(bounds.top, box.top), std::max(bounds.right, box.right),
                      std::max(bounds.bottom, box.bottom)};
        }
    }
    const auto& b = d.base;
    bounds = {checked(std::int64_t(bounds.left) + owner->common.x - overlay_detail::pixels(b.lengths[6], b.dpi)),
              checked(std::int64_t(bounds.top) + owner->common.y - overlay_detail::pixels(b.lengths[7], b.dpi)),
              checked(std::int64_t(bounds.right) + owner->common.x + overlay_detail::pixels(b.lengths[8], b.dpi)),
              checked(std::int64_t(bounds.bottom) + owner->common.y + overlay_detail::pixels(b.lengths[9], b.dpi))};
    return rect(bounds);
}
DocumentGeometryOutcome Document::fit_camera_frame(bool confirmed, std::stop_token stop) {
    require_no_floating_transform();
    poll(stop);
    const auto target = fit_camera_frame_target(data, stop);
    if (!target)
        return {};
    if (!confirmed || (target->width == data.base.width() && target->height == data.base.height()))
        return {false, false, *target};
    if (target->width < 1 || target->height < 1 || target->width > retas::capacity::extent ||
        target->height > retas::capacity::extent ||
        static_cast<std::uint64_t>(target->width) * target->height > retas::capacity::pixels)
        throw std::invalid_argument("Fit Camera Frame dimensions exceed the supported raster domain");
    return apply_document_geometry(*target, {}, true, stop, nullptr, true);
}
PaperSettingOutcome Document::change_paper_setting(const PaperSettingRequest& request, bool confirmed,
                                                   std::stop_token stop) {
    return change_paper_setting(request, PaperSettingBackup{}, confirmed, stop);
}
PaperSettingOutcome Document::change_paper_setting(const PaperSettingRequest& request, const PaperSettingBackup& backup,
                                                   bool confirmed, std::stop_token stop) {
    require_no_floating_transform();
    poll(stop);
    if (!can_change_paper_setting(data) || !confirmed)
        return {};
    const auto packet = request;
    if (!std::isfinite(packet.ratio_x) || packet.ratio_x < 1 || packet.ratio_x > 10 || !std::isfinite(packet.ratio_y) ||
        packet.ratio_y < 1 || packet.ratio_y > 10 || packet.canvas_anchor < 1 || packet.canvas_anchor > 9 ||
        !std::isfinite(packet.scale_percent) || packet.scale_percent < 10 || packet.scale_percent > 100 ||
        packet.frame_position < 1 || packet.frame_position > 5 || !std::isfinite(data.base.scale) ||
        data.base.scale <= 0 || !std::isfinite(data.base.dpi) || data.base.dpi <= 0)
        throw std::invalid_argument("Invalid Paper Setting packet");
    paper_setting_detail::Context context;
    context.request = packet;
    context.options = &backup;
    const auto result = apply_document_geometry({}, {}, true, stop, nullptr, false, &context);
    context.outcome.floating_settled = result.floating_settled;
    return std::move(context.outcome);
}
DocumentGeometryOutcome Document::apply_document_geometry(Rect target, const std::array<Length, 2>& dimensions,
                                                          bool change, std::stop_token stop,
                                                          const ImageResolutionRequest* request, bool fit_camera,
                                                          paper_setting_detail::Context* paper) {
    require_no_floating_transform();
    poll(stop);
    const auto generation = state_generation_, selection_generation = region_selection_generation_,
               grid_generation = grid_generation_, guide_generation = guide_generation_,
               floating_generation = floating_selection_generation_;
    const auto initial_floating = floating_selection_;
    const auto initial_attached = attached_temporary_layers_;
    const auto attached_generation = attached_temporary_generation_;
    const auto indication_before = vector_indication_active;
    const auto indication_flags = application_vector_selection_flags;
    const bool floating = has_floating_selection();
    if (!change && !floating && !request)
        return {false, false, target};
    auto selected = region_selection;
    const auto mask_identity = selected.mask.get();
    const auto grid_before = grid;
    const auto path_before = path;
    std::uint64_t allocation{};
    modal_detail::data_charge(data, allocation);
    if (guide.records.size() > retas::capacity::count)
        throw std::length_error("Geometry Guide count overflow");
    modal_detail::charge(allocation, guide.records.size() * sizeof(GuideRecord), modal_detail::max_bytes,
                         "Geometry Guide storage overflow");
    const auto guide_before = guide;
    const auto before = modal_detail::frozen(data, stop);
    if (selected.mask) {
        const auto w = selected.mask->width(), h = selected.mask->height();
        if (w < 0 || h < 0 || std::uint64_t(w) * h > modal_detail::max_work)
            throw std::length_error("Geometry selection guard exceeds representable size samples");
        modal_detail::charge(allocation,
                             ((std::uint64_t(w) + 31) / 32) * h * 4 +
                                 ((std::uint64_t(w) + 255) / 256) * ((std::uint64_t(h) + 255) / 256),
                             modal_detail::max_bytes, "Geometry selection storage overflow");
        selected.mask = std::make_shared<const BinaryMask>(*selected.mask);
    }
    auto staged = *this;
    staged.data = before;
    std::optional<DocumentData> floating_before;
    std::shared_ptr<const std::vector<FloatingSource>> source_before;
    if (floating) {
        if (!initial_floating->layers)
            throw std::invalid_argument("Geometry floating payload has no storage");
        floating_before.emplace();
        floating_before->layers = *initial_floating->layers;
        modal_detail::data_charge(*floating_before, allocation);
        *floating_before = modal_detail::frozen(*floating_before, stop);
        if (initial_floating->sources) {
            if (initial_floating->sources->size() > retas::capacity::count)
                throw std::length_error("Geometry floating source count overflow");
            modal_detail::charge(allocation, initial_floating->sources->size() * sizeof(FloatingSource),
                                 modal_detail::max_bytes, "Geometry floating source map size overflow");
            for (const auto& source : *initial_floating->sources) {
                if (source.planes.size() > retas::capacity::count)
                    throw std::length_error("Geometry floating plane count overflow");
                modal_detail::charge(allocation, source.planes.size() * sizeof(std::size_t), modal_detail::max_bytes,
                                     "Geometry floating plane map size overflow");
            }
            source_before = std::make_shared<const std::vector<FloatingSource>>(*initial_floating->sources);
        }
        auto payload = std::make_shared<FloatingSelection>(*initial_floating);
        payload->sources = source_before;
        payload->layers = std::make_shared<const std::vector<Layer>>(floating_before->layers);
        staged.floating_selection_ = std::move(payload);
        staged.finalize_floating_selection();
        poll(stop);
    }
    if (change || request) {
        if (paper) {
            paper->frozen_options = *paper->options;
            paper_apply(staged.data, staged.vector_indication_active, path_before, *paper, allocation, stop);
            target = {0, 0, staged.data.base.width(), staged.data.base.height()};
        } else if (fit_camera)
            fit_resize(staged.data, staged.vector_indication_active, target, allocation, stop);
        else if (request)
            resolution(staged.data, *request, change, allocation, stop);
        else
            resize(staged.data, target, dimensions, allocation, stop);
        staged.region_selection = cleared_selection({}, {target.width, target.height});
        staged.region_selection.carrier_dpi = staged.data.base.dpi;
        ++staged.region_selection_generation_;
        staged.floating_selection_.reset();
        ++staged.floating_selection_generation_;
        staged.undo_.clear();
        staged.redo_.clear();
        staged.undo_next_ = true;
        ++staged.document_modify_count_;
        if (fit_camera || paper) {
            staged.publish_attached_temporary_layers({});
            staged.paint_history_manager_.reset();
        }
    }
    std::optional<DocumentData> floating_live;
    if (floating_before) {
        floating_live.emplace();
        floating_live->layers = *initial_floating->layers;
    }
    const auto guard = [&] {
        require_no_floating_transform();
        poll(stop);
        if (generation != state_generation_ || selection_generation != region_selection_generation_ ||
            grid_generation != grid_generation_ || guide_generation != guide_generation_ ||
            floating_generation != floating_selection_generation_ || floating_selection_ != initial_floating ||
            region_selection.mask.get() != mask_identity || path != path_before ||
            !runtime_same(grid, grid_before, guide, guide_before) || !modal_detail::data_same(data, before) ||
            !modal_detail::selection_same(region_selection, selected))
            throw std::logic_error("Document geometry source changed during preparation");
        if (floating_before && (!sources_same(initial_floating->sources, source_before) ||
                                !modal_detail::data_same(*floating_live, *floating_before)))
            throw std::logic_error("Document geometry floating source changed during preparation");
        if ((fit_camera || paper) &&
            (attached_temporary_layers_ != initial_attached || attached_temporary_generation_ != attached_generation))
            throw std::logic_error("Paper geometry temporary layers changed during preparation");
        if ((fit_camera || paper) &&
            (vector_indication_active != indication_before || application_vector_selection_flags != indication_flags))
            throw std::logic_error("Paper geometry indications changed during preparation");
        poll(stop);
    };
    guard();
    if (paper && paper->backup) {
        paper->outcome.backup_path = paper_setting_detail::publish_backup(*paper->backup, guard, stop);
        guard();
    }
    if (change || floating || request) {
        staged.state_generation_ = state_generation_ + 1;
        static_assert(std::is_nothrow_swappable_v<Document>);
        std::swap(*this, staged);
    }
    return {change, floating, target, bool(request) || fit_camera || bool(paper)};
}
DocumentGeometryOutcome Document::change_image_size(const ImageSizeRequest& request, bool confirmed,
                                                    std::stop_token stop) {
    require_no_floating_transform();
    poll(stop);
    const auto target = image_size_target(data.base, request);
    if (!confirmed)
        return {false, false, target};
    const bool change = target.width != data.base.width() || target.height != data.base.height();
    return apply_document_geometry(target, {request.width, request.height}, change, stop);
}
DocumentGeometryOutcome Document::change_image_resolution(const ImageResolutionRequest& request, bool confirmed,
                                                          std::stop_token stop) {
    require_no_floating_transform();
    poll(stop);
    const auto packet = request;  // Freeze the caller packet before any allocation/reentrant callback.
    if (packet.pixel_width <= 0 || packet.pixel_height <= 0 || packet.pixel_width > retas::capacity::extent ||
        packet.pixel_height > retas::capacity::extent ||
        static_cast<std::uint64_t>(packet.pixel_width) * packet.pixel_height > retas::capacity::pixels ||
        !std::isfinite(packet.dpi) || packet.dpi <= 0 || !std::isfinite(data.base.dpi) || data.base.dpi <= 0 ||
        !std::isfinite(packet.width.value) || !std::isfinite(packet.height.value) ||
        signaling_nan(packet.width.reference) || signaling_nan(packet.height.reference))
        throw std::invalid_argument("Invalid ImageResolution worker packet");
    const Rect target{0, 0, packet.pixel_width, packet.pixel_height};
    if (!confirmed)
        return {false, false, target};
    auto page = data.base;
    page.dpi = packet.resample ? packet.dpi : data.base.dpi;
    page.lengths[0] = {double(packet.pixel_width), 0, page.dpi};
    page.lengths[1] = {double(packet.pixel_height), 0, page.dpi};
    if (page.width() != packet.pixel_width || page.height() != packet.pixel_height)
        throw std::invalid_argument("ImageResolution canonical page exceeds numeric domain");
    const bool change = packet.pixel_width != data.base.width() || packet.pixel_height != data.base.height() ||
                        (packet.resample && packet.dpi != data.base.dpi);
    return apply_document_geometry(target, {packet.width, packet.height}, change, stop, &packet);
}
DocumentGeometryOutcome Document::change_batch_blank_size(const std::array<Length, 4>& margins, std::stop_token stop) {
    require_no_floating_transform();
    poll(stop);
    if (has_floating_selection())
        throw std::logic_error("Batch blank size requires settled artwork");
    const auto generation = state_generation_;
    const auto packet = margins;
    const int width = data.base.width(), height = data.base.height();
    std::array<int, 4> delta;
    for (std::size_t i = 0; i < 4; ++i)
        delta[i] = checked(std::int64_t(origin_pixels(packet[i], data.base.dpi)) -
                           origin_pixels(data.base.lengths[6 + i], data.base.dpi));
    const int new_width = checked(std::int64_t(width) + delta[0] + delta[2]),
              new_height = checked(std::int64_t(height) + delta[1] + delta[3]);
    auto candidate = *this;
    for (std::size_t i = 0; i < 4; ++i)
        candidate.data.base.lengths[6 + i] = packet[i];
    if (new_width == width && new_height == height) {
        // 43E260 has already copied margins before its equal-size early exit.
        // It neither shifts origin nor dirties/clears native history here.
        poll(stop);
        if (state_generation_ != generation)
            throw std::logic_error("Blank size source changed");
        for (std::size_t i = 0; i < 4; ++i)
            data.base.lengths[6 + i] = packet[i];
        ++state_generation_;
        return {false, false, {0, 0, width, height}, true};
    }
    // 43D660 returns false outside this worker domain;43E260 restores margins.
    if (new_width < 64 || new_height < 64 || new_width > 20000 || new_height > 20000)
        return {};
    const ImageSizeRequest request{
        {double(new_width), 0, data.base.dpi}, {double(new_height), 0, data.base.dpi}, 10, {delta[0], delta[1]}};
    auto result = candidate.change_image_size(request, true, stop);
    for (std::size_t axis = 0; axis < 2; ++axis)
        candidate.data.base.lengths[2 + axis] = {
            double(checked(std::int64_t(origin_pixels(candidate.data.base.lengths[2 + axis], candidate.data.base.dpi)) +
                           delta[axis])),
            0, candidate.data.base.dpi};
    poll(stop);
    if (state_generation_ != generation)
        throw std::logic_error("Blank size source changed");
    candidate.state_generation_ = generation + 1;
    static_assert(std::is_nothrow_swappable_v<Document>);
    std::swap(*this, candidate);
    return result;
}
DocumentGeometryOutcome Document::trim_document(const TrimPacket& packet, bool confirmed, std::stop_token stop) {
    require_no_floating_transform();
    poll(stop);
    const auto target = trim_document_target(data.base, packet);
    if (!target)
        return {};
    if (!confirmed || (target->width == data.base.width() && target->height == data.base.height()))
        return {false, false, *target};
    return apply_document_geometry(
        *target, {{{double(target->width), 0, data.base.dpi}, {double(target->height), 0, data.base.dpi}}}, true, stop);
}
DocumentGeometryOutcome Document::trim_document(bool confirmed, std::stop_token stop) {
    return trim_document(trim_packet(region_selection), confirmed, stop);
}
}  // namespace retas
