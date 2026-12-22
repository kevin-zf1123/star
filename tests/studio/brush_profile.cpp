#include "../../src/tools/brush/response.hpp"
#include "retas/brush/archive.hpp"
#include "retas/brush/pressure.hpp"
#include "support.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <numeric>
#include <string>

using namespace retas;
using namespace retas::brush;
namespace {
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point from) {
    return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
}
Raster paper(int w, int h) {
    Raster canvas(w, h, 32, 200);
    for (int y = h / 5; y < h * 4 / 5; ++y)
        for (int x = w / 5; x < w * 4 / 5; ++x) {
            auto v = x < w / 2 ? Pixel::rgba8(239, 104, 83) : Pixel::rgba8(48, 125, 223, 180);
            canvas.set_pixel(x, y, v);
        }
    return canvas;
}
struct Run {
    Raster image;
    double ms;
};
Run exercise(const Raster& canvas, const Stroke& s, bool live, bool vector = false) {
    auto start = Clock::now();
    Engine process(canvas, s, vector);
    for (std::size_t k = 0; k < s.samples.size(); ++k) {
        process.append(s.samples[k]);
        if (live && k % 6 == 4) {
            (void)process.result();
            (void)process.take_damage();
        }
    }
    process.finish();
    auto result = process.result();
    return {std::move(result), elapsed(start)};
}
Stroke create(const Preset& p, bool large = false) {
    Stroke s;
    s.style = p.style;
    s.name = p.title;
    s.device = ContactSource::Tablet;
    s.diameter = large ? 512. : std::clamp(p.style->pixels(200), 8., 64.);
    s.seed = 42;
    s.color = Pixel::rgba8(70, 179, 120);
    s.secondary = Pixel::rgba8(205, 167, 249);
    for (unsigned i = 0; i < 24; ++i)
        s.samples.push_back({large ? 300. + 10 * i : 26. + i * 5, large ? 300. : 68. + 23. * std::sin(i * .34),
                             large ? 1. : .19 + .8 * std::sin(i * 3.14159 / 24.), 10. * std::sin(i * .6), -13.,
                             double((i % 5) * 15), 10'000'000ULL * (i + 1)});
    return s;
}
void visible_retry(const Preset& p) {
    const auto big = paper(960, 736);
    for (unsigned seed : {42u, 113u, 5120u, 7721u}) {
        auto s = create(p);
        s.seed = seed;
        s.diameter = p.style->pixels(200);
        for (std::size_t i = 0; i < s.samples.size(); ++i) {
            auto& q = s.samples[i];
            q.x = 200 + 22. * i;
            q.y = 368. + 110 * std::sin(i * .41);
            q.pressure = .83;
        }
        auto repeat = exercise(big, s, true);
        require(repeat.image.same_pixels(exercise(big, s, false).image), "long replay");
        if (!big.same_pixels(repeat.image)) {
            std::cerr << "longer stroke visible " << p.id.substr(p.id.size() > 8 ? p.id.size() - 8 : 0)
                      << " seed=" << seed << '\n';
            return;
        }
    }
    throw std::runtime_error("no mark even on a long stroke");
}
void one(const Preset& p, const Raster& canvas, std::string id, bool force_variants) {
    auto s = create(p);
    auto first = exercise(canvas, s, true);
    auto next = exercise(canvas, s, false);
    require(first.image.same_pixels(next.image), "cadence");
    bool changed = !first.image.same_pixels(canvas);
    auto direct = std::make_shared<Style>(*p.style);
    direct->cache.reset();
    if (direct->dual) {
        auto child = std::make_shared<Style>(*direct->dual);
        child->cache.reset();
        direct->dual = std::move(child);
    }
    auto uncached = s;
    uncached.style = direct;
    require(first.image.same_pixels(exercise(canvas, uncached, false).image), "tip cache changed coverage");
    if (!changed)
        visible_retry(p);
    unsigned vivid = 0, perceptual = 0;
    if (force_variants && (p.style->edge || p.style->mix)) {
        auto compared = std::make_shared<Style>(*s.style);
        s.style = compared;
        if (p.style->mix) {
            compared->color_mix = 1 - p.style->color_mix;
            auto switched = exercise(canvas, s, true);
            require(switched.image.same_pixels(exercise(canvas, s, false).image), "mix replay");
            perceptual = !switched.image.same_pixels(first.image);
            compared->color_mix = p.style->color_mix;
        }
        if (p.style->edge) {
            compared->edge_mode = 1;
            compared->vividness = 1;
            compared->edge_strength = 1;
            auto applied = exercise(canvas, s, true);
            require(applied.image.same_pixels(exercise(canvas, s, false).image), "vivid replay");
            compared->vividness = 0;
            vivid = !applied.image.same_pixels(exercise(canvas, s, false).image);
        }
    }
    auto& a = *p.style;
    std::cout << id << ",ok," << changed << ',' << a.tips.size() << ',' << bool(a.paper) << ',' << a.spray << ','
              << a.ribbon << ',' << a.dual_enabled << ',' << a.mix << ',' << a.color_mix << ',' << a.edge << ','
              << vivid << ',' << perceptual << ',' << first.ms << ',' << next.ms << '\n';
}
void pressures() {
    PressureCurve device({{{0, 0}, {.18, .43}, {.31, .52}, {.65, .90}, {1, 1}}});
    Style s;
    auto& d = s.control(Channel::Size);
    d.flags = 16;
    d.minimum = .07;
    d.pressure.points = {{0, 0},    {.05, .09}, {.15, .17}, {.18, .25}, {.24, .31},
                         {.5, .57}, {.65, .97}, {.9, .99},  {1, 1}};
    auto from = Clock::now();
    Response dynamic;
    dynamic.prepare(s, &device);
    std::cout << "prepare_ms=" << elapsed(from) << std::endl;
    auto diameter = DiameterTable::prepare(d, device);
    for (unsigned levels : {1023, 4096, 8191, 16383, 65535, 0}) {
        std::vector<float> raw;
        std::vector<double> calibrated;
        unsigned random = 7;
        for (unsigned i = 0; i < 65536; ++i) {
            random = random * 1664525u + 1013904223u;
            const auto pressure =
                float(levels ? (random >> 11) % (levels + 1) : random) / (levels ? levels : 4294967296.);
            raw.push_back(float(pressure));
            calibrated.push_back(device.map(raw.back()));
        }
        auto apply = [&](std::size_t i, unsigned method) {
            unsigned seed = 7;
            if (method == 0)
                return d.apply(1., device.map(raw[i]), .5, .5, seed);
            if (method == 1)
                return diameter->raw(raw[i]);
            if (method == 2)
                return dynamic.apply(Channel::Size, 1., {0., 0., calibrated[i]}, .5, seed);
            return d.apply(1., calibrated[i], .5, .5, seed);
        };
        for (unsigned i = 0; i < raw.size(); ++i)
            require(apply(i, 0) == apply(i, 1) && apply(i, 0) == apply(i, 2),
                    "precalculated pressure changed live size");
        double oracle = 0;
        for (unsigned method = 0; method < 4; ++method) {
            std::array<double, 5> times;
            for (auto& time : times) {
                double result = 0;
                auto start = Clock::now();
                for (unsigned rep = 0; rep < 4; ++rep)
                    for (unsigned i = 0; i < raw.size(); ++i)
                        result += apply(i, method);
                time = elapsed(start) * 1e6 / (raw.size() * 4.);
                if (!method)
                    oracle = result;
                require(result == oracle, "pressure response disagreement");
            }
            auto first = times.front();
            std::ranges::sort(times);
            std::cout << "pressure_grid=" << levels << " route=" << method << " first_ns=" << first
                      << " median_ns=" << times[2] << " max_ns=" << times.back() << '\n';
        }
    }
}
void circles(int repeats) {
    auto canvas = paper(864, 600);
    for (auto width : {16., 64., 384.}) {
        auto tip = std::make_shared<Style>(*builtins()[1].style);
        auto ink = create({"pencil", "pencil", tip}, true);
        ink.diameter = width;
        for (std::size_t i = 0; i < ink.samples.size(); ++i) {
            ink.samples[i].pressure = .72 + .26 * std::sin(.13 * i);
            ink.samples[i].x = 152. + i * 20.34;
            ink.samples[i].y = 180. + i * 7.45;
        }
        std::optional<Raster> reference;
        std::vector<double> times;
        for (int i = 0; i < repeats; ++i) {
            auto run = exercise(canvas, ink, false);
            if (reference)
                require(run.image.same_pixels(*reference), "cache changed circle geometry");
            else
                reference = run.image;
            times.push_back(run.ms);
        }
        auto first = times.front();
        std::ranges::sort(times);
        std::cout << "round size=" << width << " first=" << first << " median=" << times[times.size() / 2]
                  << " p95=" << times[std::size_t(.95 * (times.size() - 1))] << '\n';
    }
}
void large(int steps) {
    auto canvas = paper(864, 600);
    for (int mode = 0; mode < 5; ++mode) {
        auto v = std::make_shared<Style>();
        v->size = 512;
        v->thickness = .625;
        v->angle = 39;
        v->interval = .03125;
        v->spacing = 0;
        if (mode > 0) {
            auto m = std::make_shared<Mask>();
            m->width = 255;
            m->height = 180;
            for (int y = 0; y < m->height; ++y)
                for (int x = 0; x < m->width; ++x)
                    m->pixels.push_back(std::uint8_t((x * 31 + y * 137) ^ (x * y + 19)));
            v->tips = {m};
        }
        if (mode == 2 || mode == 3) {
            v->mix = true;
            v->water_mode = 0;
            v->color_mix = mode - 2;
            v->ink = .25;
            v->ink_density = .3;
            v->extension = .7;
        }
        if (mode == 4) {
            v->edge = true;
            v->edge_mode = 1;
            v->edge_radius = 2;
            v->vividness = 1;
        }
        auto test = create({"large", "large", v}, true);
        std::optional<Raster> master;
        for (int i = 0; i < steps; ++i) {
            auto out = exercise(canvas, test, false);
            if (!master)
                master = out.image;
            else
                require(master->same_pixels(out.image), "large tip changed when warm");
            std::cout << "kind=" << mode << " run=" << i << " ms=" << out.ms << std::endl;
        }
    }
}
}  // namespace
int main(int argc, char** argv) try {
    std::cout << std::fixed << std::setprecision(3);
    if (argc > 1 && std::string_view(argv[1]) == "--circles") {
        circles(21);
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--pressure") {
        pressures();
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--large") {
        large(argc > 2 ? std::stoi(argv[2]) : 5);
        return 0;
    }
    auto background = paper(172, 128);
    std::cout
        << "variant,state,changed,tips,paper,spray,ribbon,dual,mix,space,edge,vivid_changed,mix_changed,first_ms,next_ms\n";
    if (argc < 2) {
        for (auto& item : builtins())
            one(item, background, item.id, true);
        return 0;
    }
    bool failed = false;
    std::vector<fs::path> files;
    if (fs::is_directory(argv[1])) {
        for (auto& entry : fs::directory_iterator(argv[1]))
            if (entry.path().extension() == ".msgpack")
                files.push_back(entry.path());
        std::ranges::sort(files);
    } else
        files.push_back(argv[1]);
    require(!files.empty(), "empty preset directory");
    for (auto& path : files) {
        try {
            auto lib = read_library(path);
            for (auto& p : lib)
                one(p, background, path.stem().string(), true);
        } catch (const std::exception& e) {
            failed = true;
            std::cout << path.stem().string() << ",failed," << e.what() << '\n';
        }
        std::cout.flush();
    }
    return failed ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
