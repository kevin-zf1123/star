#include "color_row.hpp"
#include "tip_cache.hpp"
#include "ribbon.hpp"
#include "plot.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace retas::brush::plot {
namespace {
constexpr auto side = Raster::tile_side;
using Cell = std::uint16_t;
// Faster brush modes evaluate coverage on a grid anchored to the document.
// Interpolate the mask before applying paper, reference boundaries or the
// selection. Those constraints must still apply to individual pixels.
int coverage_step(const Style& style, double zoom, double radius) {
    if (!style.quality || !style.aa || !(zoom > 0 && zoom < 1) || (style.mix && style.water_mode != 2))
        return 1;
    int limit = style.quality == 1 ? 2 : 4;
    if (style.quality == 3)
        limit = radius >= 128 ? 4 : radius >= 40 ? 2 : 1;
    int step = 1;
    while (step < limit && zoom * step <= .5 && radius >= step * 6)
        step *= 2;
    return step;
}
struct CoverageGrid {
    struct Line {
        std::array<Cell, side / 2 + 3> weights;
        int x{}, y{};
        std::size_t length{};
    };
    std::array<Line, 2> lines;
    int step;
    explicit CoverageGrid(int s) : step(s) {}
    void sample(int left, int y, std::span<Cell> row, auto draw) {
        auto origin = [&](int x) { return (x + .5) / step - .5; };
        const double u = origin(left), v = origin(y);
        const int x0 = int(std::floor(u)), y0 = int(std::floor(v));
        const auto n = std::size_t(std::floor(origin(left + int(row.size()) - 1)) - x0) + 2;
        auto get = [&](int line) {
            auto& data = lines[unsigned(line) & 1];
            auto samples = std::span(data.weights).first(n);
            if (data.x != x0 || data.y != line || data.length != n) {
                draw(x0, line, samples);
                data.x = x0;
                data.y = line;
                data.length = n;
            }
            return samples;
        };
        const auto top = get(y0), bottom = get(y0 + 1);
        auto x = u - x0;
        for (auto& weight : row) {
            auto index = std::size_t(x);
            auto fy = v - y0, fx = x - index;
            auto a = std::lerp(double(top[index]), double(top[index + 1]), fx);
            auto b = std::lerp(double(bottom[index]), double(bottom[index + 1]), fx);
            weight = Cell(std::lround(std::lerp(a, b, fy)));
            x += 1. / step;
        }
    }
};

#if defined(__ARM_NEON)
uint16x8_t mult(uint16x8_t a, uint16x8_t b) {
    return vcombine_u16(vshrn_n_u32(vmull_u16(vget_low_u16(a), vget_low_u16(b)), 15),
                        vshrn_n_u32(vmull_u16(vget_high_u16(a), vget_high_u16(b)), 15));
}
#elif defined(__SSE2__) || defined(_M_X64)
__m128i mult(__m128i a, __m128i b) {
    return _mm_or_si128(_mm_slli_epi16(_mm_mulhi_epu16(a, b), 1), _mm_srli_epi16(_mm_mullo_epi16(a, b), 15));
}
#endif
// The source tile is absent and ink is opaque. Preserve the previous dab
// in lanes where coverage didn't change, including transparent hidden RGB.
void empty_rgba(ColorRow8 p, std::span<const Cell> weights, Pixel color, bool replace) {
    const auto b = std::uint8_t(color.b / 257), g = std::uint8_t(color.g / 257), r = std::uint8_t(color.r / 257);
    std::size_t i = 0;
#if defined(__ARM_NEON)
    const auto valueB = vdup_n_u8(b), valueG = vdup_n_u8(g), valueR = vdup_n_u8(r);
    for (; i + 8 <= weights.size(); i += 8) {
        const auto q = vld1q_u16(weights.data() + i);
        const auto enabled = vmovn_u16(vcgtq_u16(q, vdupq_n_u16(0)));
        const auto alpha = replace ? vmovn_u16(vcombine_u16(vrshrn_n_u32(vmull_n_u16(vget_low_u16(q), 255), 15),
                                                            vrshrn_n_u32(vmull_n_u16(vget_high_u16(q), 255), 15)))
                                   : vshrn_n_u16(vqsubq_u16(q, vdupq_n_u16(1)), 7);
        auto write = [&](std::uint8_t* out, uint8x8_t value) {
            vst1_u8(out + i, vbsl_u8(enabled, value, vld1_u8(out + i)));
        };
        write(p.r, valueR);
        write(p.g, valueG);
        write(p.b, valueB);
        write(p.a, alpha);
    }
#elif defined(__SSE2__) || defined(_M_X64)
    const auto zero = _mm_setzero_si128();
    for (; i + 8 <= weights.size(); i += 8) {
        const auto q = _mm_loadu_si128(reinterpret_cast<const __m128i*>(weights.data() + i));
        const auto keep = _mm_cmpeq_epi16(q, zero);
        const auto alpha = [&] {
            if (!replace)
                return _mm_srli_epi16(_mm_subs_epu16(q, _mm_set1_epi16(1)), 7);
            const auto mult255 = [](__m128i v) {
                return _mm_srli_epi32(_mm_add_epi32(_mm_sub_epi32(_mm_slli_epi32(v, 8), v), _mm_set1_epi32(16384)), 15);
            };
            return _mm_packs_epi32(mult255(_mm_unpacklo_epi16(q, zero)), mult255(_mm_unpackhi_epi16(q, zero)));
        }();
        const auto preserve = _mm_packs_epi16(keep, keep);
        auto write = [&](std::uint8_t* out, __m128i value) {
            auto* address = reinterpret_cast<__m128i*>(out + i);
            auto before = _mm_loadl_epi64(address);
            _mm_storel_epi64(address, _mm_or_si128(_mm_and_si128(before, preserve), _mm_andnot_si128(preserve, value)));
        };
        write(p.r, _mm_set1_epi8(char(r)));
        write(p.g, _mm_set1_epi8(char(g)));
        write(p.b, _mm_set1_epi8(char(b)));
        write(p.a, _mm_packus_epi16(alpha, alpha));
    }
#endif
    for (; i < weights.size(); ++i) {
        const int q = weights[i];
        if (!q)
            continue;
        p.b[i] = b;
        p.g[i] = g;
        p.r[i] = r;
        p.a[i] = std::uint8_t(replace ? (q * 255 + 16384) >> 15 : (q - 1) >> 7);
    }
}
void paint_row(const Raster& base, Raster& output, TileCoord, int x, int y, std::span<const Cell> row, Pixel ink,
               Composite mode, int opacity, bool mix) {
    auto first = std::ranges::find_if(row, [](auto q) { return q != 0; });
    if (first == row.end())
        return;
    if (output.depth != 32) {
        for (auto it = first; it != row.end(); ++it) {
            if (!*it)
                continue;
            const int pos = x + int(it - row.begin());
            const auto original = base.pixel(pos, y), result = composite(original, ink, mode, *it, opacity);
            if (result != original || mix)
                output.set_pixel(pos, y, result);
        }
        return;
    }
    // A dab can cross several working planes inside one native block.
    // Detach each output span on the first actual change, never per pixel.
    while (!row.empty()) {
        const auto src = base.read_row8(x, y);
        const auto n = std::min(row.size(), std::size_t(src.count));
        const auto part = row.first(n);
        if (!src.r && opacity == one && ink.a == 65535 &&
            (mode == Composite::Normal || mode == Composite::ReplaceAlpha)) {
            if (std::ranges::any_of(part, [](Cell c) { return c != 0; }))
                empty_rgba(output.writable_row8(x, y), part, ink, mode == Composite::ReplaceAlpha);
        } else {
            ColorRow8 out;
            for (std::size_t i = 0; i < n; ++i) {
                if (!part[i])
                    continue;
                const auto original = src.at(int(i));
                const auto result = mode == Composite::Normal ? normal_color(original, ink, part[i], opacity)
                                                              : composite(original, ink, mode, part[i], opacity);
                if (result == original && !mix)
                    continue;
                if (!out.r)
                    out = output.writable_row8(x, y);
                out.r[i] = std::uint8_t(result.r / 257);
                out.g[i] = std::uint8_t(result.g / 257);
                out.b[i] = std::uint8_t(result.b / 257);
                out.a[i] = std::uint8_t(result.a / 257);
            }
        }
        row = row.subspan(n);
        x += int(n);
    }
}
}  // namespace

void accumulate(std::span<Cell> covered, std::span<Cell> weights, int ceiling, bool maximum, bool refresh) {
    if (covered.size() != weights.size() || ceiling < 0 || ceiling > one)
        throw std::invalid_argument("Invalid ink row");
    std::size_t i = 0;
#if defined(__ARM_NEON)
    const auto top = vdupq_n_u16(Cell(ceiling));
    for (; i + 8 <= weights.size(); i += 8) {
        const auto q = vld1q_u16(weights.data() + i), a = vld1q_u16(covered.data() + i);
        const auto result = maximum ? vmaxq_u16(a, mult(top, q)) : vaddq_u16(a, mult(vqsubq_u16(top, a), q));
        const auto write = refresh ? vcgtq_u16(q, vdupq_n_u16(0)) : vcgtq_u16(result, a);
        vst1q_u16(covered.data() + i, result);
        vst1q_u16(weights.data() + i, vandq_u16(result, write));
    }
#elif defined(__SSE2__) || defined(_M_X64)
    const auto top = _mm_set1_epi16(static_cast<short>(ceiling));
    for (; i + 8 <= weights.size(); i += 8) {
        auto* out = reinterpret_cast<__m128i*>(covered.data() + i);
        auto* in = reinterpret_cast<__m128i*>(weights.data() + i);
        const auto q = _mm_loadu_si128(in), a = _mm_loadu_si128(out);
        const auto delta = maximum ? _mm_subs_epu16(mult(top, q), a) : mult(_mm_subs_epu16(top, a), q);
        const auto result = _mm_add_epi16(a, delta);
        _mm_storeu_si128(out, result);
        _mm_storeu_si128(in, _mm_andnot_si128(_mm_cmpeq_epi16(refresh ? q : delta, _mm_setzero_si128()), result));
    }
#endif
    for (; i < weights.size(); ++i) {
        const int old = covered[i], q = weights[i];
        const int result = maximum ? std::max(old, ceiling * q >> 15) : old + ((std::max(ceiling - old, 0) * q) >> 15);
        covered[i] = Cell(result);
        weights[i] = (refresh ? q != 0 : old != result) ? Cell(result) : 0;
    }
}
Program::Program(const Stroke& stroke) : stroke_(stroke) {
    if (stroke.references)
        boundary_.emplace();
    for (const auto& tip : stroke.style->tips)
        tips_.emplace_back(*tip);
    if (stroke.style->paper)
        paper_.emplace(*stroke.style);
    const bool colored = stroke.style->tip_color && !stroke.fixed_ink && stroke.style->colored_tips();
    // Glaze picks up colour but always retains the source alpha. A single-
    // ink bitmap discards that colour. Keep evaluating the dynamics in the
    // engine (including its random stream), and accumulate identical Q15
    // coverage without allocating or sampling an RGB pigment field.
    const auto& style = *stroke.style;
    const bool glaze_mask = stroke.coverage_only && stroke.fixed_ink && stroke.color.a == 65535 &&
                            style.blend == Composite::Normal && style.mix && style.water_mode == 2 &&
                            (!style.paper || style.texture_each) && !style.dual_enabled && !style.edge &&
                            !style.vary_color && !style.vary_stroke && !style.ribbon;
    if (!glaze_mask && (style.mix || style.vary_color || colored) && stroke.sampler == Sampler::Material)
        mixing_.emplace(*stroke.style);
}
Rect Program::paint(const Stamp& dab, const Raster& base, Raster& output, MaskTiles& masks, WetState& wet,
                    bool prepare_only) {
    const auto& style = *stroke_.style;
    const int flow = fixed(dab.flow), ceiling = fixed(dab.opacity), opacity = fixed(style.opacity);
    if (!flow || !ceiling)
        return {};
    const int intensity = paper_ ? paper_->intensity(dab.density) : 0;
    const int scale = dab.ribbon ? 1 : coverage_step(style, stroke_.input_zoom, dab.radius);
    const auto axes = rotation(dab.angle);
    double dx = dab.radius, dy = dab.radius;
    Shape shape{};
    BitmapDab bitmap{};
    std::optional<RibbonPatch> ribbon;
    if (dab.ribbon) {
        ribbon.emplace(dab, tips_.at(dab.tip.index));
        const auto extent = ribbon->extent(dab.x, dab.y);
        dx = extent.x;
        dy = extent.y;
    } else if (tips_.empty()) {
        const bool swap = dab.thickness > 1.00000001;
        const bool vertical = style.vertical != swap;
        const auto radius = swap ? dab.radius * dab.thickness : dab.radius;
        const auto aspect = swap ? 1 / dab.thickness : dab.thickness;
        shape = {dab.x,          dab.y,
                 radius,         aspect,
                 style.hardness, vertical ? Rotation{-axes.s, axes.c} : axes,
                 dab.aa,         bool(paper_) && style.texture_each && style.texture_stress};
        dx = dy = radius;
    } else {
        auto image = tips_.at(dab.tip.index).tip(dab.radius / scale, dab.aa);
        const double size = 2 * dab.radius / std::max(image.width, image.height);
        const double sx = style.vertical ? size : size * dab.thickness,
                     sy = style.vertical ? size * dab.thickness : size;
        const auto half_w = image.width * sx * .5, half_h = image.height * sy * .5;
        dx = std::abs(half_w * axes.c) + std::abs(half_h * axes.s);
        dy = std::abs(half_w * axes.s) + std::abs(half_h * axes.c);
        bitmap = {image, dab.x,      dab.y, (dab.tip.horizontal ? -1. : 1.) / sx, (dab.tip.vertical ? -1. : 1.) / sy,
                  axes,  dab.aa != 0};
    }
    if (!std::isfinite(dx) || !std::isfinite(dy))
        throw std::invalid_argument("Invalid brush geometry");
    const auto clip = [](double x, int limit) { return int(std::clamp(x, 0., double(limit))); };
    auto x0 = clip(std::floor(dab.x - dx - 1), output.width), x1 = clip(std::ceil(dab.x + dx + 1), output.width);
    auto y0 = clip(std::floor(dab.y - dy - 1), output.height), y1 = clip(std::ceil(dab.y + dy + 1), output.height);
    auto box = stroke_.clip;
    if (box.width) {
        x0 = std::max(x0, box.x);
        y0 = std::max(y0, box.y);
        x1 = std::min(x1, clip(double(box.x) + box.width, output.width));
        y1 = std::min(y1, clip(double(box.y) + box.height, output.height));
    }
    if (x0 >= x1 || y0 >= y1)
        return {};
    const bool colored = mixing_ && !style.mix && !stroke_.fixed_ink && style.tip_color && !tips_.empty() &&
                         !style.tips.at(dab.tip.index)->tones.empty();
    CoverageGrid grid(colored ? 1 : scale);
    if (grid.step > 1) {
        if (tips_.empty()) {
            shape.cx /= scale;
            shape.cy /= scale;
            shape.radius /= scale;
        } else {
            bitmap.cx /= scale;
            bitmap.cy /= scale;
            bitmap.u_step *= scale;
            bitmap.v_step *= scale;
        }
    }
    const auto cached = ribbon || scale > 1 ? nullptr
                                            : transformed(style, shape, bitmap, dab, flow, {x0, y0, x1 - x0, y1 - y0},
                                                          colored, prepare_only);
    if (prepare_only)
        return {};
    const bool limited = boundary_ && boundary_->prepare(stroke_, {x0, y0, x1 - x0, y1 - y0}, dab.x, dab.y, output);
    auto prepare = [&](int left, int right, int y, std::span<Cell> row) {
        TipColors colors{{}, dab.ink, dab.secondary.value_or(stroke_.secondary), nullptr, style.mix};
        if (colored) {
            colors.output = mixing_->colors(left, y, right - left);
            colors.space = &mixing_->space();
        }
        if (cached) {
            const auto pos = std::size_t(y - y0) * (x1 - x0) + (left - x0);
            std::copy_n(cached->weights.data() + pos, right - left, row.data());
            if (colored) {
                // Recolour from the original tip values. The live foreground,
                // secondary colour, opacity and perceptual mix can all differ
                // from those used when the coverage was first requested.
                const auto channels = cached->transform.channels;
                auto* tones = cached->tones.data() + pos * channels;
                if (channels == 1) {
                    for (std::size_t i = 0; i < row.size(); ++i)
                        if (row[i])
                            colors.shade(i, 1, tones[i], 0, 0);
                } else {
                    for (std::size_t i = 0; i < row.size(); ++i)
                        if (row[i])
                            colors.shade(i, 3, tones[3 * i], tones[3 * i + 1], tones[3 * i + 2]);
                }
            }
        } else if (ribbon)
            ribbon->row(left, y, row, flow, colors);
        else if (grid.step > 1)
            grid.sample(left, y, row, [&](int x, int y, std::span<Cell> samples) {
                if (tips_.empty())
                    shape.row(x, y, samples, flow);
                else
                    bitmap.row(x, y, samples, flow, colors);
            });
        else if (tips_.empty())
            shape.row(left, y, row, flow);
        else
            bitmap.row(left, y, row, flow, colors);
        if (limited || stroke_.stencil || (intensity && style.texture_each)) {
            for (int x = left; x < right; ++x) {
                auto& q = row[x - left];
                if (!q)
                    continue;
                if ((limited && !boundary_->contains(x, y)) ||
                    (stroke_.stencil && !stroke_.stencil->pixels[std::size_t(y - box.y) * box.width + (x - box.x)]))
                    q = 0;
                else if (intensity && style.texture_each)
                    q = Cell(paper_->apply(q, intensity, flow, x, y));
            }
        }
    };
    if (mixing_) {
        // Measure the entire masked footprint before changing any tile. This
        // keeps feedback independent of visit order at tile boundaries.
        mixing_->begin({x0, y0, x1 - x0, y1 - y0}, colored);
        for (int y = y0; y < y1; ++y) {
            for (int left = x0; left < x1;) {
                int right = std::min(x1, (left / side + 1) * side);
                prepare(left, right, y, mixing_->mask(left, y, right - left));
                left = right;
            }
        }
        if (!mixing_->sample(output, wet, dab.wet, dab.ink))
            return {};
    }
    std::array<Cell, side> samples;
    for (int ty = y0 / side; ty <= (y1 - 1) / side; ++ty)
        for (int tx = x0 / side; tx <= (x1 - 1) / side; ++tx) {
            const TileCoord key{tx, ty};
            Cell* mask = nullptr;
            Cell* textured = nullptr;
            std::shared_ptr<std::vector<Pixel>>* pigment = nullptr;
            const int left = std::max(x0, tx * side), right = std::min(x1, (tx + 1) * side);
            auto row = std::span(samples).first(std::size_t(right - left));
            for (int y = std::max(y0, ty * side); y < std::min(y1, (ty + 1) * side); ++y) {
                if (mixing_)
                    row = mixing_->mask(left, y, right - left);
                else
                    prepare(left, right, y, row);
                if (!mask) {
                    if (std::ranges::none_of(row, [](Cell c) { return c != 0; }))
                        continue;
                    if (coverage_limit && masks.size() >= coverage_limit && !masks.contains(key))
                        throw CoverageFull{};
                    auto& ptr = masks[key];
                    if (!ptr)
                        ptr = std::make_shared<std::vector<Cell>>(side * side);
                    else if (ptr.use_count() != 1)
                        ptr = std::make_shared<std::vector<Cell>>(*ptr);
                    mask = ptr->data();
                    if (wet.capture && paper_ && !style.texture_each) {
                        auto& colorMask = wet.textured[key];
                        if (!colorMask)
                            colorMask = std::make_shared<std::vector<Cell>>(side * side);
                        else if (colorMask.use_count() != 1)
                            colorMask = std::make_shared<std::vector<Cell>>(*colorMask);
                        textured = colorMask->data();
                    }
                }
                if (mixing_) {
                    if (!pigment)
                        pigment = &wet.pigment[key];
                    mixing_->paint_row(base, output, left, y, {mask + (y % side) * side + left % side, row.size()}, row,
                                       *pigment, ceiling, opacity, paper_ ? &*paper_ : nullptr, intensity,
                                       textured ? textured + (y % side) * side + left % side : nullptr);
                    continue;
                }
                accumulate({mask + (y % side) * side + left % side, row.size()}, row, ceiling, style.darken_overlap,
                           style.mix);
                if (textured || (intensity && !style.texture_each)) {
                    for (int x = left; x < right; ++x) {
                        auto& q = row[x - left];
                        if (!q)
                            continue;
                        if (intensity)
                            q = Cell(paper_->apply(q, intensity, opacity, x, y));
                        if (textured)
                            textured[(y % side) * side + x % side] = q;
                    }
                }
                if (coverage_limit)
                    continue;
                paint_row(base, output, key, left, y, row, dab.ink, style.blend, opacity, style.mix);
            }
        }
    return {x0, y0, x1 - x0, y1 - y0};
}
void resolve_dry(const DryCoverage& data, Raster& dst, const Stroke& s) {
    auto base = dst;
    const auto b = data.bounds;
    const int opacity = fixed(s.style->opacity);
    for (const auto& [key, mask] : data.masks) {
        const int x = key.x * side, y = key.y * side;
        const int l = std::max(b.x, x), r = std::min(b.x + b.width, x + side);
        const int t = std::max(b.y, y), bottom = std::min(b.y + b.height, y + side);
        if (l >= r)
            continue;
        for (int j = t; j < bottom; ++j) {
            auto begin = mask->data() + (j - y) * side + l - x;
            paint_row(base, dst, key, l, j, {begin, std::size_t(r - l)}, s.color, s.style->blend, opacity, false);
        }
    }
}
}  // namespace retas::brush::plot

void retas::brush::DryCoverage::composite_into(Raster& dst, const Stroke& source) const {
    plot::resolve_dry(*this, dst, source);
}
