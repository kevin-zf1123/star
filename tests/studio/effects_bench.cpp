// Optional device test. Use the shipping renderer and shader bytecode.
// A timed frame ends only when the GPU finishes the complete canvas.
#include "../../src/studio/render/effects_gpu.hpp"
#include <spiderui/window.hpp>
#include <algorithm>
#include <chrono>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

namespace retas::studio {
namespace {
namespace ui = spiderui;
using namespace fx;
using Timer = std::chrono::steady_clock;
double elapsed(Timer::time_point at) {
    return std::chrono::duration<double, std::milli>(Timer::now() - at).count();
}
auto pattern(int w, int h, bool alpha = false) {
    auto image = std::make_shared<ui::Image>(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            auto* p = image->rgba.data() + std::size_t(y * w + x) * 4;
            p[0] = std::uint8_t((x / 7) * 9 + y / 3);
            p[1] = std::uint8_t(x * 2 + y);
            p[2] = std::uint8_t(y / 7 + x % 17 + 37);
            p[3] = alpha ? std::uint8_t((x * 13 + y * 4) % 256) : 255;
        }
    return image;
}
ui::Frame frame(const ui::Picture& picture) {
    if (!picture)
        throw std::runtime_error("GPU implementation unavailable");
    ui::Rect page{0, 0, float(picture->width), float(picture->height)};
    ui::Frame f{page};
    f.damage.push_back(page);
    ui::Painter painter(f, page);
    painter.box(page, ui::Color::rgb(0xffffff));
    painter.image(page, picture, 1, ui::Sampling::Nearest);
    return f;
}
void optical_edits(ui::Offscreen& gpu) {
    auto image = pattern(129, 81, true);
    for (float scale : {1.f, 1.5f, 2.f}) {
        for (unsigned i = 0; i < 5; ++i) {
            auto effect = make(Op::Brightness);
            change(effect, 0, -60.f + i * 25.f);
            auto picture = effects::filtered({image}, {{effect}});
            ui::Frame f{{0, 0, 724, 394}};
            f.damage.push_back(f.viewport);
            f.scale = scale;
            ui::Painter p(f, f.viewport);
            p.box(f.viewport, ui::Color::rgb(0x101113));
            for (int j = 0; j < 28; ++j)
                p.box({j * 26.f, 8, 12, 380}, ui::Color::rgb(0x7299d3));
            p.image({180, 80, 234, 183}, picture);
            auto glass = ui::Glass{};
            glass.frost = 3;
            for (int j = 0; j < 6; ++j) {
                auto x = 15 + j * 117.f;
                p.glass({x, 49, 111, 234}, ui::Color::rgb(0xbfe5ff, .16f), 16, glass);
                p.box({x + 7, 63, 97, 5}, ui::Color::rgb(0xe85d99), 2);
                p.glass({x + 9, 152, 93, 80}, ui::Color::rgb(0xeeffaa, .23f), 16, glass);
            }
            p.glass({117, 179, 275, 154}, ui::Color::rgb(0x8898cc, .3f), 16, glass);
            p.box({133 + i * 7.f, 294, 20, 20}, ui::Color::rgb(0xffa956), 10);
            auto got = gpu.render(f, scale);
            ui::Offscreen cold;
            auto expected = cold.render(f, scale);
            if (got->rgba != expected->rgba)
                throw std::runtime_error("stale optical surface at scale " + std::to_string(scale) + " iteration " +
                                         std::to_string(i));
        }
    }
}
void compare(ui::Offscreen& gpu) {
    unsigned errors = 0;
    const Grid size{129, 81};
    for (bool transparent : {false, true}) {
        auto im = pattern(size.width, size.height, transparent);
        std::vector<Word> input(size.count()), output(size.count());
        std::memcpy(input.data(), im->rgba.data(), im->rgba.size());
        Host reference;
        auto check = [&](const Stack& stack, std::string_view title) {
            reference.run(size, stack, input, output);
            auto expected = std::make_shared<ui::Image>(size.width, size.height);
            std::memcpy(expected->rgba.data(), output.data(), expected->rgba.size());
            auto target = gpu.render(frame(expected));
            effects::Layers layer{im};
            if (!effects::bind_masks(layer, stack))
                throw std::runtime_error("mask input");
            auto measured = gpu.render(frame(effects::filtered(layer, stack)));
            unsigned maximum = 0, high = 0;
            double total = 0;
            for (std::size_t k = 0; k < target->rgba.size(); ++k) {
                auto error = unsigned(std::abs(int(target->rgba[k]) - measured->rgba[k]));
                maximum = std::max(error, maximum);
                if (error > 2)
                    ++high;
                total += error;
            }
            if (maximum > 2 || total / target->rgba.size() > .01)
                std::cout << "check " << title << " alpha=" << transparent << " max=" << maximum << " high=" << high
                          << " mean=" << total / target->rgba.size() << '\n';
            if (high > size.count() / 100 || total / target->rgba.size() > .25)
                ++errors;
        };
        for (auto& def : catalog()) {
            auto op = make(def.op);
            if (def.count)
                change(op, 0, op.p[0] + 1);
            op.opacity = .85f;
            check({{op}}, def.key);
        }
        check({{make(Op::Invert), make(Op::Curve), make(Op::Unsharp), make(Op::Gradient), make(Op::Box)}}, "stack");
        for (auto op : {Op::Motion, Op::Lens, Op::Spin, Op::Radial}) {
            auto path = make(op);
            for (float n : {5.f, 9.f, 31.f}) {
                change(path, op == Op::Lens ? 5 : 3, n);
                if (op == Op::Motion)
                    change(path, 1, 33.f);
                check({{path}}, "sample trajectory");
            }
        }
        for (float radius : {1.f, 3.f}) {
            auto median = make(Op::Median);
            median.p[0] = radius;
            check({{median}}, "median endpoint");
        }
        for (auto op : {Op::LineWidth, Op::Dust, Op::Watercolor, Op::Border, Op::Gaussian, Op::HighPass}) {
            auto item = make(op);
            for (float radius : {.25f, 4.f, 5.f, 6.f, 8.f, 11.f, 32.f}) {
                change(item, 0, radius);
                check({{item}}, std::string(describe(op).key) + " r=" + std::to_string(radius));
            }
        }
        auto map = std::make_shared<Raster>(size.width, size.height, 8);
        map->color_order = 0;
        auto data = std::make_shared<Bytes>(map->tile_bytes(), 0);
        for (int y = 0; y < size.height; ++y)
            for (int x = 0; x < size.width; ++x)
                data->at(y * Raster::tile_side + x) = std::uint8_t(x * 3 + y * 7);
        map->tiles[{0, 0}] = data;
        auto first = make(Op::Invert), second = make(Op::Gaussian);
        first.mask = map;
        second.mask = map;
        second.mask_inverted = true;
        second.opacity = .75f;
        check({{make(Op::Brightness), first, make(Op::Exposure), second}}, "node masks");
        effects::Layers layers{im};
        Stack edited{{make(Op::Gaussian), first, second}};
        effects::Prefix prefix;
        if (!effects::bind_masks(layers, edited))
            throw std::runtime_error("mask binding");
        auto verify = [&] {
            auto split = effects::preview(prefix, 2, layers, edited);
            if (!prefix.picture || !split || !split->compute || split->compute->inputs[0] != prefix.picture)
                throw std::runtime_error("unbound filter prefix");
            auto cached = gpu.render(frame(split));
            auto full = gpu.render(frame(effects::filtered(layers, edited)));
            if (cached->rgba != full->rgba)
                throw std::runtime_error("stale prefix pixels");
        };
        verify();
        auto previous = prefix.picture;
        change(edited.nodes.back(), 0, 3);
        verify();
        if (previous != prefix.picture)
            throw std::runtime_error("lost stable prefix");
        edited.nodes[1].mask_inverted = true;
        verify();
        if (previous == prefix.picture)
            throw std::runtime_error("retained an edited mask");
        for (auto kind : {Op::Gaussian, Op::HighPass, Op::Median, Op::Motion, Op::Watercolor}) {
            Stack amount{{make(kind), make(Op::Brightness)}};
            amount.nodes.front().mask = map;
            ui::Picture known;
            for (float alpha : {.27f, .63f, .84f}) {
                amount.nodes.front().opacity = alpha;
                auto split = effects::preview(prefix, 0, layers, amount, {}, true);
                if (!split || !prefix.picture || (known && known != prefix.picture))
                    throw std::runtime_error("opacity changed the effect source");
                known = prefix.picture;
                auto cached = gpu.render(frame(split));
                auto full = gpu.render(frame(effects::filtered(layers, amount)));
                if (cached->rgba != full->rgba)
                    throw std::runtime_error("opacity ignored coverage for " + std::string(describe(kind).key));
            }
        }
    }
    std::cout << "GPU reference " << catalog().size() << " operations, opaque and translucent. Failed " << errors
              << std::endl;
    if (errors)
        throw std::runtime_error("GPU image discrepancy");
}
void profile(ui::Offscreen& gpu, int iterations, std::string_view name) {
    const Grid grid{3507, 2481};
    auto image = pattern(grid.width, grid.height, true);
    effects::Layers layers{image};
    layers.paper = ui::Color::rgb(0xffffff);
    auto analyzed = Timer::now();
    layers.statistics = std::make_shared<const fx::Statistics>(fx::analyze(image->rgba));
    std::cout << "source histogram " << elapsed(analyzed) << " ms\n";
    const bool all = name == "all";
    const bool playback = name == "suite";
    std::cout << "GPU " << gpu.driver() << " grid=" << grid.width << "x" << grid.height << " samples=" << iterations
              << " waits=GPU-complete\n";
    for (auto& def : catalog()) {
        const auto op = def.op;
        if (playback && !(op == Op::Brightness || op == Op::HSL || op == Op::Curve || op == Op::Gaussian ||
                          op == Op::Unsharp || op == Op::Mosaic || op == Op::Motion || op == Op::Twirl))
            continue;
        if (!playback && !all && def.key != name)
            continue;
        std::vector<double> samples;
        double first = 0;
        ui::Picture last;
        for (int i = -3; i < iterations; ++i) {
            auto start = Timer::now();
            auto node = make(def.op);
            if (def.count && op != Op::Curve && op != Op::AutoLevels && op != Op::Gradient) {
                auto offset = def.fields[0].step * float((i + 3) % 5);
                change(node, 0, node.p[0] + offset);
            } else
                node.opacity = .5f + .03f * float((i + 3) % 16);
            last = effects::filtered(layers, {{node}});
            if (!last || !last->compute)
                throw std::runtime_error("Frame did not run its GPU graph");
            gpu.submit(frame(last));
            gpu.wait_idle();
            auto ms = elapsed(start);
            if (i == -3)
                first = ms;
            if (i >= 0)
                samples.push_back(ms);
        }
        std::ranges::sort(samples);
        auto ms = std::accumulate(samples.begin(), samples.end(), 0.) / samples.size();
        std::cout << "perf " << def.key << " cold=" << first << " mean=" << ms << " p50=" << samples[samples.size() / 2]
                  << " p95=" << samples[(samples.size() * 95 - 1) / 100] << " max=" << samples.back()
                  << " Hz=" << 1000 / ms << std::endl;
    }
}
}  // namespace
int benchmark_effects(std::string_view which) {
    if (!effects::available())
        throw std::runtime_error("No GPU kernels compiled");
    ui::Offscreen gpu;
    std::cout << "effects device " << gpu.driver() << std::endl;
    if (which == "check" || which == "suite" || which == "all")
        compare(gpu);
    if (which == "optics") {
        optical_edits(gpu);
        std::cout << "Optical coverage OK" << std::endl;
        return 0;
    }
    if (which != "check") {
        auto split = which.find(',');
        int n = 24;
        if (split != which.npos) {
            auto count = which.substr(split + 1);
            if (std::from_chars(count.data(), count.data() + count.size(), n).ec != std::errc{} || n < 1 || n > 1024)
                throw std::invalid_argument("Invalid sample count");
            which = which.substr(0, split);
        }
        profile(gpu, n, which);
    }
    return 0;
}
}  // namespace retas::studio
#ifdef STAR_FX_PROBE_MAIN
int main(int argc, char** argv) try {
    return retas::studio::benchmark_effects(argc > 1 ? argv[1] : "check");
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
#endif
