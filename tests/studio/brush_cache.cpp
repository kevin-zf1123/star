#include "../../src/tools/brush/tip_cache.hpp"
#include "../../src/tools/brush/response.hpp"
#include "../../src/tools/brush/color_row.hpp"
#include "retas/brush/archive.hpp"
#include "support.hpp"
#include <algorithm>
#include <future>
#include <cmath>
#include <iostream>

namespace {
using namespace retas;
using namespace retas::brush;
void equations() {
    PressureCurve calibration({{{0, 0}, {.12, .41}, {.52, .83}, {.73, .90}, {1, 1}}});
    Style s;
    auto& d = s.control(Channel::Size);
    d.flags = 16 | 32 | 64 | 128;
    d.minimum = .07;
    d.random_min = .25;
    d.speed_min = .2;
    d.tilt_min = .15;
    d.tilt_max = .95;
    d.pressure.points = {{0, .05}, {.18, .22}, {.6, .93}, {1, .95}};
    d.tilt.points = {{0, 1}, {.45, .35}, {1, 0}};
    d.speed.points = {{0, 0}, {1, 1}};
    auto prepared = DiameterTable::prepare(d, calibration);
    Response optimized;
    optimized.prepare(s, &calibration);
    for (int i = 0; i < 32769; ++i) {
        auto raw = float(i) / 32768;
        auto p = calibration.map(raw);
        auto v = d.minimum + (1 - d.minimum) * d.pressure.value(p);
        require(prepared->raw(raw) == v && prepared->calibrated(p) == v, "size table rounded a nonlinear response");
        auto x = double(i % 90), y = double(i % 57);
        auto tilt = (90. - std::max(x, y)) / 90.;
        auto speed = double(i) / 32769;
        std::uint32_t a = i, b = i;
        auto reference = d.apply(2., p, tilt, speed, a);
        auto fused = optimized.apply(Channel::Size, 2., {1, 2, p, x, y}, speed, b);
        require(a == b && reference == fused, "pressure specialization or RNG drift");
    }
    d.pressure.points = {{0, .1}, {.2, .4}, {.7, .9}, {1, .95}};
    require(!prepared->matches(d, calibration), "stale brush curve");
    for (double c : {0., .25, 1.}) {
        d.flags = 16 | 32 | 64 | 128;
        d.pressure.points = {{0, c}, {.6, c}, {1, c}};
        d.tilt_min = d.tilt_max = 1.;
        d.speed_min = 1.;
        d.random_min = 1.;
        Response r;
        r.prepare(s, nullptr);
        unsigned seed = 7, compare = 7;
        d.apply(13., .2, .3, .4, compare);
        auto out = r.apply(Channel::Size, 13., {2, 4, .17}, .65, seed);
        require(seed == compare && out == 13. * (d.minimum + (1. - d.minimum) * c),
                "constant response or random stream");
    }
    d.flags = 0;
    optimized.prepare(s, nullptr);
    unsigned before = 73;
    require(optimized.apply(Channel::Size, 8., {3, 2, .2, 70, 10}, .2, before) == 8. && before == 73,
            "switching to constant pressure retained the previous response");
    d.flags = 16;
    d.minimum = .25;
    d.pressure.points = {{0, 0}, {1, 1}};
    optimized.prepare(s, nullptr);
    require(optimized.apply(Channel::Size, 8., {3, 2, .5, 70, 10}, .2, before) == 5. && before == 73,
            "a reused channel read the old calibrated size table");
    for (unsigned coverage = 0; coverage <= 32768; ++coverage) {
        auto a = Pixel{std::uint16_t(coverage * 17), 12345, 0, std::uint16_t(coverage * 31)};
        auto b = Pixel{31699, 25487, 123, std::uint16_t(65535 - coverage / 2)};
        for (unsigned opacity : {0u, 16375u, 32768u})
            require(plot::normal_color(a, b, coverage, opacity) ==
                        composite(a, b, Composite::Normal, coverage, opacity),
                    "normal blend differs from integer reference");
    }
}
void round_dab() {
    constexpr int Q = 32768, side = 1024;
    for (auto [radius, offset] : std::array<std::pair<double, double>, 8>{{{.55, .002},
                                                                           {1., .25},
                                                                           {3.2, .13},
                                                                           {6.125, .314159},
                                                                           {17.5, .5},
                                                                           {50., .33},
                                                                           {137.875, .1},
                                                                           {261.7, .05}}})
        for (auto hardness : {1., .74, .12})
            for (int aa : {0, 1, 2, 3})
                for (bool raised : {false, true}) {
                    double cx = 264.5 + offset, cy = 185.5 - offset;
                    plot::Shape shape{cx, cy, radius, 1., hardness, plot::rotation(124), aa, raised};
                    auto rounded = [](double d) { return std::int64_t(d + std::copysign(.50000001, d)); };
                    auto scale = rounded((side << 8) / radius);
                    auto coord = [&](double center, int at) {
                        auto delta = (scale * at - rounded((center - (aa ? .5 : 0.)) * scale));
                        return unsigned(std::abs(delta >> 8));
                    };
                    int first = std::max(0, int(cx - radius) - 3), end = int(std::ceil(cx + radius)) + 3;
                    std::vector<std::uint16_t> values(end - first);
                    for (int y = std::max(0, int(cy - radius) - 2); y <= cy + radius + 2;
                         y += std::max(1, int(radius / 13))) {
                        int flow = (y * 1031 + 515) % Q + 1;
                        for (int x = first; x < end; x += 37)
                            shape.row(x, y, std::span(values).subspan(x - first, std::min(37, end - x)), flow);
                        for (int x = first; x < end; ++x) {
                            auto dy = y - cy + .5, dx = x - cx + .5;
                            auto disc = radius * radius - dy * dy;
                            int weight{};
                            if (disc > 0) {
                                if (!aa) {
                                    const auto u = std::max(0., std::sqrt(disc) - .4);
                                    if (x >= std::trunc(cx - u) && x <= std::trunc(cx + u))
                                        weight = flow;
                                } else {
                                    const auto t = std::min(aa + .5, radius), r2 = dx * dx + dy * dy;
                                    auto inner = std::max(0., radius - t);
                                    if (r2 < radius * radius) {
                                        auto factor = r2 <= inner * inner
                                                          ? Q
                                                          : int(Q * std::min(1., (radius - std::sqrt(r2)) / t));
                                        weight = (factor * flow) >> 15;
                                    }
                                }
                            }
                            if (weight && hardness < 1.) {
                                auto attenuation = plot::hardness_sample(hardness, raised, coord(cx, x), coord(cy, y));
                                weight = int(std::min<std::uint64_t>(Q, (std::uint64_t(weight) * attenuation) >> 15));
                            }
                            require(values[x - first] == weight, "round dab changed fixed-point coverage or clipping");
                        }
                    }
                }
}
std::shared_ptr<Style> pen(bool texture) {
    auto style = std::make_shared<Style>();
    style->size = 96;
    style->angle = 33;
    style->thickness = .56;
    style->hardness = .63;
    style->aa = 2;
    style->spacing = 0;
    style->interval = .125;
    if (texture) {
        auto tip = std::make_shared<Mask>();
        tip->width = 63;
        tip->height = 51;
        for (int i = 0; i < tip->width * tip->height; ++i)
            tip->pixels.push_back(std::uint8_t(i * 71));
        style->tips.push_back(tip);
    }
    return style;
}
Raster trace(std::shared_ptr<const Style> style, double offset = 0., bool changed = false) {
    Stroke s;
    s.style = style;
    s.diameter = style->size;
    s.color = changed ? Pixel::rgba8(228, 47, 26, 123) : Pixel::rgba8(19, 34, 233);
    s.secondary = changed ? Pixel::rgba8(15, 217, 42) : Pixel::rgba8(254, 241, 113);
    Raster paper(450, 211, 32, 200);
    Engine engine(paper, s);
    for (unsigned i = 0; i < 25; ++i)
        engine.append({71. + 12 * i + offset, 110. + offset, 1., 0, 0, 0, 8000000ull * i + 1});
    engine.finish();
    return engine.result();
}
void colored_reuse() {
    Temporary tmp;
    const auto name = tmp.path / "color.msgpack";
    for (unsigned channels : {1u, 3u})
        for (int aa : {0, 2}) {
            auto s = pen(true);
            auto image = std::make_shared<Mask>(*s->tips.front());
            image->tones.resize(image->pixels.size() * channels);
            for (std::size_t i = 0; i < image->tones.size(); ++i)
                image->tones[i] = std::uint8_t(17 + i * 137);
            s->tips.front() = image;
            s->aa = aa;
            s->tip_color = true;
            bake_tip_cache(*s, 200);
            auto direct = [&](const Style& preset, bool changed) {
                auto raw = std::make_shared<Style>(preset);
                raw->cache.reset();
                return trace(raw, .3125, changed);
            };
            auto first = trace(s, .3125);
            require(first.same_pixels(direct(*s, false)), "colored tip changed when cached");
            auto hot = tip_cache_stats(*s).hits;
            auto new_ink = trace(s, .3125, true);
            require(tip_cache_stats(*s).hits > hot && !first.same_pixels(new_ink) &&
                        new_ink.same_pixels(direct(*s, true)),
                    "tip retained the previous foreground, secondary color or alpha");
            save_library(name, {{"color", "color", s}});
            auto restored = read_library(name).front().style;
            require(tip_cache_stats(*restored).saved && new_ink.same_pixels(trace(restored, .3125, true)) &&
                        tip_cache_stats(*restored).hits,
                    "colored tip cache did not survive reload");
            auto next = std::make_shared<Style>(*restored);
            next->color_mix = 1;
            require(trace(next, .3125, true).same_pixels(direct(*next, true)), "stale palette interpolation");
            next->tip_color = false;
            require(trace(next, .3125).same_pixels(direct(*next, false)) && !first.same_pixels(trace(next, .3125)),
                    "single-ink plane reused color coverage");
            auto changed = std::make_shared<Style>(*s);
            clear_tip_cache(*changed);
            auto different = std::make_shared<Mask>(*image);
            different->tones[1] ^= 1;
            changed->tips.front() = different;
            plot::unpack_tips(*changed, plot::pack_tips(*s, 1 << 24), 1 << 24);
            require(!tip_cache_stats(*changed).entries, "cache for different colored tip accepted");
        }
}
void reuse() {
    Temporary tmp;
    auto name = tmp.path / "brush.msgpack";
    for (bool bitmap : {false, true}) {
        auto s = pen(bitmap);
        auto original = std::make_shared<Style>(*s);
        original->cache.reset();
        auto expected = trace(original);
        bake_tip_cache(*s, 200);
        auto baked = tip_cache_stats(*s);
        require(baked.saved && baked.entries >= 9 && baked.bytes, "incomplete manual tip cache");
        auto first = trace(s);
        require(expected.same_pixels(first), "shape changed when baked");
        auto next = trace(s);
        require(expected.same_pixels(next) && tip_cache_stats(*s).hits > baked.hits, "no reuse");
        save_library(name, {{"a", "a", s}});
        auto recovered = read_library(name).front().style;
        require(tip_cache_stats(*recovered).entries && trace(recovered).same_pixels(expected), "cache reload");
        auto blob = plot::pack_tips(*recovered, 1 << 24);
        require(!blob.empty(), "empty cache payload");
        auto alter = std::make_shared<Style>(*s);
        clear_tip_cache(*alter);
        blob.back() ^= 1;
        plot::unpack_tips(*alter, blob, 1 << 24);
        require(!tip_cache_stats(*alter).entries && !tip_cache_stats(*alter).saved, "corrupt cache accepted");
        require(tip_cache_stats(*s).entries != 0, "clearing one copy evicted the shared preset");
        for (int i = 0; i < 16; ++i) {
            auto angle = i * 19.6;
            s->angle = angle;
            s->thickness = .1 + .05 * i;
            s->size = 9.5 + 3.75 * i;
            auto disabled = std::make_shared<Style>(*s);
            disabled->cache.reset();
            for (double offset : {.0, .5, .3125, .1234567}) {
                auto answer = trace(disabled, offset);
                require(answer.same_pixels(trace(s, offset)) && answer.same_pixels(trace(s, offset)),
                        "aspect, subpixel position or rotation was rounded");
            }
        }
        s->angle = 120;
        s->size = 76;
        auto batch = [s] { return trace(s); };
        auto parallel = std::async(std::launch::async, batch);
        require(batch().same_pixels(parallel.get()), "parallel preview mutated cached coverage");
        clear_tip_cache(*s);
        require(!tip_cache_stats(*s).entries && !tip_cache_stats(*s).saved, "manual clear");
        save_library(name, {{"a", "a", s}});
        require(!tip_cache_stats(*read_library(name).front().style).entries, "clear did not persist");
    }
}
}  // namespace
int main() try {
    equations();
    round_dab();
    reuse();
    colored_reuse();
    std::cout << "Full-precision dynamics, compositing and tip cache passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
