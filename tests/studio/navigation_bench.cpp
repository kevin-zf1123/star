// Evaluate the ordinary event, paint and presentation path on an opt-in
// developer build. No project files or saved workspace preferences are read.
#include "../../src/studio/render/exposure_gpu.hpp"
#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <numeric>
#include <cstdlib>
namespace retas::studio {
namespace {
using namespace std::chrono;
using namespace std::chrono_literals;
// Exercise the same compute kernel used by background exposure caching.
// This developer command runs on devices that cannot execute CTest binaries.
void exercise_compositor(const fs::path& file) {
    std::ofstream report(file);
    if (!report)
        throw std::runtime_error("Cannot write device compositor timing");
    report << "transparent,trial,cpu_ms,gpu_ms,accelerated,different_bytes,error\n";
    constexpr int w = 2520, h = 1680;
    std::vector<PreviewPixel> source(std::size_t(w) * h);
    for (std::size_t i = 0; i < source.size(); ++i) {
        const auto p = unsigned(i * 2654435761u);
        source[i] = {std::uint8_t(p), std::uint8_t(p >> 8), std::uint8_t(p >> 16), std::uint8_t(p >> 24)};
    }
    const ExposureLayer inputs[] = {{w, h, source}, {w, h, source}, {w, h, source}};
    ExposureMixer gpu(true), cpu(false);
    for (bool transparent : {false, true}) {
        ThumbnailRequest req{1260, 840};
        req.transparent = transparent;
        for (int i = 0; i < 3; ++i) {
            const auto start = Clock::now();
            auto baseline = cpu.mix(inputs, w, h, req, {});
            const auto mid = Clock::now();
            auto accelerated = gpu.mix(inputs, w, h, req, {});
            const auto end = Clock::now();
            std::size_t different = 0;
            if (baseline.rgba.size() != accelerated.rgba.size())
                throw std::runtime_error("Different device composite size");
            for (std::size_t j = 0; j < baseline.rgba.size(); ++j)
                different += baseline.rgba[j] != accelerated.rgba[j];
            report << transparent << ',' << i << ',' << duration<double, std::milli>(mid - start).count() << ','
                   << duration<double, std::milli>(end - mid).count() << ',' << gpu.accelerated() << ',' << different
                   << ',' << gpu.fallback() << '\n';
            report.flush();
        }
    }
}
struct Sample {
    double interval{}, scene{}, submit{}, damage{};
    std::size_t draws{}, optical{};
};
struct Runner {
    App& app;
    std::ostream& log;
    int mode = 0;
    int sample = 0;
    static constexpr int frames = 180;
    bool measuring{};
    Clock::time_point start{}, before_gpu{}, previous{};
    std::array<ui::Point, 2> contacts{};
    std::vector<Sample> data;
    void send(ui::Input phase, const std::array<ui::Point, 2>& positions) {
        for (unsigned i = 0; i < 2; ++i) {
            ui::Event event{phase, ui::Device::Touch, i + 1};
            event.position = positions[i];
            app.scene().dispatch(event);
        }
    }
    void idle(ui::Window& window) {
        if (measuring)
            return;
        app.idle();
        if (app.rebuild || app.paper.empty() || !app.requested.empty() ||
            app.prepared.size() != app.project.drawings().size())
            return;
        if (sample == 0) {
            app.set_compact(mode == 1);
            app.reset_view();
            app.layout();
            app.rebuild = false;
            auto b = window.scene().bounds(Canvas);
            const float x = b.x + b.w / 2, y = b.y + b.h / 2, r = std::min(b.w, b.h) * .15f;
            contacts = {ui::Point{x - r, y}, ui::Point{x + r, y}};
            send(ui::Input::Down, contacts);
            if (!app.liquid.navigation || !app.liquid.navigation->canvas)
                throw std::logic_error("Gesture missed the canvas");
            ++sample;
            return;
        }
        const int step = sample - 1;
        const auto center = ui::Point{(contacts[0].x + contacts[1].x) / 2, contacts[0].y};
        float t = step * 6.2831853f / frames;
        float radius = (center.x - contacts[0].x) * (1.5f + .4f * std::sin(2 * t));
        const float dx = radius * std::cos(t), dy = radius * std::sin(t);
        std::array<ui::Point, 2> now{{{center.x - dx, center.y - dy}, {center.x + dx, center.y + dy}}};
        measuring = true;
        start = Clock::now();
        send(ui::Input::Move, now);
        if (sample == frames)
            send(ui::Input::Up, now);
    }
    void presented(ui::Window& window, const ui::Frame& f) {
        if (!measuring || before_gpu < start)
            return;
        auto end = Clock::now();
        measuring = false;
        auto ms = [](auto t) { return duration<double, std::milli>(t).count(); };
        Sample m{sample > 1 ? ms(end - previous) : 0, ms(before_gpu - start), ms(end - before_gpu)};
        previous = end;
        m.draws = f.draws.size();
        for (auto r : f.damage)
            m.damage += double(r.w) * r.h / (f.viewport.w * f.viewport.h);
        for (auto& d : f.draws)
            if (d.kind == ui::Primitive::Glass)
                ++m.optical;
        data.push_back(m);
        ++sample;
        window.scene().invalidate(Canvas);
        if (sample <= frames)
            return;
        for (std::size_t i = 0; i < data.size(); ++i) {
            auto& s = data[i];
            log << mode << ',' << i << ',' << s.interval << ',' << s.scene << ',' << s.submit << ',' << s.damage << ','
                << s.draws << ',' << s.optical << '\n';
        }
        log.flush();
        data.clear();
        sample = 0;
        if (++mode == 3)
            window.close();
    }
};
}  // namespace
int benchmark_navigation(const Options& original) {
    Options opt;
    opt.worker = original.worker;
    opt.width = original.width;
    opt.height = original.height;
    App app(opt);
    ui::WindowOptions options;
    options.low_latency = true;
#ifdef RETAS_IPAD
    options.suppress_metal_hud = true;
#endif
    options.width = opt.width;
    options.height = opt.height;
#ifndef RETAS_IPAD
    options.hidden = true;
#endif
    auto output = fs::temp_directory_path() / "retas-navigation.csv";
#ifdef RETAS_IPAD
    output = Preferences::default_path().parent_path() / "retas-navigation.csv";
    fs::create_directories(output.parent_path());
#endif
    std::ofstream log(output);
    if (!log)
        throw std::runtime_error("Cannot open navigation timings");
    log << "mode,frame,interval_ms,scene_ms,submit_ms,damage,draws,glass\n";
    Runner runner{app, log};
    ui::Callbacks cb;
    cb.start = [&](auto& w) {
        app.initialize_window(w);
        app.load(example_cut());
    };
    cb.layout = [&](auto&) { app.rebuild = true; };
    cb.idle = [&](auto& w) { runner.idle(w); };
    cb.prepare_frame = [&](auto&, auto& f) {
        app.prepare_frame(f);
        runner.before_gpu = Clock::now();
    };
    cb.presented = [&](auto& w, const auto& f) {
        runner.presented(w, f);
        if (runner.mode == 3)
            exercise_compositor(output.parent_path() / "star-exposure.csv");
    };
    auto rc = ui::run(options, std::move(cb));
    std::cout << output << std::endl;
    return rc;
}
}  // namespace retas::studio
