#include "app.hpp"
#include "../../vector/edit/vector_joint_fit.hpp"
#include "../../vector/edit/vector_joint_line.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "../../tools/vector/drawing_index.hpp"
#include "retas/vector_eraser_stroke.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace retas::studio {
namespace {
using namespace std::chrono_literals;
using ui::Id;
using ui::Point;
using Box = ui::Rect;
constexpr Id irGraph = 39101, irPad = 39102, irKnee = 39103, irRate = 39104;

struct JoinSource {
    std::shared_ptr<Document> original;
    std::shared_ptr<const drawing_edit::Index> spatial;
    std::vector<std::size_t> planes;

    JoinSource(const Document& doc, std::shared_ptr<const drawing_edit::Index> index) : spatial(std::move(index)) {
        DocumentData snapshot;
        snapshot.dga = doc.data.dga;
        snapshot.base = doc.data.base;
        snapshot.layers.push_back(doc.data.layers.at(doc.data.current_layer));
        snapshot.current_layer = 0;
        original = std::make_shared<Document>(std::move(snapshot));
        original->region_selection = doc.region_selection;
        original->application_vector_selection_flags = doc.application_vector_selection_flags;
        original->vector_indication_active = doc.vector_indication_active;
        original->publish_attached_temporary_layers(doc.attached_temporary_layers());
        planes = stylos_vector_eraser_targets(original->data);
    }

    vector_joint_detail::JoinPreview highlight(const StrokeOptions& edit, std::stop_token stop) {
        vector_joint_detail::JoinPreview preview;
        auto& layer = original->data.layers.front();
        const auto area = edit.range_bounds;
        if (area.width <= 0 || area.height <= 0 || stop.stop_requested())
            return {};
        if (!spatial && layer.common.resolution == original->data.base.dpi && drawing_edit::Index::supported(layer))
            spatial = std::make_shared<const drawing_edit::Index>(layer);
        auto* target = original.get();
        std::optional<drawing_edit::Workspace> nearby;
        if (spatial) {
            const auto& joint = edit.joint;
            const double gap = edit.physical_width ? joint.gap_mm * layer.common.resolution / 25.4 : joint.gap_px;
            if (!(gap >= 0 && gap <= 4096))
                return {};
            auto lines = spatial->region(drawing_edit::grid(area, 1 + int(std::ceil(gap))));
            std::erase_if(lines,
                          [&](int id) { return std::ranges::find(planes, spatial->at(id).plane) == planes.end(); });
            if (lines.empty() || stop.stop_requested())
                return {};
            nearby = spatial->extract(*original, std::move(lines));
            target = nearby->doc.get();
            if (!joint.allow_different)
                for (auto p : planes)
                    target->data.layers.front().planes.at(p).ink = layer.planes.at(p).ink;
        }
        std::optional<BinaryMask> contour;
        if (edit.range_polygon) {
            auto carrier = vector_temporary_detail::common(*original, layer.common);
            contour.emplace(carrier.width, carrier.height);
            mask_polygon(*contour, *edit.range_polygon);
        }
        const auto* mask = contour ? &*contour : edit.range.get();
        auto result = vector_joint_detail::preview_join(*target, edit.joint, edit.physical_width, area, mask,
                                                        edit.pen.input_platform, stop, preview);
        if (!result.handled || result.cancelled || !result.error.empty() || stop.stop_requested())
            return {};
        return preview;
    }
};

std::string decimal(double v, int digits = 1) {
    char text[40];
    std::snprintf(text, sizeof(text), "%.*f", digits, v);
    return text;
}
std::uint64_t timestamp(const ui::Event& e) {
    return e.time_ns
               ? e.time_ns
               : std::uint64_t(
                     std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());
}
double age(Clock::time_point now, Clock::time_point since) {
    return std::max(0., std::chrono::duration<double>(now - since).count());
}
}  // namespace

struct App::JoinFeedback {
    struct Trace {
        double t{}, raw{}, filtered{};
    };
    struct Preview {
        std::uint64_t session{}, revision{};
        StrokeOptions edit;
        vector_joint_detail::JoinPreview lines;
    };
    PressureIRSettings config;
    JoinSignal signal;
    std::deque<Trace> trace;
    bool monitoring{}, testing{}, joining{};
    Clock::time_point last{}, next{}, chart_due{};
    std::shared_ptr<JoinSource> source;
    std::uint64_t session{}, revision{}, sent{}, captured{};
    StrokeOptions input, region;
    std::optional<JointLineSettings> requested;
    std::shared_ptr<const Preview> preview, displayed;
    std::future<Preview> computing;
    std::stop_source cancel;
    // At most one in-flight computation. The UI collapses additional packets
    // into the next snapshot without launching a thread for every tablet tick.
    std::mutex mutex;
    std::condition_variable pending;
    std::packaged_task<Preview()> task;
    std::jthread worker;
    void submit(Preview work, std::function<void()> wake) {
        if (!worker.joinable()) {
            worker = std::jthread([this, notify = std::move(wake)](std::stop_token stop) {
                while (!stop.stop_requested()) {
                    std::unique_lock lock(mutex);
                    pending.wait(lock, [&] { return task.valid() || stop.stop_requested(); });
                    if (stop.stop_requested())
                        break;
                    auto run = std::move(task);
                    lock.unlock();
                    run();
                    if (notify)
                        notify();
                }
            });
        }
        {
            std::lock_guard lock(mutex);
            task = std::packaged_task<Preview()>(
                [snapshot = source, token = cancel.get_token(), work = std::move(work)]() mutable {
                    work.lines = snapshot->highlight(work.edit, token);
                    return std::move(work);
                });
            computing = task.get_future();
        }
        pending.notify_one();
    }
    ~JoinFeedback() {
        cancel.request_stop();
        {
            std::lock_guard lock(mutex);
            worker.request_stop();
        }
        pending.notify_one();
    }
    DrawingKey key{};
    std::uint64_t project{};
    double final_hold{};
    explicit JoinFeedback(PressureIRSettings defaults) : config(defaults), signal(defaults) {}
    void begin() {
        signal = JoinSignal(config);
        trace.clear();
        monitoring = true;
        chart_due = {};
        final_hold = 0;
    }
    void feed(brush::Sample sample) {
        signal.push(sample);
        last = Clock::now();
    }
    double hold() const { return monitoring ? age(Clock::now(), last) : final_hold; }
    void plot() {
        if (!signal.last)
            return;
        auto now = hold();
        const auto& pressure = signal.pressure;
        const auto current = pressure.value(double(signal.last->time_ns) * 1e-9 + now);
        auto t = pressure.elapsed() + now;
        while (!trace.empty() && t <= trace.back().t)
            trace.pop_back();
        trace.push_back({t, pressure.last(), current});
        while (trace.size() > 900 || (!trace.empty() && trace.front().t < t - 12.))
            trace.pop_front();
    }
    void finish() {
        final_hold = hold();
        monitoring = testing = false;
        plot();
    }
};

void App::monitor_pressure(const ui::Event& e) {
    auto& f = *join_feedback;
    if (f.joining || f.testing || (!f.monitoring && panels.all(irPad).empty()))
        return;
    if (e.type == ui::Input::Up || e.type == ui::Input::Cancel || e.type == ui::Input::Blur) {
        if (f.monitoring) {
            f.finish();
            redraw(irPad);
        }
        return;
    }
    if (e.device != ui::Device::Pen && e.device != ui::Device::Eraser)
        return;
    if (e.type == ui::Input::Down)
        f.begin();
    if (f.monitoring && (e.type == ui::Input::Down || e.type == ui::Input::Move || e.type == ui::Input::PenAxis))
        f.feed({e.position.x, e.position.y, tablet_pressure(e), e.tilt_x, e.tilt_y, e.rotation, timestamp(e)});
}

void App::join_contact(const StrokeOptions& edit, const ui::Event& e, ui::Point point, double pressure) {
    if (e.type == ui::Input::Up || (!edit.joint.correct_join && !edit.joint.pair_endpoints))
        return;
    if (!join_feedback)
        join_feedback = std::make_shared<JoinFeedback>(preferences_.ir_settings);
    auto& f = *join_feedback;
    if (!f.joining) {
        f.begin();
        f.joining = true;
        f.key = project.key(project.active_id());
        f.project = project_serial;
        ++f.session;
        f.revision = f.sent = f.captured = 0;
        f.next = {};
        f.preview.reset();
        f.displayed.reset();
        f.requested.reset();
        f.input = edit;
        f.cancel = std::stop_source{};
        if (edit.joint.correct_join)
            f.source = std::make_shared<JoinSource>(*project.active().document, strokes.spatial(project));
    }
    const auto& previous = f.signal.last;
    const bool same_area =
        e.type == ui::Input::PenAxis && previous &&
        (correction || (!edit.joint.range.pressure_on && previous->x == point.x && previous->y == point.y));
    f.feed({point.x, point.y, pressure, e.tilt_x, e.tilt_y, e.rotation, timestamp(e)});
    if (!same_area)
        ++f.revision;
}

void App::retract_join_vertex() {
    if (!join_feedback || !join_feedback->joining)
        return;
    auto& f = *join_feedback;
    // A discarded polygon vertex invalidates even an already painted
    // selection, as well as any preview still being fitted on the worker.
    ++f.session;
    ++f.revision;
    f.preview.reset();
    f.displayed.reset();
    f.next = {};
}

void App::poll_join_feedback() {
    if (!join_feedback)
        return;
    auto& f = *join_feedback;
    const auto now = Clock::now();
    if (f.monitoring && now >= f.chart_due && !panels.all(irPad).empty()) {
        f.plot();
        f.chart_due = now + 16ms;
        redraw(irPad);
    }
    if (f.computing.valid() && f.computing.wait_for(0s) == std::future_status::ready) {
        try {
            auto ready = f.computing.get();
            if (f.joining && ready.session == f.session) {
                f.preview = std::make_shared<const JoinFeedback::Preview>(std::move(ready));
                if (scene().contains(Canvas))
                    scene().invalidate(Canvas);
            }
        } catch (const std::exception&) {
            // A preview has no write authority. The release path reports
            // any invalid geometry through the usual command diagnostics.
        }
    }
    if (!f.joining)
        return;
    if (project_serial != f.project || !project.current(f.key) || project.active_id() != f.key.id) {
        end_join();
        return;
    }
    if (!f.source || f.computing.valid() || now < f.next)
        return;
    f.next = now + 12ms;
    auto current = f.signal.evaluate(f.input, f.hold());
    if (f.sent == f.revision && f.requested == current)
        return;
    if (f.captured != f.revision) {
        f.region = f.input;
        f.captured = f.revision;
        if (!(correction ? outline_region(f.region) : copy_join_brush(f.region))) {
            f.region.range_bounds = {};
            f.preview.reset();
            f.displayed.reset();
            if (scene().contains(Canvas))
                scene().invalidate(Canvas);
        }
    }
    if (f.region.range_bounds.width <= 0 || f.region.range_bounds.height <= 0)
        return;
    f.sent = f.revision;
    f.requested = current;
    f.region.joint = current;
    f.region.join_controls.clear();
    try {
        f.submit({f.session, f.revision, f.region, {}}, window->waker());
    } catch (const std::system_error&) {
        f.requested.reset();
    }
}
void App::end_join(StrokeOptions* output) {
    if (!join_feedback || !join_feedback->joining)
        return;
    auto& f = *join_feedback;
    f.finish();
    if (output) {
        output->joint = f.signal.evaluate(f.input, f.final_hold);
        // A newly finished background job may not have been painted yet.
        // The visible overlay owns the response and the matching selection.
        if (f.displayed && (!f.displayed->lines.ends.empty() || f.displayed->revision == f.revision)) {
            const auto& shown = f.displayed->edit;
            output->joint = shown.joint;
            output->range = shown.range;
            output->range_polygon = shown.range_polygon;
            output->range_bounds = shown.range_bounds;
        }
        // queue_filter uses a synthetic seed at full pressure. It must
        // not apply the device response a second time on the worker.
        output->join_controls.clear();
    }
    f.cancel.request_stop();
    f.joining = false;
    f.source.reset();
    f.preview.reset();
    f.displayed.reset();
    f.input = {};
    f.region = {};
    redraw(irPad);
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
}
std::span<const std::vector<VectorPoint>> App::highlighted_ends() const {
    if (join_feedback && join_feedback->preview)
        return join_feedback->preview->lines.ends;
    return {};
}
void App::paint_join_feedback(ui::Painter& p) {
    if (!join_feedback || !join_feedback->joining || !join_feedback->preview)
        return;
    auto& preview = *join_feedback->preview;
    const auto view = transform_view();
    auto at = [&](const VectorPoint& v) {
        auto q = view.map({v.x, v.y});
        return ui::Point{float(q.x), float(q.y)};
    };
    for (const auto& path : preview.lines.ends) {
        if (path.size() < 2)
            continue;
        // Complete the halo first so adjacent sample caps cannot obscure
        // each other on a tightly curved line.
        for (bool outline : {true, false}) {
            const auto color = outline ? ui::Color::rgb(0x0b2648, .75f) : ui::Color::rgb(0xffbd35);
            auto from = at(path.front());
            for (std::size_t i = 1; i < path.size(); ++i) {
                auto to = at(path[i]);
                p.line(from, to, color, outline ? 5.5f : 3.f);
                from = to;
            }
        }
        const auto end = at(path.back());
        p.box({end.x - 3.5f, end.y - 3.5f, 7, 7}, ui::Color::rgb(0xffe19b), 3.5f, ui::Color::rgb(0x653900), 1);
    }
    join_feedback->displayed = join_feedback->preview;
}
void App::pressure_ir_panel(ui::Rect box) {
    if (!join_feedback)
        join_feedback = std::make_shared<JoinFeedback>(preferences_.ir_settings);
    auto f = join_feedback;
    const auto& config = f->config;
    const float w = std::max(100.f, box.w - 28);
    const float left = 11;
    const bool writable = !opts.settings.empty() && !settings_error && !opts.demo && opts.capture.empty();
    auto repaint = [this] {
        redraw(irGraph);
        redraw(irPad);
    };
    auto change = [this, f, repaint](PressureIRSettings next) {
        f->config = next;
        if (!f->joining && !f->trace.empty()) {
            PressureIR replay(next);
            for (auto& point : f->trace) {
                replay.push(point.t, point.raw);
                point.filtered = replay.value(point.t);
            }
        }
        sync_text(irKnee + 10, decimal(next.knee, 2) + " s");
        sync_text(irRate + 10, decimal(next.slope, 1) + " dB/s");
        sync_value(irKnee, next.knee);
        sync_value(irRate, next.slope);
        repaint();
    };
    button(
        39105, PanelScroll, {left, 6, w, 29}, tr(config.enabled ? "ir.enabled" : "ir.bypass"),
        [this, f, change] {
            auto next = f->config;
            next.enabled = !next.enabled;
            change(next);
            rebuild = true;
        },
        config.enabled);
    const float half = (w - 6) / 2;
    for (int i = 0; i < 2; ++i) {
        const float x = left + (half + 6) * i;
        dropdown(39106 + i, PanelScroll, {x, 41, half, 29},
                 {tr(i ? "ir.levelLinear" : "ir.timeLinear"), tr(i ? "ir.levelLog" : "ir.timeLog")},
                 i ? config.log_amplitude : config.log_time, [this, i, f](auto v) {
                     (i ? f->config.log_amplitude : f->config.log_time) = v != 0;
                     redraw(irGraph);
                     redraw(irPad);
                 });
    }
    ui::Widget graph{irGraph, PanelScroll, ui::Kind::Canvas, {left, 78, w, 145}};
    graph.accessible_name = tr("ir.kernel");
    graph.paint = [this, f](auto& p, Box b) {
        const auto& s = f->config;
        const auto theme = ui::palette(scene().theme());
        const auto line = ui::Color::rgb(scene().theme() == ui::Theme::Dark ? 0x77d4c2 : 0x007766);
        p.box(b, theme.background, 8, theme.edge, 1);
        const Box chart{b.x + 47, b.y + 15, b.w - 64, b.h - 41};
        if (chart.w < 5)
            return;
        const double seconds = s.knee + 57. / s.slope;
        const double log_max = std::log(seconds / .001);
        auto x = [&](double t) {
            const auto u = s.log_time ? std::log(std::max(.001, t) / .001) / log_max : t / seconds;
            return chart.x + chart.w * float(u);
        };
        auto y = [&](double gain) {
            const auto v = s.log_amplitude ? std::max(0., 1 + 20 * std::log10(std::max(.001, gain)) / 60.) : gain;
            return chart.y + chart.h * float(1 - v);
        };
        for (int i = 0; i <= 4; ++i) {
            const auto v = chart.y + i * chart.h / 4;
            p.line({chart.x, v}, {chart.x + chart.w, v}, theme.edge);
            p.text({b.x + 2, v - 9, 39, 18},
                   std::to_string(s.log_amplitude ? -15 * i : 100 - 25 * i) + (s.log_amplitude ? " dB" : "%"),
                   theme.secondary, 10, ui::Align::Center);
        }
        for (int i = 0; i <= 3; ++i) {
            const auto t = s.log_time ? .001 * std::exp(log_max * i / 3.) : seconds * i / 3.;
            auto u = x(t);
            p.line({u, chart.y}, {u, chart.y + chart.h}, theme.edge);
            p.text({std::clamp(u - 25, b.x + 2, b.x + b.w - 52), b.y + b.h - 22, 50, 18},
                   t > 0 && t < 1 ? decimal(t * 1000, 0) + " ms" : decimal(t, 1) + " s", theme.secondary, 10,
                   ui::Align::Center);
        }
        const auto knot = Point{x(s.knee), y(s.gain(s.knee))};
        p.line(knot, {knot.x, chart.y + chart.h}, theme.accent, 1.5f);
        auto previous = Point{chart.x, y(s.gain(s.log_time ? .001 : 0.))};
        const auto steps = std::clamp(int(std::ceil(chart.w)), 2, 1024);
        for (int i = 1; i <= steps; ++i) {
            const double t = s.log_time ? .001 * std::exp(log_max * i / steps) : seconds * i / steps;
            Point target{x(t), y(s.gain(t))};
            p.line(previous, target, line, 2);
            previous = target;
        }
        p.box({knot.x - 4, knot.y - 4, 8, 8}, theme.accent, 4, theme.background, 1);
        p.text({std::clamp(knot.x + 6, chart.x, chart.x + std::max(0.f, chart.w - 54)), knot.y + 3, 53, 18}, "−3 dB",
               theme.ink, 11);
    };
    put(std::move(graph));
    for (int i = 0; i < 2; ++i) {
        const auto id = i ? irRate : irKnee;
        const float y = 229 + 48 * i;
        label(id + 12, PanelScroll, {left, y, w - 98, 20}, tr(i ? "ir.rate" : "ir.knee"), 12);
        label(id + 10, PanelScroll, {left + w - 96, y, 96, 20},
              i ? decimal(config.slope) + " dB/s" : decimal(config.knee, 2) + " s", 12, ui::Align::Center);
        slider(id, PanelScroll, {left, y + 20, w, 24}, i ? 1. : .01, i ? 100. : 10., i ? config.slope : config.knee,
               [f, change, i](double value) {
                   auto next = f->config;
                   if (i)
                       next.slope = std::round(value * 10) / 10;
                   else
                       next.knee = std::round(value * 100) / 100;
                   change(next);
               });
    }
    ui::Widget pad{irPad, PanelScroll, ui::Kind::Canvas, {left, 329, w, 141}};
    pad.accessible_name = tr("ir.test");
    pad.tip = tr("ir.press");
    pad.paint = [this, f](auto& p, Box b) {
        const auto c = ui::palette(scene().theme());
        const auto dark = scene().theme() == ui::Theme::Dark;
        const auto input = ui::Color::rgb(dark ? 0x84b4ff : 0x1759ac);
        const auto output = ui::Color::rgb(dark ? 0xffc16d : 0xad5103);
        const double raw = f->trace.empty() ? 0 : f->trace.back().raw;
        const double filtered = f->trace.empty() ? 0 : f->trace.back().filtered;
        p.box(b, c.background, 8, c.edge, 1);
        p.text({b.x + 9, b.y + 4, b.w * .48f, 19}, tr("ir.input") + "  " + decimal(100 * raw) + "%", input, 12);
        p.text({b.x + b.w * .52f, b.y + 4, b.w * .48f - 7, 19},
               tr("ir.filtered") + "  " + decimal(100 * filtered) + "%", output, 12);
        Box plot{b.x + 10, b.y + 29, b.w - 20, b.h - 59};
        for (int i = 0; i <= 4; ++i) {
            float v = plot.y + i * plot.h / 4;
            p.line({plot.x, v}, {plot.x + plot.w, v}, c.edge);
        }
        if (f->trace.empty())
            p.text(plot, tr("ir.press"), c.secondary, 12, ui::Align::Center);
        else {
            auto& points = f->trace;
            const auto last = points.back().t;
            const double span = 6;
            const auto at = [&](double time, double value) {
                const auto delta = std::clamp(last - time, 0., span);
                const auto x = f->config.log_time ? std::log1p(delta * 1000) / std::log1p(1000 * span) : delta / span;
                const auto y = f->config.log_amplitude ? -std::log10(std::max(.001, value)) / 3. : 1. - value;
                return Point{plot.x + float(1 - x) * plot.w, plot.y + float(y) * plot.h};
            };
            for (int i = 0; i < 2; ++i) {
                auto prev = at(last, i ? filtered : raw);
                auto color = i ? output : input;
                p.box({prev.x - 3, prev.y - 3, 6, 6}, color, 3);
                for (auto it = points.rbegin() + 1; it != points.rend() && it->t >= last - span; ++it) {
                    auto next = at(it->t, i ? it->filtered : it->raw);
                    p.line(prev, next, color, i ? 2.1f : 1.3f);
                    prev = next;
                }
            }
        }
        auto note = tr("ir.test");
        if (f->joining && f->input.joint.correct_join) {
            auto values = f->signal.evaluate(f->input, f->hold());
            note = tr("correction.distance") + "  " +
                   (f->input.physical_width ? decimal(values.correction_mm, 2) + " mm"
                                            : std::to_string(values.correction_px) + " px");
            note += "    " + tr("correction.weight") + "  " + decimal(values.endpoint_weight);
        }
        p.text({b.x + 9, b.y + b.h - 24, b.w - 18, 20}, note, c.secondary, 11, ui::Align::Center);
    };
    pad.on_event = [this, f](auto& s, Id id, const ui::Event& event) {
        if (f->joining)
            return;
        if (event.type == ui::Input::Down) {
            f->begin();
            f->testing = true;
        }
        if (!f->testing)
            return;
        if (event.type == ui::Input::Move || event.type == ui::Input::Down || event.type == ui::Input::PenAxis) {
            auto b = s.bounds(id);
            double value = event.device == ui::Device::Pen || event.device == ui::Device::Eraser
                               ? tablet_pressure(event)
                               : std::clamp(1. - (event.position.y - b.y - 29) / (b.h - 59), 0., 1.);
            f->feed({event.position.x, event.position.y, value, event.tilt_x, event.tilt_y, event.rotation,
                     timestamp(event)});
            f->plot();
            s.invalidate(id);
        } else if (event.type == ui::Input::Up || event.type == ui::Input::Cancel) {
            f->finish();
            s.invalidate(id);
        }
    };
    put(std::move(pad));
    auto save = [this, f](bool defaults) {
        auto next = preferences_;
        (defaults ? next.ir_default : next.ir_settings) = f->config;
        try {
            next.save_ir(opts.settings);
            preferences_.ir_settings = next.ir_settings;
            preferences_.ir_default = next.ir_default;
            sync_text(39111, tr(defaults ? "ir.defaultSaved" : "ir.saved"));
        } catch (const std::exception& error) {
            message(tr(error.what()));
        }
    };
    const auto third = (w - 10) / 3;
    button(39108, PanelScroll, {left, 480, third, 31}, tr("ir.save"), [save] { save(false); }, true, writable);
    button(
        39109, PanelScroll, {left + third + 5, 480, third, 31}, tr("ir.setDefault"), [save] { save(true); }, false,
        writable);
    button(39110, PanelScroll, {left + 2 * (third + 5), 480, third, 31}, tr("ir.restore"), [this, change] {
        change(preferences_.ir_default);
        rebuild = true;
    });
    label(39111, PanelScroll, {left, 517, w, 22}, tr(writable ? "ir.scope" : "ir.temporary"), 11, ui::Align::Center);
    scroll_panel(PanelScroll, 545);
}
}  // namespace retas::studio
