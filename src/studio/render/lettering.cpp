#include "lettering.hpp"
#include "text_layout.hpp"
#include "../../canvas/process.hpp"
#include <numbers>
#include <map>
#include "retas/legacy_text.hpp"
#include "retas/capacity.hpp"
#include <spiderui/text.hpp>
#include <algorithm>
#include <cmath>
namespace retas::studio::lettering {
namespace {
int dimension(double value) {
    if (!std::isfinite(value) || value < 1 || value > capacity::extent)
        throw std::invalid_argument("type.dimensions");
    return int(value);
}
Pixel color(unsigned word, unsigned alpha) {
    return Pixel::rgba8(word & 255, (word >> 8) & 255, (word >> 16) & 255, alpha);
}
void leader(Raster& result, double x, double y, double end_x, double end_y, Pixel ink) {
    // Clip to the text backing before stepping. Anchors may be outside the page.
    double dx = end_x - x, dy = end_y - y, first = 0, last = 1;
    auto intersect = [&](double v, double d, double limit) {
        if (d == 0)
            return v >= 0 && v < limit;
        double a = -v / d, b = (limit - 1 - v) / d;
        if (a > b)
            std::swap(a, b);
        first = std::max(first, a);
        last = std::min(last, b);
        return last >= first;
    };
    if (!intersect(x, dx, result.width) || !intersect(y, dy, result.height))
        return;
    int n = std::max(1, int(std::ceil(std::max(std::abs(dx), std::abs(dy)) * (last - first))));
    for (int i = 0; i <= n; ++i) {
        auto t = std::lerp(first, last, double(i) / n);
        result.set_pixel(std::clamp(int(std::round(x + t * dx)), 0, result.width - 1),
                         std::clamp(int(std::round(y + t * dy)), 0, result.height - 1), ink);
    }
}
}  // namespace
// Keep common combining marks, variation selectors, kana voicing marks and
// emoji joiners with the preceding base. The platform shapes the resulting
// string in one call, including any fallback glyphs.
std::string_view next_cluster(std::string_view& text) {
    std::size_t pos = 0;
    bool joined = false;
    while (pos < text.size()) {
        unsigned c = static_cast<unsigned char>(text[pos]);
        unsigned count = c < 128 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        if (count > text.size() - pos)
            throw std::invalid_argument("type.unreadable");
        if (count > 1)
            c &= 0x7f >> count;
        for (unsigned i = 1; i < count; ++i)
            c = (c << 6) | (text[pos + i] & 63);
        bool follow = (c >= 0x300 && c <= 0x36f) || (c >= 0x1ab0 && c <= 0x1aff) || (c >= 0x1dc0 && c <= 0x1dff) ||
                      (c >= 0x20d0 && c <= 0x20ff) || (c >= 0xfe00 && c <= 0xfe0f) || (c >= 0xfe20 && c <= 0xfe2f) ||
                      (c >= 0x1f3fb && c <= 0x1f3ff) || (c >= 0xe0100 && c <= 0xe01ef) || c == 0x3099 || c == 0x309a ||
                      c == 0x200d;
        if (pos && !follow && !joined)
            break;
        joined = c == 0x200d;
        pos += count;
    }
    auto result = text.substr(0, pos);
    text.remove_prefix(pos);
    return result;
}
namespace {
struct Glyph {
    int width{}, height{};
    double advance{};
    std::vector<float> opacity;
};
void render_arc(Raster& image, std::string_view text, double cx, double cy, int em, Pixel ink, std::string_view family,
                TextArc arc, double scale) {
    constexpr double deg = std::numbers::pi / 180.;
    const double radius = arc.radius * scale;
    const double length = arc.sweep * deg * radius;
    const int dir = arc.inward ? -1 : 1;
    if (!std::isfinite(radius) || !std::isfinite(cx) || !std::isfinite(cy) || radius <= 0 || em > 4096)
        throw std::invalid_argument("type.dimensions");
    // Work scales with the visible arc. Bound both the unique glyph storage
    // and the total mask area even for fonts with extreme widths.
    std::map<std::string_view, Glyph> cache;
    std::vector<const Glyph*> run;
    double used = 0;
    std::uint64_t budget = 32ull << 20;
    while (!text.empty() && used < length) {
        auto cluster = next_cluster(text);
        auto [it, fresh] = cache.try_emplace(cluster);
        Glyph& g = it->second;
        if (fresh) {
            if (cluster.size() > 256 || std::uint64_t(cluster.size()) * em * em > (128ull << 20))
                throw std::invalid_argument("type.dimensions");
            auto source = spiderui::rasterize_text(cluster, float(em), family);
            auto cells = (std::uint64_t(source->width) + 2) * (source->height + 2ull);
            if (cells > budget)
                throw std::invalid_argument("type.dimensions");
            budget -= cells;
            g.width = int(source->width) + 2;
            g.height = int(source->height) + 2;
            g.advance = std::max(1, g.width - 4);
            // Empty guard pixels give transparent edges to the clamp sampler.
            g.opacity.resize(cells);
            for (int y = 1; y < g.height - 1; ++y)
                for (int x = 1; x < g.width - 1; ++x)
                    g.opacity[y * g.width + x] = source->rgba[((y - 1) * source->width + x - 1) * 4 + 3] / 255.f;
        }
        if (used + g.advance > length)
            break;
        used += g.advance;
        run.push_back(&g);
    }
    if (run.empty())
        return;
    const double gap =
        arc.justify && run.size() > 1 ? (length - used) / (arc.sweep == 360 ? run.size() : run.size() - 1) : 0.;
    std::vector<float> xy, alpha;
    double pen = 0;
    std::size_t work = 128ull << 20;
    for (auto* g : run) {
        const double theta = arc.start * deg + dir * (pen + .5 * g->advance) / radius;
        pen += g->advance + gap;
        double c = std::cos(theta), s = std::sin(theta);
        double distance = radius + dir * (g->height - 4) * .5;
        const double x = cx + s * distance, y = cy - c * distance;
        c *= dir;
        s *= dir;
        const double rx = (std::abs(c) * g->width + std::abs(s) * g->height) * .5;
        const double ry = (std::abs(s) * g->width + std::abs(c) * g->height) * .5;
        const auto cut = [](double n, int limit) { return int(std::clamp(n, 0., double(limit))); };
        int l = cut(std::floor(x - rx), image.width), r = cut(std::ceil(x + rx), image.width);
        int t = cut(std::floor(y - ry), image.height), b = cut(std::ceil(y + ry), image.height);
        if (l >= r || t >= b)
            continue;
        const int width = r - l;
        const auto cells = std::size_t(width) * (b - t);
        if (cells > work)
            throw std::invalid_argument("type.dimensions");
        work -= cells;
        const std::array<double, 6> map{c, s, .5 * g->width - c * x - s * y, -s, c, .5 * g->height + s * x - c * y};
        for (int first = t; first < b; first += 64) {
            const int rows = std::min(b - first, 64), n = rows * width;
            xy.resize(2 * n);
            alpha.resize(n);
            canvas::affine_map(map, l, first, width, rows, xy);
            canvas::sample_alpha(g->opacity, g->width, g->height, xy, alpha, width, rows);
            for (int k = 0; k < n; ++k)
                if (alpha[k] > 0) {
                    auto v = ink;
                    const int dx = l + k % width, dy = first + k / width;
                    const auto previous = image.pixel(dx, dy).a;
                    v.a = std::uint16_t(previous + std::lround((65535 - previous) * std::clamp(alpha[k], 0.f, 1.f)));
                    image.set_pixel(dx, dy, v);
                }
        }
    }
}
}  // namespace
std::string decode(const Bytes& data, NativePreferenceEncoding enc) {
    try {
        return decode_native_preference_text(data, enc);
    } catch (const std::exception&) {
        if (enc.code_page != 65001)
            throw;
        return decode_cp936(data);
    }
}
Raster render(const TextParameters& params, const CommonElement& source, const BaseInfo& page,
              NativePreferenceEncoding enc, std::optional<TextArc> arc) {
    const auto scale = page.dpi / source.resolution;
    if (!std::isfinite(scale) || scale <= 0 || params.font_size <= 0)
        throw std::invalid_argument("type.dimensions");
    Raster image(dimension(source.width > 0 ? source.width * scale : page.width()),
                 dimension(source.height > 0 ? source.height * scale : page.height()), 32, page.dpi);
    const auto em = dimension(std::max(1., std::round(params.font_size * page.dpi / 72.)));
    auto name = decode(params.font_name, enc);
    auto text = decode(params.text, enc);
    auto remaining = std::string_view(text);
    const double x = std::round(params.text_anchor[0] * scale), start = std::round(params.text_anchor[1] * scale);
    if (params.line_enabled)
        leader(image, x, start, params.line_anchor[0] * scale, params.line_anchor[1] * scale,
               color(params.line_color, 255));
    if (arc) {
        if (!arc->valid())
            throw std::invalid_argument("pattern.arcInvalid");
        render_arc(image, remaining.substr(0, remaining.find_first_of("\r\n")), x, start, em,
                   color(params.text_color, 255), name, *arc, scale);
        return image;
    }
    const auto layout = layout_of(params);
    if (layout != Layout{}) {
        render_layout(image, params, layout, text, name, x, start, scale);
        return image;
    }
    if (x >= image.width || start >= image.height)
        return image;
    double y = start;
    while (!remaining.empty() && y < image.height) {
        auto end = remaining.find_first_of("\r\n");
        auto run = remaining.substr(0, end);
        if (!run.empty()) {
            auto mask = spiderui::rasterize_text(run, float(em), name);
            for (unsigned row = 0; row < mask->height; ++row) {
                const double top = y + row;
                if (top < 0 || top >= image.height)
                    continue;
                for (unsigned col = 0; col < mask->width; ++col) {
                    const double left = x + col;
                    if (left < 0 || left >= image.width)
                        continue;
                    auto alpha = mask->rgba[(std::size_t(row) * mask->width + col) * 4 + 3];
                    if (alpha)
                        image.set_pixel(int(left), int(top), color(params.text_color, alpha));
                }
            }
            y += mask->height;
        } else
            y += em;
        if (end == remaining.npos)
            break;
        auto bytes = (remaining.substr(end, 2) == "\r\n" ? 2 : 1);
        remaining.remove_prefix(end + bytes);
    }
    return image;
}
void prepare(DocumentData& data, NativePreferenceEncoding enc) {
    for (auto& layer : data.layers) {
        if (layer.opaque || (layer.family != normal && layer.family != indication))
            continue;
        for (auto& p : layer.planes) {
            if (p.opaque || p.family != plane)
                continue;
            if (auto text = text_raster_cache(layer, p, data.base.dpi))
                continue;
            try {
                auto raster = render(decode_text_parameters(p.specific), p.common, data.base, enc, p.arc);
                auto prepared = std::make_shared<TextRasterCache>(TextRasterCache{
                    p.specific, p.common.width, p.common.height, p.common.resolution, std::move(raster)});
                prepared->arc = p.arc;
                p.runtime_text_cache = std::move(prepared);
            } catch (const std::bad_alloc&) {
                throw;
            } catch (const std::exception&) {
                p.runtime_text_cache.reset();
            }
        }
    }
}
std::optional<DocumentData> worker_copy(const DocumentData& input) {
    auto text = [](const Layer& layer) {
        return !layer.opaque && (layer.family == normal || layer.family == indication);
    };
    if (std::ranges::none_of(input.layers,
                             [&](const auto& layer) { return text(layer) || layer.family == 0x40020000; }))
        return {};
    auto result = input;
    prepare(result, {65001});
    for (auto& layer : result.layers) {
        // Perspective lines belong to the canvas overlay, never the film.
        if (layer.family == 0x40020000) {
            layer.common.flags[1] = 0;
            continue;
        }
        if (!text(layer))
            continue;
        auto annotation = layer.family == indication;
        for (auto& p : layer.planes) {
            auto raster = text_raster_cache(layer, p, input.base.dpi);
            if (!raster)
                throw std::invalid_argument("type.unreadable");
            p.raster = *raster;
            p.common.width = raster->width;
            p.common.height = raster->height;
            p.common.depth = 32;
            p.common.resolution = raster->resolution;
            p.common.flags[4] = 0;
            p.specific.clear();
            p.family = 0x10000001;
            p.pixels_changed = true;
            p.arc.reset();
            p.runtime_text_cache.reset();
        }
        layer.family = annotation ? 0x18004000u : 0x10000100u;
        layer.common.resolution = input.base.dpi;
        layer.specific.clear();
    }
    return result;
}
void publish(Document& doc, NativePreferenceEncoding encoding, TextParameters t, std::optional<TextArc> arc,
             Publish mode, bool append, const std::string& label) {
    auto& data = doc.data;
    auto& owner = data.layers.at(data.current_layer);
    auto name = t.text.size() <= 255 ? t.text : Bytes{};
    if (mode == Publish::Edit) {
        auto& plane = *data.active_plane();
        if (plane.family != lettering::plane || plane.common.flags[0] || owner.common.flags[0])
            throw std::invalid_argument("paper.no_layer");
        auto raster = lettering::render(t, plane.common, data.base, encoding, arc);
        doc.set_text_layout(data.current_layer, owner.current_plane, encode_text_parameters(t), std::move(name),
                            std::move(raster), arc, label);
    } else {
        Layer text;
        text.family = mode == Publish::Indication ? lettering::indication : lettering::normal;
        auto& c = text.common;
        c.width = data.base.width();
        c.height = data.base.height();
        c.depth = 32;
        c.resolution = data.base.dpi;
        c.name = name;
        c.flags[2] = 1;
        Plane p;
        p.family = lettering::plane;
        p.common = c;
        p.common.runtime_identity = next_element_identity();
        p.specific = encode_text_parameters(t);
        p.arc = arc;
        if (mode == Publish::Bake) {
            auto* target = data.active_plane();
            if (!target || !target->raster || !target->raster->can_edit() || target->ink || target->common.flags[0] ||
                owner.common.flags[0] || !target->common.flags[1] || !owner.common.flags[1] ||
                target->raster->resolution != data.base.dpi)
                throw std::invalid_argument("selection.require_raster");
            auto before = data;
            auto& dst = *target->raster;
            auto lowered = t;
            lowered.text_anchor[0] -= owner.common.x;
            lowered.text_anchor[1] -= owner.common.y;
            auto local = lettering::render(lowered, target->common, data.base, encoding, arc);
            try {
                bake_text_raster(dst, local, target->common.opacity_mode == 4);
                target->pixels_changed = true;
                doc.commit(std::move(before), label, HistorySelection::PreserveCurrent);
            } catch (...) {
                data = std::move(before);
                throw;
            }
        } else {
            const bool together = append && owner.family == text.family && owner.common.flags[1] &&
                                  !owner.common.flags[0] && !owner.opaque;
            if (together) {
                c.width = owner.common.width;
                c.height = owner.common.height;
                c.resolution = owner.common.resolution;
                t.text_anchor[0] -= owner.common.x;
                t.text_anchor[1] -= owner.common.y;
                p.common.width = c.width;
                p.common.height = c.height;
                p.common.resolution = c.resolution;
                p.specific = encode_text_parameters(t);
            }
            auto raster = lettering::render(t, c, data.base, encoding, arc);
            auto cache = std::make_shared<TextRasterCache>(
                TextRasterCache{p.specific, c.width, c.height, c.resolution, std::move(raster)});
            cache->arc = arc;
            p.runtime_text_cache = std::move(cache);
            if (together)
                doc.insert_plane(data.current_layer, owner.planes.size(), std::move(p), label);
            else {
                text.planes.push_back(std::move(p));
                auto at = std::size_t(data.current_layer) + (owner.family == 0x40001000 ? 0 : 1);
                doc.insert_layer(at, std::move(text), label);
            }
        }
    }
}
}  // namespace retas::studio::lettering
