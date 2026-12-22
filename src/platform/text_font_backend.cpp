#include "retas/capacity.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/document.hpp"
#include "retas/legacy_text.hpp"
#include "retas/numeric.hpp"
#include "retas/text_tool.hpp"
#include "../canvas/raster/resolution_raster_internal.hpp"
#include "text_font_backend_internal.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#ifdef RETAS_HAS_PLATFORM_TEXT
#include <spiderui/text.hpp>
#endif
namespace retas {
#ifdef RETAS_HAS_PLATFORM_TEXT
namespace {
using resolution_detail::Budget;
int coordinate(double value) {
    if (!std::isfinite(value) || std::abs(value) > 1000000)
        throw std::length_error("Text coordinate exceeds the bounded font profile");
    return int(value);  // native __ftol2 truncates the DPI-mapped anchor
}
Bytes runtime_string(const Bytes& wire, Budget& budget) {
    // RCArchive::ReadString tests i+2 and moves strlen(i+1), excluding NUL.
    // Keep the complete retained wire until after this mutation: a CR may
    // expose bytes behind its original first NUL. Tail storage is zero-filled.
    Bytes result(wire.begin(), wire.end());
    result.resize(wire.size() + std::size_t(std::ranges::count(wire, '\r')) + 1, 0);
    std::size_t i{};
    for (; i < result.size() && result[i]; ++i) {
        budget.visit(1);
        if (result[i] != '\r')
            continue;
        if (i + 2 >= result.size())
            throw std::invalid_argument("Native Text string expansion exceeds retained backing");
        if (result[i + 2]) {
            const auto end = std::find(result.begin() + i + 1, result.end(), 0);
            const auto n = std::size_t(end - (result.begin() + i + 1));
            if (n > result.size() - i - 2)
                throw std::invalid_argument("Native Text string move exceeds retained backing");
            budget.visit(n * 2);
            std::memmove(result.data() + i + 2, result.data() + i + 1, n);
        }
        result[i + 1] = '\n';
    }
    if (i == result.size())
        throw std::invalid_argument("Native Text string expansion is unterminated");
    result.resize(i);
    return result;
}
struct Candidate {
    Layer* owner;
    Plane* plane;
    TextParameters parameters;
};
struct Rendered {
    Raster image;
    std::array<int, 2> origin;
    std::array<int, 4> coordinates{};
    std::shared_ptr<const text_font_detail::ExportMasks> masks;
};
int font_pixels(const TextParameters& p, double dpi) {
    using numeric_detail::binary64;
    // 640410 truncates DPI before 7437C0 calls RCLength(size,5).
    const auto pixels = legacy_rt_double_to_int(binary64(binary64(double(int(dpi)) * p.font_size) * (1.0 / 72.0)));
    if (p.font_size < 1 || p.font_size > 4096 || !pixels || *pixels < 1 || *pixels > 8192)
        throw std::length_error("Text point/pixel size exceeds the bounded font profile");
    return *pixels;
}
struct FontLayout {
    std::vector<spiderui::Picture> lines;
    int width{}, height{}, line_height{};
};
FontLayout font_layout(const TextParameters& p, int pixels, std::span<const std::uint8_t> expanded, Budget& budget) {
    const auto work = std::max<std::uint64_t>(1, expanded.size()) * std::uint64_t(pixels) * pixels;
    budget.visit(work);
    budget.allocate(work * 4);
    auto family = decode_cp936(runtime_string(p.font_name, budget));
    FontLayout result;
    std::size_t begin = 0;
    for (std::size_t i = 0; i <= expanded.size(); ++i) {
        if (i != expanded.size() && expanded[i] != '\n')
            continue;
        budget.poll();
        auto end = i;
        if (end > begin && expanded[end - 1] == '\r')
            --end;
        auto line = decode_cp936(expanded.subspan(begin, end - begin));
        auto glyphs = spiderui::rasterize_text(line.empty() ? " " : line, float(pixels), family);
        if (!glyphs || glyphs->height > capacity::extent || glyphs->width > capacity::extent)
            throw std::length_error("Text line exceeds the bounded font profile");
        result.line_height = std::max(result.line_height, int(glyphs->height));
        if (!line.empty())
            result.width = std::max(result.width, int(glyphs->width));
        result.lines.push_back(line.empty() ? nullptr : std::move(glyphs));
        begin = i + 1;
    }
    result.height = coordinate(double(result.line_height) * result.lines.size());
    return result;
}
struct Bounds {
    int x, y, w, h;
    Bounds including(int a, int b, int c, int d) const {
        if (a == c || b == d)
            return *this;
        int left = std::min({x, a, c}), top = std::min({y, b, d});
        return {left, top, std::max({x + w, a, c}) - left, std::max({y + h, b, d}) - top};
    }
};
text_font_detail::Mask mask(Bounds b, double dpi, Budget& budget, std::uint64_t& admitted) {
    if (b.w < 1 || b.h < 1 || b.w > capacity::extent || b.h > capacity::extent)
        throw std::length_error("Text mask dimensions exceed the bounded font profile");
    const auto slots = ((std::uint64_t(b.w) + 255) / 256) * ((std::uint64_t(b.h) + 255) / 256) * 65536;
    if (slots > capacity::pixels - admitted)
        throw std::length_error("Text masks size overflow");
    admitted += slots;
    budget.allocate(slots / 8 + slots / 65536 * 128);
    budget.visit(std::uint64_t(b.w) * b.h);
    return {Raster(b.w, b.h, 1, dpi), {b.x, b.y}};
}
void set_bit(text_font_detail::Mask& bitmap, int x, int y) {
    x -= bitmap.origin[0];
    y -= bitmap.origin[1];
    auto& r = bitmap.raster;
    if (x < 0 || y < 0 || x >= r.width || y >= r.height)
        return;
    auto& tile = r.tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<Bytes>(8192, 0);
    (*tile)[std::size_t(y % 256) * 32 + x % 256 / 8] |= std::uint8_t(0x80u >> (x % 8));
}
void glyphs(const FontLayout& layout, int left, int top, Budget& budget, text_font_detail::Mask& target) {
    for (const auto& line : layout.lines) {
        if (line)
            for (unsigned y = 0; y < line->height; ++y) {
                budget.poll();
                const auto* row = line->rgba.data() + std::size_t(y) * line->width * 4;
                for (unsigned x = 0; x < line->width; ++x)
                    if (row[4 * x + 3] >= 128)
                        set_bit(target, left + int(x), top + int(y));
            }
        top += layout.line_height;
    }
}
void line_mask(int x0, int y0, int x1, int y1, int width, Budget& budget, text_font_detail::Mask& target) {
    // Rasterize a square-ended leader with binary coverage. Bound the loop
    // by the admitted destination even when the anchor is far outside it.
    const double dx = x1 - x0, dy = y1 - y0, length = std::hypot(dx, dy);
    const double r = width * .5;
    const auto left = std::max(target.origin[0], std::min(x0, x1) - width);
    const auto right = std::min(target.origin[0] + target.raster.width, std::max(x0, x1) + width + 1);
    const auto top = std::max(target.origin[1], std::min(y0, y1) - width);
    const auto bottom = std::min(target.origin[1] + target.raster.height, std::max(y0, y1) + width + 1);
    const auto half = width % 2 ? 0. : .5;
    for (int y = top; y < bottom; ++y) {
        budget.poll();
        for (int x = left; x < right; ++x) {
            const double a = x - x0 + half, b = y - y0 + half;
            const double along = a * dx + b * dy;
            if (length == 0
                    ? std::max(std::abs(a), std::abs(b)) < r
                    : along >= -r * length && along <= (length + r) * length && std::abs(a * dy - b * dx) <= r * length)
                set_bit(target, x, y);
        }
    }
}
void paint_mask(const text_font_detail::Mask& layer, std::uint32_t word, Raster& result, Budget& budget) {
    const auto color = Pixel::rgba8(word & 255, (word >> 8) & 255, (word >> 16) & 255);
    const auto& bits = layer.raster;
    for (const auto& [key, bytes] : bits.tiles) {
        budget.poll();
        const int ox = key.x * 256, oy = key.y * 256;
        for (int y = 0; y < std::min(256, bits.height - oy); ++y)
            for (int x = 0; x < std::min(256, bits.width - ox); ++x)
                if ((*bytes)[std::size_t(y) * 32 + x / 8] & (0x80u >> (x % 8)))
                    result.set_pixel(ox + x, oy + y, color);
    }
}
Rendered render(const Candidate& item, double dpi, Budget& budget, std::uint64_t& admitted_pixels) {
    const auto& p = item.parameters;
    const int pixels = font_pixels(p, dpi);
    const auto expanded = runtime_string(p.text, budget);
    if (expanded.empty())
        return {Raster(1, 1, 32, dpi),
                {},
                {},
                std::make_shared<const text_font_detail::ExportMasks>(text_font_detail::ExportMasks{
                    {Raster(1, 1, 1, dpi), {}},
                    {},
                    p.text_color,
                    p.line_color})};  // native empty-text guard also suppresses the leader
    const auto layout = font_layout(p, pixels, expanded, budget);
    const int width = std::max(1, layout.width), height = std::max(1, layout.height);
    const int tx = coordinate(p.text_anchor[0]), ty = coordinate(p.text_anchor[1]);
    const int px = coordinate(p.line_anchor[0]), py = coordinate(p.line_anchor[1]);
    const int left = p.line_enabled && tx < px ? coordinate(double(tx) - width) : tx;
    const int right = coordinate(double(left) + width), bottom = coordinate(double(ty) + height), join_y = bottom - 1;
    const Bounds text_rect{left, ty, width, height};
    const auto bounds = p.line_enabled ? text_rect.including(tx, join_y, px, py) : text_rect;
    const std::array<int, 4> coordinates{std::min({tx, px, left, bounds.x}), std::min({ty, py, bounds.y}),
                                         std::max({tx, px, right, bounds.x + bounds.w}),
                                         std::max({ty, py, bottom, bounds.y + bounds.h})};
    const auto& owner = item.owner->common;
    if (std::int64_t(owner.x) + coordinates[0] < INT32_MIN || std::int64_t(owner.y) + coordinates[1] < INT32_MIN ||
        std::int64_t(owner.x) + coordinates[2] > INT32_MAX || std::int64_t(owner.y) + coordinates[3] > INT32_MAX)
        throw std::length_error("Text owner plus local coordinates exceed signed32");
    const auto w = bounds.w, h = bounds.h;
    auto glyph = mask(bounds, dpi, budget, admitted_pixels);
    const auto backing = ((std::uint64_t(w) + 255) / 256) * ((std::uint64_t(h) + 255) / 256) * 65536;
    if (backing > capacity::pixels - admitted_pixels)
        throw std::length_error("Text caches size overflow");
    admitted_pixels += backing;
    budget.allocate(backing * 4 + backing / 65536 * 128 + sizeof(text_font_detail::ExportMasks));
    budget.visit(std::uint64_t(w) * h);
    Raster image(w, h, 32, dpi);
    text_font_detail::ExportMasks masks{std::move(glyph), {}, p.text_color, p.line_color};
    if (p.line_enabled) {
        masks.leader = mask(bounds, dpi, budget, admitted_pixels);
        line_mask(px, py, tx, join_y, 1, budget, *masks.leader);
        line_mask(left, join_y, right, join_y, 1, budget, *masks.leader);
        paint_mask(*masks.leader, p.line_color, image, budget);
    }
    glyphs(layout, left, ty, budget, masks.glyph);
    paint_mask(masks.glyph, p.text_color, image, budget);
    return {std::move(image),
            {bounds.x, bounds.y},
            coordinates,
            std::make_shared<const text_font_detail::ExportMasks>(std::move(masks))};
}
}  // namespace
struct TextFontBackend::Impl {};
bool text_font_backend_available() noexcept {
    return true;
}
TextFontBackend::TextFontBackend() : impl_(std::make_unique<Impl>()) {
}
TextFontBackend::~TextFontBackend() = default;
std::size_t TextFontBackend::prepare(DocumentData& data, std::stop_token stop) const {
    return prepare_impl(data, stop, false);
}
std::size_t TextFontBackend::prepare_image(DocumentData& data, std::stop_token stop) const {
    return prepare_impl(data, stop, true);
}
std::size_t TextFontBackend::prepare_impl(DocumentData& data, std::stop_token stop, bool image) const {
    Budget budget{0, 0, stop};
    budget.poll();
    const double dpi = data.base.dpi;
    if (!std::isfinite(dpi) || dpi < 1 || dpi > 9600)
        throw std::invalid_argument("Invalid Text document DPI");
    std::uint64_t pixels{};
    std::vector<Candidate> candidates;
    for (auto& owner : data.layers)
        for (auto& plane : owner.planes) {
            budget.visit(1);
            if (owner.opaque || plane.opaque || plane.family != 0x40000004)
                continue;
            if (candidates.size() == retas::capacity::count)
                throw std::length_error("Too many Text planes");
            if ((owner.family != 0x40000800 && owner.family != 0x48040800) || !std::isfinite(owner.common.resolution) ||
                owner.common.resolution <= 0 || !std::isfinite(plane.common.resolution) ||
                plane.common.resolution <= 0 || (!image && plane.common.resolution != dpi) ||
                owner.common.opacity < 0 || owner.common.opacity > 100 || plane.raster)
                throw std::invalid_argument("Unsupported ordinary Text font source or consumer DPI");
            budget.allocate(sizeof(Candidate) + sizeof(TextRasterCache) +
                            sizeof(std::shared_ptr<const TextRasterCache>));
            // Decoder ownership, cache fingerprint, CP936 expansion, Unicode and
            // line containers are charged before any payload/string allocation.
            if (plane.specific.size() > retas::capacity::bytes)
                throw std::length_error("Text payload size overflow");
            budget.allocate(plane.specific.size() * 64ull + 4096);
            budget.visit(plane.specific.size());
            candidates.push_back({&owner, &plane, decode_text_parameters(plane.specific)});
        }
    std::vector<std::shared_ptr<const TextRasterCache>> prepared;
    prepared.reserve(candidates.size());
    for (const auto& item : candidates) {
        const bool mixed = image && item.plane->common.resolution != dpi;
        Rendered rendered;
        if (mixed) {
            (void)font_pixels(item.parameters, dpi);
            budget.allocate(sizeof(text_font_detail::ExportMasks));
            auto masks = runtime_string(item.parameters.text, budget).empty()
                             ? text_font_detail::ExportMasks{{Raster(1, 1, 1, dpi), {}},
                                                             {},
                                                             item.parameters.text_color,
                                                             item.parameters.line_color}
                             : text_font_detail::export_masks(*this, *item.owner, *item.plane, dpi, budget, pixels);
            rendered = {
                Raster(1, 1, 32, dpi), {}, {}, std::make_shared<const text_font_detail::ExportMasks>(std::move(masks))};
        } else
            rendered = render(item, dpi, budget, pixels);
        prepared.push_back(
            std::make_shared<const TextRasterCache>(TextRasterCache{item.plane->specific,
                                                                    item.plane->common.width,
                                                                    item.plane->common.height,
                                                                    item.plane->common.resolution,
                                                                    std::move(rendered.image),
                                                                    rendered.origin,
                                                                    true,
                                                                    rendered.coordinates,
                                                                    std::move(rendered.masks),
                                                                    mixed,
                                                                    {item.owner->common.x, item.owner->common.y},
                                                                    {}}));
    }
    budget.poll();
    for (std::size_t i = 0; i < candidates.size(); ++i)
        candidates[i].plane->runtime_text_cache = std::move(prepared[i]);
    return candidates.size();
}
text_font_detail::ExportMasks text_font_detail::export_masks(const TextFontBackend& backend, const Layer& owner,
                                                             const Plane& plane, double dpi, Budget& budget,
                                                             std::uint64_t& padded_pixels) {
    (void)backend;
    budget.poll();
    if (plane.opaque || plane.family != 0x40000004 || plane.raster || !std::isfinite(dpi) || dpi < 1 || dpi > 9600 ||
        !std::isfinite(plane.common.resolution) || plane.common.resolution <= 0)
        throw std::invalid_argument("Unsupported Text export mask source");
    if (plane.specific.size() > retas::capacity::bytes)
        throw std::length_error("Text payload size overflow");
    budget.allocate(plane.specific.size() * 64ull + 4096 + sizeof(ExportMasks));
    budget.visit(plane.specific.size());
    const auto p = decode_text_parameters(plane.specific);
    const auto text = runtime_string(p.text, budget);
    const auto layout = font_layout(p, font_pixels(p, dpi), text, budget);
    const int width = std::max(1, layout.width), height = std::max(1, layout.height);
    using numeric_detail::binary64;
    const double ratio = binary64(dpi / plane.common.resolution);
    const auto projected = [&](const std::array<int, 2>& point) {
        std::array<int, 2> result{};
        for (int i = 0; i < 2; ++i) {
            const auto sum = std::int64_t(i ? owner.common.y : owner.common.x) + point[std::size_t(i)];
            if (sum < INT32_MIN || sum > INT32_MAX)
                throw std::length_error("Text owner plus anchor exceeds signed32");
            result[std::size_t(i)] = coordinate(binary64(double(sum) * ratio));
        }
        return result;
    };
    const auto anchor = projected(p.text_anchor);
    const auto endpoint = p.line_enabled ? projected(p.line_anchor) : anchor;
    const int left = p.line_enabled && anchor[0] < endpoint[0] ? coordinate(double(anchor[0]) - width) : anchor[0];
    const int right = coordinate(double(left) + width), bottom = coordinate(double(anchor[1]) + height),
              join_y = bottom - 1;
    const Bounds bounds{left, anchor[1], width, height};
    ExportMasks result;
    result.text_color = p.text_color;
    result.line_color = p.line_color;
    result.glyph = mask(bounds, dpi, budget, padded_pixels);
    glyphs(layout, left, anchor[1], budget, result.glyph);
    if (p.line_enabled) {
        if (!std::isfinite(ratio) || ratio > 8192)
            throw std::length_error("Text leader width exceeds the bounded font profile");
        const auto stroke = std::max(1, int(ratio));
        result.leader = mask(bounds.including(anchor[0], join_y, endpoint[0], endpoint[1]), dpi, budget, padded_pixels);
        line_mask(endpoint[0], endpoint[1], anchor[0], join_y, stroke, budget, *result.leader);
        line_mask(left, join_y, right, join_y, stroke, budget, *result.leader);
    }
    return result;
}
#else
struct TextFontBackend::Impl {};
bool text_font_backend_available() noexcept {
    return false;
}
TextFontBackend::TextFontBackend() {
    throw std::runtime_error("System text rasterizer is unavailable in this build");
}
TextFontBackend::~TextFontBackend() = default;
std::size_t TextFontBackend::prepare(DocumentData&, std::stop_token) const {
    throw std::runtime_error("System text rasterizer is unavailable in this build");
}
std::size_t TextFontBackend::prepare_image(DocumentData&, std::stop_token) const {
    throw std::runtime_error("System text rasterizer is unavailable in this build");
}
text_font_detail::ExportMasks text_font_detail::export_masks(const TextFontBackend&, const Layer&, const Plane&, double,
                                                             resolution_detail::Budget&, std::uint64_t&) {
    throw std::runtime_error("System text rasterizer is unavailable in this build");
}
#endif
}  // namespace retas
