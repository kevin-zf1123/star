#include "../../src/tools/warp_stroke.hpp"
#include "../../src/studio/render/warp_gpu.hpp"
#include "../../src/studio/render/exposure_gpu.hpp"
#include "retas/studio/motion.hpp"
#include <future>
#include "support.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <random>

using namespace retas;
using namespace retas::studio;
namespace {
struct Display {
    Display() {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
            throw std::runtime_error(SDL_GetError());
    }
    ~Display() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }
};
void verify(ExposureMixer& compute, std::span<const ExposureLayer> input, int w, int h, ThumbnailRequest limit) {
    auto image = compute.mix(input, w, h, limit, {});
    if (!compute.accelerated())
        throw std::runtime_error("GPU not used: " + compute.fallback());
    auto expected = ExposureMixer(false).mix(input, w, h, limit, {});
    require(image.width == expected.width && image.height == expected.height, "GPU exposure shape");
    if (image.rgba != expected.rgba) {
        auto index =
            std::mismatch(expected.rgba.begin(), expected.rgba.end(), image.rgba.begin()).first - expected.rgba.begin();
        throw std::runtime_error("GPU difference at byte " + std::to_string(index) + " CPU " +
                                 std::to_string(expected.rgba[index]) + " GPU " + std::to_string(image.rgba[index]));
    }
}
void cut(const fs::path& worker, const fs::path& file, std::size_t first, std::size_t last) {
    Display display;
    require(first >= 1 && last >= first, "one-based frame range");
    auto p = Project::open(file);
    require(p.sheet() != nullptr, "cut has no timing sheet");
    std::vector<MotionTrack> tracks;
    auto bank = ScoreBank::Derived;
    for (std::size_t i = 0; i < layers(p.sheet()->data(), bank).size(); ++i)
        tracks.emplace_back(bank, i);
    auto render = [&](bool gpu, bool alpha) {
        auto plan = MotionPlan::capture(p, tracks, first - 1, last - 1);
        plan.accelerate = gpu;
        std::atomic_size_t ready{};
        ThumbnailRequest size{960, 540, true};
        size.transparent = alpha;
        auto start = std::chrono::steady_clock::now();
        auto task = std::async(std::launch::async, [&] { return std::move(plan).render(worker, 2, size, {}, ready); });
        auto result = task.get();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::cout << (gpu ? "GPU " : "CPU ") << first << "-" << last << " frames=" << result.frames.size()
                  << " exposures=" << ready.load() << " compute=" << result.gpu_exposures << " alpha=" << alpha
                  << " ms=" << ms << " " << result.compute_fallback << std::endl;
        require(ready == result.unique.size() && result.images.size() == ready, "incomplete exposure batch");
        if (gpu)
            require(result.gpu_exposures ==
                        std::ranges::count_if(result.unique, [](auto& item) { return !item.drawings.empty(); }),
                    "GPU was bypassed for a nonempty exposure");
        return result;
    };
    for (bool alpha : {false, true}) {
        auto cpu = render(false, alpha), gpu = render(true, alpha);
        require(cpu.frames == gpu.frames && cpu.unique == gpu.unique, "timing changed");
        for (std::size_t i = 0; i < cpu.images.size(); ++i)
            require(cpu.images[i].rgba == gpu.images[i].rgba, "real cut composite mismatch");
    }
}
void warp_test() {
    if (!WarpSampler::available())
        return;
    WarpSampler device(true), cpu(false);
    std::mt19937 engine(893);
    for (auto [w, h] : {std::pair{1, 1}, std::pair{271, 133}, std::pair{5, 19}}) {
        std::vector<std::uint32_t> colors(std::size_t(w) * h);
        for (auto& c : colors)
            c = engine();
        colors.at(0) = 0x00228844u;
        if (w > 1) {
            colors[1] = 0xff0000ff;
            colors[2] = 0x00ff0000;
        }
        std::vector<SamplePoint> uv{{-8, -513}, {384, 0}, {-1, 0}, {(w - 1) * 256, (h - 1) * 256}};
        for (int i = 0; i < 65536; ++i)
            uv.push_back({int(engine() % w) * 256 + (i & 255), int(engine() % h) * 256 + (i >> 8)});
        std::vector<std::uint32_t> expected(uv.size()), result(uv.size());
        cpu.sample(colors, w, h, uv, expected);
        device.sample(colors, w, h, uv, result);
        if (!device.accelerated())
            throw std::runtime_error("GPU warp fallback " + device.fallback());
        require(result == expected && result[0] == colors[0] && (w == 1 || result[1] == 0x800000ff),
                "GPU interpolation mismatch or transparent RGB leaked into half-alpha edge");
    }
    std::cout << "Warp device " << device.device() << std::endl;
    auto cut = Project::create(370, 258, 200, 1, false);
    auto& base = *cut.active().document;
    auto& pixel = *base.data.active_plane()->raster;
    for (int y = 0; y < pixel.height; ++y)
        for (int x = 0; x < pixel.width; ++x)
            pixel.set_pixel(x, y, Pixel::rgba8(engine() & 255, engine() & 255, engine() & 255, engine() & 255));
    for (auto& item : recipes())
        if (item.tool == Tool::Liquify) {
            StrokeOptions opt;
            opt.tool = item.tool;
            opt.process = ProcessSettings::from(item);
            opt.process.diameter = 241;
            const VectorBrushStrokeSample start{{105, 104}, 1}, end{{275, 177}, .29};
            WarpStroke a(base, opt, start);
            opt.process.gpu = false;
            WarpStroke b(base, opt, start);
            a.append(end);
            b.append(end);
            (void)a.flush(true);
            (void)b.flush(true);
            require(a.accelerated(), "liquify did not exercise GPU path");
            require(a.data().active_plane()->raster->same_pixels(*b.data().active_plane()->raster),
                    "GPU changed stroke pixels");
        }
    std::cout << "Warp GPU matched all subpixel pairs, transparent edges, single pixel and resized crops\n";
}
void tests(bool timing) {
    Display display;
    warp_test();
    ExposureMixer gpu(true);
    std::vector<PreviewPixel> all(65536);
    for (unsigned i = 0; i < all.size(); ++i)
        all[i] = {std::uint8_t(i), std::uint8_t(255 - i), std::uint8_t(i * 7), std::uint8_t(i >> 8)};
    std::vector<ExposureLayer> inputs{{256, 256, all}};
    verify(gpu, inputs, 256, 256, {256, 256});
    std::mt19937 rng(42);
    auto pixels = [&](int w, int h) {
        std::vector<PreviewPixel> out(std::size_t(w) * h);
        for (auto& p : out)
            p = {std::uint8_t(rng()), std::uint8_t(rng()), std::uint8_t(rng()), std::uint8_t(rng())};
        return out;
    };
    auto a = pixels(577, 791), b = pixels(518, 519), c = pixels(601, 680);
    inputs.push_back({577, 791, a});
    inputs.push_back({518, 519, b});
    inputs.push_back({601, 680, c});
    for (bool alpha : {false, true}) {
        for (auto size : {std::pair{613, 802}, {307, 177}, {159, 143}, {9, 12}}) {
            ThumbnailRequest req{size.first, size.second};
            req.transparent = alpha;
            verify(gpu, inputs, 613, 802, req);
        }
        std::reverse(inputs.begin(), inputs.end());
    }
    // Key drawings overlap, so multiplying each separately gives a different
    // pixel from multiplying the completed key stack over the animation.
    const std::array<PreviewPixel, 1> animation{{{128, 210, 255, 255}}};
    const std::array<PreviewPixel, 1> top{{{255, 100, 51, 255}}};
    const std::array<PreviewPixel, 1> hidden{{{0, 255, 0, 255}}};
    const ExposureStyle keys{ScoreBank::Primary};
    const ExposureStyle ib{ScoreBank::Derived};
    const ExposureLayer combined[]{{1, 1, animation, ib}, {1, 1, top, keys}, {1, 1, hidden, keys}};
    auto result = gpu.mix(combined, 1, 1, {1, 1}, {});
    require(gpu.accelerated() && result.rgba == Bytes{128, 82, 51, 255}, "key stack must multiply once");
    ReferenceView live;
    live.track = ib;
    ReferenceView first{1, 1, top}, last{1, 1, hidden};
    first.track = last.track = keys;
    std::array<ReferenceView, 3> canvas{live, first, last};
    auto pixels_live = animation;
    layer_references(pixels_live, {0, 0, 1, 1}, canvas);
    require(pixels_live.front() == PreviewPixel{128, 82, 51, 255}, "canvas key stack order");
    auto styled = inputs;
    styled[0].track = ExposureStyle{ScoreBank::Primary, 38, PreviewReferenceMode::Monotone, 0x24b5c7};
    styled[1].track = ExposureStyle{ScoreBank::Derived, 85, PreviewReferenceMode::Halftone, 0x436d08};
    styled[2].track = ExposureStyle{ScoreBank::Primary, 67};
    styled[3].track = ExposureStyle{ScoreBank::Derived, 100};
    for (bool alpha : {false, true}) {
        ThumbnailRequest config{307, 177};
        config.transparent = alpha;
        verify(gpu, styled, 613, 802, config);
        std::reverse(styled.begin(), styled.end());
    }
    std::stop_source cancel;
    cancel.request_stop();
    refused([&] { gpu.mix(inputs, 613, 802, {99, 42}, cancel.get_token()); }, "cancelled timeline published pixels");
    refused([&] { gpu.mix(inputs, 256, 256, {99, 42}, {}); }, "oversized source");
    if (timing) {
        auto wide = pixels(2520, 1680);
        inputs = {{2520, 1680, wide}, {2520, 1680, wide}, {2520, 1680, wide}};
        verify(gpu, inputs, 2520, 1680, {1260, 840});
        ExposureMixer cpu(false);
        using Clock = std::chrono::steady_clock;
        for (int i = 0; i < 4; ++i)
            for (auto* renderer : {&cpu, &gpu}) {
                auto start = Clock::now();
                auto rendered = renderer->mix(inputs, 2520, 1680, {1260, 840}, {});
                std::cout << (renderer->accelerated() ? "GPU " : "CPU ")
                          << std::chrono::duration<double, std::milli>(Clock::now() - start).count() << " ms\n";
            }
    }
    std::cout << "Motion compute matches the CPU compositor, source order and both reduction modes\n";
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc == 5)
            cut(argv[1], argv[2], std::stoul(argv[3]), std::stoul(argv[4]));
        else
            tests(argc > 1);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
