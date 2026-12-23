// Opt-in, on-device measurement with production brush, layout, event and GPU paths.
// The producer is independent of the UI clock. Every queued point is charged
// to the first ink submission covering it, including down, release and batches.
#include "app.hpp"
#include "support.hpp"
#include "retas/layer_plane.hpp"
#include "retas/retas_resources.hpp"
#include "retas/stylos_vector_layer.hpp"
#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <mutex>
#include <numbers>
#include <thread>

namespace retas::studio {
namespace {
using namespace std::chrono_literals;
using Time = Clock::time_point;
double ms(Clock::duration d) {
    return std::chrono::duration<double, std::milli>(d).count();
}
struct InkTimingMark {
    unsigned count;
    Time start, encoded, submitted, packet;
    double work, delivery;
    std::size_t tiles, draws;
};
struct Trace {
    std::mutex guard;
    std::vector<InkTimingMark> records;
    std::atomic<unsigned> complete{};
    std::vector<Time> input;
    std::atomic<int> sent{};
    explicit Trace(unsigned count) : input(count) { records.reserve(count); }
    void record(InkTimingMark m) {
        m.submitted = Clock::now();
        std::lock_guard lock(guard);
        if (m.count <= complete.load())
            return;
        records.push_back(m);
        complete.store(m.count);
    }
    void output(std::ostream& out, unsigned run, const std::string& layer, unsigned tool) {
        std::lock_guard lock(guard);
        unsigned i = 0;
        std::vector<double> timings;
        for (const auto& mark : records) {
            while (i < mark.count) {
                const auto at = input.at(i);
                const auto age = ms(mark.submitted - at);
                require(age >= 0, "unmatched pen event");
                timings.push_back(age);
                out << run << ',' << layer << ',' << tool << ',' << i << ',' << mark.count - 1 << ',' << age << ','
                    << ms(mark.start - at) << ',' << ms(mark.encoded - mark.start) << ','
                    << ms(mark.submitted - mark.encoded) << ',' << mark.work << ',' << mark.delivery << ','
                    << mark.tiles << ',' << mark.draws << ',' << ms(at - input.front()) << ',' << ms(mark.packet - at)
                    << ',' << ms(mark.start - mark.packet) - mark.delivery << '\n';
                ++i;
            }
        }
        out.flush();
        require(out.good() && timings.size() == input.size(), "incomplete pen timing report");
        std::sort(timings.begin(), timings.end());
        auto p = [&](unsigned n) { return timings.at((timings.size() * n + 99) / 100 - 1); };
        std::cerr << "INK run=" << run << " layer=" << layer << " tool=" << tool << " samples=" << i
                  << " frames=" << records.size() << " median=" << p(50) << " p95=" << p(95)
                  << " ratio=" << p(95) / p(50) << " max=" << p(100) << std::endl;
    }
};

void choose_layer(App& app, std::string_view mode) {
    require(mode == "vec" || mode == "rgb" || mode == "draw" || mode == "fix", "invalid layer type");
    auto& doc = *app.project.active().document;
    auto& d = doc.data;
    const auto family = mode == "vec"    ? 0x22100000u
                        : mode == "rgb"  ? 0x10000100u
                        : mode == "draw" ? 0x12000200u
                                         : 0x14002000u;
    const auto plane = mode == "vec" ? 0x21210001u : mode == "rgb" ? 0x10000001u : 0x11210001u;
    auto pick = [&] {
        for (std::size_t i = d.layers.size(); i-- > 0;) {
            const auto& l = d.layers[i];
            if (l.family != family || l.common.flags[0] || !l.common.flags[1])
                continue;
            for (std::size_t j = l.planes.size(); j-- > 0;)
                if (l.planes[j].family == plane && l.planes[j].common.flags[1] && !l.planes[j].common.flags[0]) {
                    app.select_art_plane(i, j);
                    return true;
                }
        }
        return false;
    };
    if (!pick()) {
        auto layer = mode == "rgb" ? make_layer(d.base, {})
                                   : make_stylos_vector_drawing_layer(d.base, default_application_preferences());
        if (mode == "draw" || mode == "fix") {
            layer.family = family;
            layer.specific.clear();
            layer.common.depth = 1;
            for (auto& part : layer.planes) {
                const bool main = part.family == 0x21210001;
                part = make_plane(layer, main ? 0x11210001 : 0x11220001, part.common.name, part.common.color);
                part.common.flags[2] = main;
            }
            if (mode == "fix") {
                layer.common.flags[4] = 1;
                layer.common.opacity = 50;
                layer.common.color = 0xffffffffffffcb20ull;
            }
        }
        doc.insert_layer(d.layers.size(), std::move(layer), "Replay layer");
        require(pick(), "missing benchmark layer");
    }
    if (mode == "draw" || mode == "fix") {
        auto* p = d.active_plane();
        require(p && p->raster && p->raster->depth == 1 && p->raster->width == d.base.width() * 8 &&
                    p->raster->height == d.base.height() * 8,
                "expected a real 8x one-bit line plane");
    }
}
std::jthread replay(ui::Window& window, std::shared_ptr<Trace> trace, unsigned rate) {
    const auto area = window.scene().bounds(Canvas);
    require(area.w > 64 && area.h > 64, "canvas too small");
    int total{};
    auto** windows = SDL_GetWindows(&total);
    require(total == 1, "choose an attached workspace for the benchmark");
    auto id = SDL_GetWindowID(windows[0]);
    int w{}, h{};
    SDL_GetWindowSize(windows[0], &w, &h);
    SDL_free(windows);
    const auto view = window.scene().viewport();
    const auto sx = w / view.w, sy = h / view.h;
    std::cerr << "INK view=" << view.w << 'x' << view.h << " scale=" << window.scale() << " canvas=" << area.w << 'x'
              << area.h << " driver=" << window.driver() << " vsync=" << window.vsync() << " hz=" << rate << std::endl;
    return std::jthread([=](std::stop_token stop) {
        const auto base = SDL_GetTicksNS() + 30000000;
        for (unsigned n = 0; n < trace->input.size() && !stop.stop_requested(); ++n) {
            const bool up = n + 1 == trace->input.size();
            const double t = n / double(trace->input.size() - 1);
            const double phase = 10 * std::numbers::pi * t;
            const float x = float((area.x + area.w * (.16 + .68 * t)) * sx);
            const float y = float((area.y + area.h * (.5 + .207 * std::sin(phase) + .027 * std::sin(3 * phase))) * sy);
            const auto due = base + Uint64(n * (1.e9 / rate));
            const auto now = SDL_GetTicksNS();
            if (due > now)
                SDL_DelayPrecise(due - now);
            SDL_Event events[2]{};
            const auto time = SDL_GetTicksNS();
            auto set = [&](auto& e) {
                e.timestamp = time;
                e.windowID = id;
                e.which = 802;
                e.x = x;
                e.y = y;
                e.pen_state = up ? 0 : SDL_PEN_INPUT_DOWN;
            };
            if (!n || up) {
                auto& e = events[0].ptouch;
                e.type = up ? SDL_EVENT_PEN_UP : SDL_EVENT_PEN_DOWN;
                set(e);
                e.down = !up;
            } else {
                events[0].pmotion.type = SDL_EVENT_PEN_MOTION;
                set(events[0].pmotion);
            }
            auto& axis = events[1].paxis;
            set(axis);
            axis.type = SDL_EVENT_PEN_AXIS;
            axis.axis = SDL_PEN_AXIS_PRESSURE;
            axis.value = float(.58 + .31 * std::sin(phase));
            trace->input[n] = Clock::now();
            trace->sent.store(int(n + 1));
            if (SDL_PeepEvents(events, 2, SDL_ADDEVENT, 0, 0) != 2) {
                trace->sent.store(-1);
                return;
            }
        }
    });
}
}  // namespace
int benchmark_pen(Options options, fs::path folder) {
#ifdef RETAS_IPAD
    if (folder.is_relative())
        folder = fs::temp_directory_path() / folder;
#endif
    folder = fs::absolute(folder);
    std::ifstream manifest(folder / "pen.json");
    const auto spec = nlohmann::json::parse(manifest);
    auto local = [&](const char* name) {
        auto path = path_of(spec.at(name).get<std::string>());
        require(path.has_filename() && !path.has_parent_path() && path != ".." && path != ".", "invalid fixture file");
        return folder / path;
    };
    const auto report = local("result");
    require(!fs::exists(report), "use a new result file");
    std::ofstream out(report);
    require(out.good(), "cannot open timing file");
    out << "run,layer,tool,n,frame,elapsed,input,encode,gpu,work,seen,tiles,draws,received_ms,dispatch,ready_to_paint\n";
    auto layers = spec.at("layers").get<std::vector<std::string>>();
    auto presets = spec.at("presets").get<std::vector<std::string>>();
    auto name = spec.at("drawing").get<std::string>();
    const auto count = spec.value("count", 641u), rate = spec.value("rate", 200u);
    const auto zoom = spec.value("zoom", 2.3);
    require(!layers.empty() && !presets.empty() && rate >= 10 && rate <= 1000 && count >= 5 && count <= 50000 &&
                zoom >= .01 && zoom <= 100,
            "invalid benchmark parameters");
    Temporary tmp;
    options.settings = tmp.path / "bench.json";
    options.project = local("project");
    options.brushes = local("brushes");
    options.input = local("input");
    options.capture.clear();
    App app(std::move(options));
    app.preferences_.autosave_seconds = 0;
    app.preferences_.reopen = false;
    ui::WindowOptions w;
    w.width = spec.value("width", 1920);
    w.height = spec.value("height", 1080);
    w.low_latency = true;
    w.vsync = !app.opts.no_vsync;
#ifdef RETAS_IPAD
    w.suppress_metal_hud = true;
#else
    w.client_frame = true;
#endif
    w.title = "STAR · Ink latency";
    unsigned run = 0;
    Time start{}, ready{};
    bool loaded = false, warm = false;
    std::shared_ptr<Trace> trace;
    std::jthread producer;
    ui::Callbacks cb;
    cb.start = [&](ui::Window& win) {
        app.initialize_window(win);
#ifdef RETAS_IPAD
        // As with a movie preview, keep this foreground run visible until
        // the last measurement. This leaves the system timeout unchanged.
        SDL_DisableScreenSaver();
#endif
#ifdef _WIN32
        // On a noninteractive Windows desktop the default work area may be
        // smaller than the requested test surface. Report the actual size.
        int n{};
        auto windows = SDL_GetWindows(&n);
        if (n == 1)
            SDL_SetWindowSize(windows[0], w.width, w.height);
        SDL_free(windows);
#endif
    };
    cb.layout = [&](auto&) { app.rebuild = true; };
    cb.idle = [&](ui::Window& win) {
        const auto tool = run % presets.size();
        const auto& layer = layers.at(run / presets.size());
        if (!loaded) {
            start = Clock::now();
            app.load(Project::open(app.opts.project, app.opts.open));
            auto& project = app.project;
            auto drawings = project.drawings();
            auto found =
                std::ranges::find_if(drawings, [&](const auto& d) { return ascii_lower(d.name) == ascii_lower(name); });
            require(found != drawings.end(), "missing replay drawing");
            app.activate(found->id);
            app.set_canvas_antialias(1);
            choose_layer(app, layer);
            app.mode_change(Mode::Stylos);
            app.zoom = zoom;
            app.refresh();
            loaded = true;
        }
        app.idle();
        if (Clock::now() - start > 60s + std::chrono::seconds(count / rate))
            throw std::runtime_error("timed out waiting for ink or display, run " + std::to_string(run));
        if (trace) {
            require(trace->sent.load() >= 0, "input queue rejected a point");
            if (trace->complete.load() < count)
                return;
            producer.join();
            require(!app.gesture && app.project.active().document->can_undo() && app.submitted_packets == count &&
                        app.computed_packets == count && trace->sent.load() == int(count),
                    "incomplete stroke");
            trace->output(out, run, layer, unsigned(tool + 1));
            trace.reset();
            loaded = warm = false;
            if (++run == presets.size() * layers.size()) {
#ifdef RETAS_IPAD
                SDL_EnableScreenSaver();
#endif
                win.close();
            }
            return;
        }
        if (!app.brush_book.ready || app.rebuild || app.paper.empty() || !app.requested.empty() ||
            !app.cache.at(app.project.active_id()).picture)
            return;
        if (!warm) {
            const auto& id = presets.at(tool);
            const auto* slot = app.keys.slot(id);
            require(slot && app.supports(*slot), "unavailable pen");
            app.choose_tool(slot->tool, id);
            require(app.keys.current(slot->tool) == id && app.options.tool == slot->tool, "wrong active preset");
            std::cerr << "INK run=" << run << " name=" << slot->title << " px="
                      << app.brush_width(slot->tool, app.paper.w / app.project.active().document->data.base.width())
                      << " refs=" << app.references().size() << std::endl;
            warm = true;
            ready = Clock::now();
            return;
        }
        if (Clock::now() - ready < 350ms)
            return;
        trace = std::make_shared<Trace>(count);
        producer = replay(win, trace, rate);
    };
    cb.prepare_frame = [&](auto&, ui::Frame& frame) {
        auto entered = Clock::now();
        app.prepare_frame(frame);
        if (!trace || !app.submitted_ink || app.submitted_ink->packet == Time{} || !app.computed_packets ||
            app.computed_packets <= trace->complete.load())
            return;
        InkTimingMark m{unsigned(app.computed_packets),
                        entered,
                        Clock::now(),
                        {},
                        app.submitted_ink->packet,
                        app.stamp_ms,
                        app.inbox_ms,
                        app.stamp_tiles,
                        frame.draws.size()};
        frame.on_submit = [t = trace, m] { t->record(m); };
    };
    cb.presented = [&](auto&, const auto&) { app.frame_presented(); };
    int result = ui::run(w, std::move(cb));
    return result || run != presets.size() * layers.size();
}
}  // namespace retas::studio
