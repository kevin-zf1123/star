// Developer-only workload for pen down, movement, release and an immediate
// tool switch. The timestamps describe the input trace, not the hardware.
#include "app.hpp"
#include <cmath>
#include <iostream>
#include <numbers>

namespace retas::studio {
namespace {
double ms(Clock::duration d) {
    return std::chrono::duration<double, std::milli>(d).count();
}
std::optional<std::pair<std::size_t, std::size_t>> drawing_line(const Drawing& item) {
    if (item.reference_only || !item.document || !item.document->data.dga)
        return {};
    const auto& d = item.document->data;
    for (std::size_t i = 0; i < d.layers.size(); ++i) {
        const auto& layer = d.layers[i];
        if (!layer.common.flags[1] || layer.common.flags[0])
            continue;
        for (std::size_t j = 0; j < layer.planes.size(); ++j) {
            const auto& plane = layer.planes[j];
            if (plane.family == 0x21210001u && plane.common.flags[1] && !plane.common.flags[0])
                return std::pair{i, j};
        }
    }
    return {};
}
void find_start_exposure(App& app) {
    // A production sheet can open on a hold without an earlier exposure.
    // Only the replay chooses a drawable cell, never the normal project loader.
    if (app.project.editable() && drawing_line(app.project.active()))
        return;
    if (auto sheet = app.project.sheet()) {
        const auto other = app.bank == ScoreBank::Derived ? ScoreBank::Primary : ScoreBank::Derived;
        for (auto bank : {app.bank, other}) {
            const auto& rows = layers(sheet->data(), bank);
            for (std::size_t i = 0; i < rows.size(); ++i) {
                auto track = (app.track + i) % rows.size();
                const auto& cells = rows[track].cells;
                for (std::size_t f = 0; f < cells.size(); ++f) {
                    if (!(cells[f].marker & 1))
                        continue;
                    auto id = app.project.resolve(bank, track, f);
                    if (!id || !drawing_line(app.project.drawing(*id)))
                        continue;
                    app.bank = bank;
                    app.track = track;
                    app.seek(f);
                    return;
                }
            }
        }
    }
    throw std::logic_error("An exposed, unlocked DGA drawing line is required");
}
void select_pen(App& app) {
    auto target = drawing_line(app.project.active());
    if (!target)
        throw std::logic_error("No editable drawing line in this exposure");
    app.project.select_plane(target->first, target->second);
    app.mode_change(Mode::Stylos);
    app.select_tool(Tool::Pen);
}
struct InkRunner {
    App& app;
    Clock::time_point start, dispatch_end, idle_end, color_start, gpu, last;
    std::size_t draws{}, images{};
    int step{}, round{};
    bool active{}, ready{}, waiting{};
    static constexpr int frames = 60;
    void send(ui::Input type, int i) {
        const double t = double(i) / (frames * 2);
        const double x = .16 + .68 * t;
        const double y = .5 + (round == 0 ? .05 : .24) * std::sin(t * std::numbers::pi * 2);
        ui::Event e{type, ui::Device::Pen, 10};
        e.pressure = .55 + .35 * std::sin(t * std::numbers::pi * 3);
        e.time_ns = 1000000000ULL + round * 1000000000ULL + i * 4000000ULL;
        e.position = {float(app.paper.x + app.paper.w * x), float(app.paper.y + app.paper.h * y)};
        e.button = 1;
        e.buttons = type == ui::Input::Up ? 0 : 1;
        app.scene().dispatch(e);
    }
    void idle() {
        if (!ready) {
            app.idle();
            if (app.rebuild || app.paper.empty() || !app.requested.empty() ||
                !app.cache.contains(app.project.active_id()))
                return;
            select_pen(app);
            ready = true;
            return;
        }
        if (waiting) {
            app.idle();
            const auto target = step == frames + 1 ? 2 * frames + 2 : step * 2 + 1;
            if (!app.gesture && step != frames + 1)
                throw std::runtime_error(app.status);
            if (app.computed_packets < std::size_t(target)) {
                if (!app.gesture)
                    throw std::logic_error("Stroke missed: " + app.status);
                return;
            }
            waiting = false;
            active = true;
            if (step == frames + 1 && (!app.project.active().document->can_undo() || app.options.tool != Tool::Eraser))
                throw std::logic_error("Missed stroke or immediate switch: " + app.status);
            idle_end = Clock::now();
            if (!app.scene().dirty())
                app.scene().invalidate(Canvas);
            return;
        }
        if (!step && (app.rebuild || !app.requested.empty())) {
            app.idle();
            return;
        }
        if (active)
            return;
        waiting = true;
        start = Clock::now();
        if (!step) {
            send(ui::Input::Down, 0);
            if (!app.gesture)
                throw std::logic_error("Missed pen down: " + app.status);
        } else if (step == frames + 1) {
            send(ui::Input::Up, frames * 2);
            if (!app.releasing())
                throw std::logic_error("Stroke missing on release");
            app.deferred.emplace_back([this] { app.select_tool(Tool::Eraser); });
        } else {
            send(ui::Input::Move, step * 2 - 1);
            send(ui::Input::Move, step * 2);
        }
        dispatch_end = Clock::now();
        idle();
    }
    void presented(ui::Window& w) {
        // A presentation submitted before this packet can complete after
        // the worker publishes it. Wait for the corresponding new frame.
        if (!active || gpu < idle_end)
            return;
        auto end = Clock::now();
        active = false;
        std::cout << round << ',' << step << ',' << (step ? ms(end - last) : 0) << ',' << ms(dispatch_end - start)
                  << ',' << ms(idle_end - dispatch_end) << ',' << ms(gpu - idle_end) << ',' << ms(end - gpu) << ','
                  << app.patch_rect.width << ',' << app.patch_rect.height << ',' << app.stamp_ms << ',' << app.inbox_ms
                  << ',' << app.fixed_spans << ',' << app.moving_spans << ',' << app.stamp_tiles << ','
                  << ms(gpu - color_start) << ',' << draws << ',' << images << '\n';
        last = end;
        if (++step <= frames + 1)
            return;
        std::cout.flush();
        if (++round == 2)
            w.close();
        else {
            if (app.command(RETAS_UNDO) != RETAS_OK)
                throw std::logic_error("Undo failed");
            app.select_tool(Tool::Pen);
            step = 0;
        }
    }
};
// Wall-clock packet replay. The producer follows the input clock instead
// of waiting for the preceding frame, so delayed presentation cannot slow
// down the requested pen trace. The application only edits a private copy.
struct StreamRunner {
    App& app;
    static constexpr auto period = std::chrono::milliseconds(4);
    static constexpr std::size_t strokes = 500;
    bool initialized{}, started{};
    Clock::time_point origin{};
    std::size_t sent{}, snapshot{}, displayed{}, frames{};
    double queue{}, work{}, age{};
    void idle() {
        app.idle();
        if (!started) {
            if (app.rebuild || app.paper.empty() || !app.requested.empty() ||
                !app.cache.contains(app.project.active_id()))
                return;
            if (!initialized) {
                select_pen(app);
                initialized = true;
                return;
            }
            started = true;
            origin = Clock::now();
        }
        if (sent == strokes + 1)
            return;
        const auto now = Clock::now();
        while (sent <= strokes && now >= origin + period * int(sent)) {
            const auto t = double(sent) / strokes;
            const auto type = sent == 0 ? ui::Input::Down : sent == strokes ? ui::Input::Up : ui::Input::Move;
            ui::Event e{type, ui::Device::Pen, 10};
            e.pressure = .62 + .31 * std::sin(10 * std::numbers::pi * t);
            e.time_ns = 1'000'000'000ull + sent * 4'000'000ull;
            e.position = {float(app.paper.x + app.paper.w * (.12 + .76 * t)),
                          float(app.paper.y + app.paper.h * (.5 + .27 * std::sin(10 * std::numbers::pi * t)))};
            e.button = 1;
            e.buttons = type == ui::Input::Up ? 0 : 1;
            app.scene().dispatch(e);
            ++sent;
        }
        if (!app.gesture)
            throw std::logic_error("Missed scheduled input: " + app.status);
        if (sent == strokes + 1)
            app.deferred.emplace_back([this] { app.select_tool(Tool::Eraser); });
    }
    void prepare(ui::Frame& frame) {
        app.prepare_frame(frame);
        snapshot = app.computed_packets;
        if (!snapshot)
            return;
        age = ms(Clock::now() - (origin + period * int(snapshot - 1)));
        queue = app.inbox_ms;
        work = app.stamp_ms;
    }
    void presented(ui::Window& w) {
        if (!started || !snapshot || displayed == snapshot)
            return;
        displayed = snapshot;
        auto elapsed = ms(Clock::now() - origin);
        std::cout << ++frames << ',' << snapshot << ',' << elapsed << ',' << age << ',' << elapsed - 4 * (snapshot - 1)
                  << ',' << w.drawable_wait_ms() << ',' << queue << ',' << work << '\n';
        if (displayed == strokes + 1) {
            if (!app.project.active().document->can_undo() || app.options.tool != Tool::Eraser)
                throw std::logic_error("Stroke history or immediate tool switch was lost");
            w.close();
        }
    }
};
}  // namespace
int benchmark_ink(Options opt, bool stream) {
    opt.settings.clear();
    opt.capture.clear();
    App app(std::move(opt));
    app.preferences_.autosave_seconds = 0;
    app.preferences_.reopen = false;
    ui::WindowOptions options;
    options.low_latency = true;
#ifdef RETAS_IPAD
    options.suppress_metal_hud = true;
#endif
    options.width = app.opts.width;
    options.height = app.opts.height;
    options.vsync = !app.opts.no_vsync;
#ifndef RETAS_IPAD
    options.hidden = !stream;
#endif
    if (stream)
        std::cout << "frame,packets,elapsed_ms,age_encode_ms,age_present_ms,drawable_ms,delivery_ms,work_ms\n";
    else
        std::cout << "trace,frame,interval_ms,dispatch_ms,edit_ms,scene_ms,submit_ms,width,height,worker_ms,to_ui_ms,"
                     "fixed,moving,tiles,color_ms,draws,images\n";
    StreamRunner live{app};
    InkRunner runner{app};
    ui::Callbacks cb;
    cb.start = [&](auto& w) {
        app.initialize_window(w);
        app.load(app.opts.project.empty() ? example_cut() : Project::open(app.opts.project, app.opts.open));
        find_start_exposure(app);
    };
    cb.layout = [&](auto&) { app.rebuild = true; };
    cb.idle = [&](auto&) { runner.idle(); };
    cb.prepare_frame = [&](auto&, auto& f) {
        runner.draws = f.draws.size();
        runner.images = 0;
        for (auto& draw : f.draws)
            runner.images += bool(draw.image);
        runner.color_start = Clock::now();
        app.prepare_frame(f);
        runner.gpu = Clock::now();
    };
    cb.presented = [&](auto& w, const auto&) { runner.presented(w); };
    if (stream) {
        cb.idle = [&](auto&) { live.idle(); };
        cb.prepare_frame = [&](auto&, auto& f) { live.prepare(f); };
        cb.presented = [&](auto& w, const auto&) { live.presented(w); };
    }
    return ui::run(options, std::move(cb));
}
}  // namespace retas::studio
