#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace retas::studio {
namespace {
using Box = ui::Rect;
constexpr ui::Id Pad = 3741, Chart = 3742, Readout = 3743;
std::string signal_text(const ui::Event& event, unsigned side_mask) {
    const bool erase = event.device == ui::Device::Eraser || (event.buttons & (side_mask << 1)) != 0;
    auto result = tr(erase ? "tablet.eraser" : "tablet.nib");
    for (unsigned i = 1; i <= 2; ++i)
        if (event.buttons & (1u << i))
            result += "   ·   " + tr(i == 1 ? "tablet.side1" : "tablet.side2");
    result += "   ·   " + tr("tablet.rotation");
    if ((event.pen_rotation || event.rotation != 0) && std::isfinite(event.rotation)) {
        char degrees[48];
        std::snprintf(degrees, sizeof(degrees), " %.1f°", event.rotation);
        result += degrees;
    } else
        result += " —";
    return result;
}
// A tile update carries the complete set for the contact. Its damage
// rectangle describes only the latest change and can be empty on pen-up.
// Write overlapping one-pixel gutters once into one alpha image.
void publish_pad(PressureEditor::Test& test, const Patch& update) {
    const auto& base = test.paper.active().document->data.base;
    const int width = base.width(), height = base.height();
    int x0 = width, y0 = height, x1 = 0, y1 = 0;
    auto visit = [&](auto paint) {
        auto draw = [&](const auto& part) {
            const auto r = part.area;
            if (r.width <= 0 || r.height <= 0)
                return;
            if (r.x < 0 || r.y < 0 || r.width > width - r.x || r.height > height - r.y ||
                part.pixels.size() != std::size_t(r.width) * r.height)
                throw std::logic_error("pressure.invalid_patch");
            paint(r, part.pixels);
        };
        if (update.tiles.empty())
            draw(update);
        else
            for (const auto& [_, tile] : update.tiles)
                if (tile)
                    draw(*tile);
    };
    visit([&](Rect r, const auto&) {
        x0 = std::min(x0, r.x);
        y0 = std::min(y0, r.y);
        x1 = std::max(x1, r.x + r.width);
        y1 = std::max(y1, r.y + r.height);
    });
    if (x1 <= x0 || y1 <= y0)
        return;
    const Rect area{x0, y0, x1 - x0, y1 - y0};
    auto image = std::make_shared<ui::Image>(area.width, area.height);
    visit([&](Rect r, const auto& pixels) {
        for (int y = 0; y < r.height; ++y) {
            auto target = image->rgba.data() + 4 * (std::size_t(y + r.y - y0) * area.width + (r.x - x0));
            auto source = pixels.data() + std::size_t(y) * r.width;
            for (int x = 0; x < r.width; ++x, target += 4) {
                target[0] = 36;
                target[1] = 43;
                target[2] = 53;
                target[3] = source[x].a;
            }
        }
    });
    test.region = area;
    test.picture = std::move(image);
}
std::string pressure_text(const PressureEditor& state) {
    char a[32], b[32];
    if (state.tilt) {
        std::snprintf(a, sizeof(a), " %.2f°", state.raw * 90);
        std::snprintf(b, sizeof(b), " %.2f°", state.mapped * 90);
        return tr("pressure.input") + a + "      " + tr("pressure.output") + b + "      " + tr("pressure.count") + " " +
               std::to_string(state.capture.count);
    }
    std::snprintf(a, sizeof(a), " %.4f", state.raw);
    std::snprintf(b, sizeof(b), " %.4f", state.mapped);
    return tr("pressure.input") + a + "      " + tr("pressure.output") + b + "      " + tr("pressure.count") + " " +
           std::to_string(state.capture.count);
}
ui::Point knot(Box b, Point p) {
    return {float(b.x + b.w * p.x), float(b.y + b.h * (1 - std::clamp(p.y, 0., 1.)))};
}
void graph(ui::Painter& painter, Box bounds, const PressureEditor& state, const ui::Palette& c) {
    painter.box(bounds, c.background, 9, c.edge, 1);
    auto b = bounds.inset(14);
    for (int i = 0; i <= 4; ++i) {
        float x = b.x + b.w * i / 4, y = b.y + b.h * i / 4;
        painter.line({x, b.y}, {x, b.y + b.h}, c.edge);
        painter.line({b.x, y}, {b.x + b.w, y}, c.edge);
    }
    painter.line({b.x, b.y + b.h}, {b.x + b.w, b.y}, c.secondary, 1);
    const auto& curve = state.curve;
    auto prev = knot(b, {0, curve.map(0)});
    for (int i = 1; i <= int(std::ceil(b.w)); ++i) {
        const auto t = std::min(1.f, i / b.w);
        auto q = knot(b, {t, curve.map(t)});
        painter.line(prev, q, c.accent, 2);
        prev = q;
    }
    for (auto cp : curve.response.points) {
        auto p = knot(b, cp);
        painter.box({p.x - 4, p.y - 4, 8, 8}, c.ink, 4, c.background, 1);
    }
    if (state.pen_down) {
        auto p = knot(b, {state.raw, state.mapped});
        painter.line({p.x, b.y + b.h}, p, c.secondary);
        painter.line({b.x, p.y}, p, c.secondary);
        painter.box({p.x - 5, p.y - 5, 10, 10}, ui::Color::rgb(0xffb85c), 5, c.ink, 1);
    }
}
}  // namespace
double App::tablet_pressure(const ui::Event& e) const {
    const auto id = tablet_model(e);
    return preferences_.response(id.vendor, false, id.product).map(std::isfinite(e.pressure) ? e.pressure : 0.f);
}
void App::open_pressure(bool tilt) {
    if (gesture || dialog || opening.valid())
        return;
    auto& edit = calibration.emplace();
    edit.return_to_preferences = modal_settings;
    modal_settings = false;
    edit.tilt = tilt;
    auto model = last_tablet;
    if (model == ui::TabletModel{} && pen_rate.vendor)
        model = {pen_rate.vendor, pen_rate.product};
    if (model == ui::TabletModel{} && tablets.size() == 1)
        model = tablets.front().model;
    edit.model = model;
    edit.curve = preferences_.response(model.vendor, tilt, model.product);
    edit.eraser_buttons = preferences_.side_eraser(model);
    next_tablet_scan = {};
    poll_tablets();
    rebuild = true;
}
void App::close_pressure(bool apply, bool persist) {
    if (!calibration)
        return;
    auto& edit = *calibration;
    if (apply) {
        auto prefs = preferences_;
        auto commit = [&](ui::TabletModel model, const PressureDraft& draft) {
            if (draft.curve_changed)
                (edit.tilt ? prefs.tilt_curves : prefs.pressure_curves)
                    .insert_or_assign(model, brush::PressureCurve(draft.curve.response));
            if (draft.binding_changed)
                prefs.eraser_buttons[model] = draft.eraser_buttons;
        };
        commit(edit.model, edit);
        for (auto& [model, draft] : edit.drafts)
            commit(model, draft);
        persist = persist && !opts.settings.empty() && !settings_error;
        apply_preferences(SettingsArea::Pressure, std::move(prefs),
                          persist ? SettingsChoice::Save : SettingsChoice::Session);
        if (persist)
            message(tr(edit.tilt ? "tilt.applied" : "pressure.applied"), false);
    }
    modal_settings = edit.return_to_preferences;
    calibration.reset();
    rebuild = true;
}
void App::pressure_sample(const ui::Event& e, Box pad) {
    if (!calibration)
        return;
    auto& edit = *calibration;
    using enum ui::Input;
    if (e.type == Cancel) {
        if (edit.pen_down && !edit.tests.empty())
            edit.tests.pop_back();
        edit.pen_down = false;
        edit.samples.clear();
        return;
    }
    if (e.type != Down && e.type != Up && e.type != Move && e.type != PenAxis && e.type != PenButton)
        return;
    const bool tablet = e.device == ui::Device::Pen || e.device == ui::Device::Eraser;
    const auto model = tablet ? update_tablet(e) : ui::TabletModel{};
    if (tablet) {
        if (edit.automatic && !edit.pen_down && model != ui::TabletModel{})
            choose_tablet(model);
        edit.signal = signal_text(e, edit.eraser_buttons);
        if (scene().contains(3757))
            scene().set_text(3757, edit.signal);
    }
    if (e.type == PenButton)
        return;
    if (e.type == Down) {
        edit.notice.clear();
        if (edit.model.vendor && model.vendor &&
            (edit.model.vendor != model.vendor ||
             (model.product && edit.model.product && edit.model.product != model.product))) {
            edit.notice = tr("pressure.wrong");
            scene().invalidate(Pad);
            return;
        }
        edit.samples.clear();
        edit.pen_down = true;
    }
    if (!edit.pen_down)
        return;
    const auto tx = std::isfinite(e.tilt_x) ? e.tilt_x : 0.f;
    const auto ty = std::isfinite(e.tilt_y) ? e.tilt_y : 0.f;
    auto angle = std::max(std::abs(tx), std::abs(ty));
    edit.raw = edit.tilt ? (tablet && std::isfinite(angle) ? std::clamp(angle / 90.f, 0.f, 1.f) : 0.f)
               : tablet  ? (std::isfinite(e.pressure) ? std::clamp(e.pressure, 0.f, 1.f) : 0.f)
                         : 1.f;
    edit.mapped = edit.curve.map(float(edit.raw));
    auto s =
        VectorBrushStrokeSample{{e.position.x - pad.x, e.position.y - pad.y}, edit.mode == 2 ? edit.mapped : edit.raw};
    PenAxes axes{tx, ty, std::isfinite(e.rotation) ? e.rotation : 0.f, e.time_ns};
    if (edit.tilt) {
        s.pressure = tablet ? tablet_pressure(e) : 1;
        if (edit.mode == 2 && angle > 0) {
            axes.tilt_x = 90 * edit.mapped * (tx / angle);
            axes.tilt_y = 90 * edit.mapped * (ty / angle);
        }
    }
    if (e.type == Down) {
        auto& test = edit.tests.emplace_back();
        test.paper = Project::create(int(std::ceil(pad.w)), int(std::ceil(pad.h)), 144, 1, false);
        StrokeOptions tool;
        tool.tool = Tool::Ink;
        tool.tablet = tablet;
        tool.ink_title = tr("pressure.pad");
        auto style = std::make_shared<brush::Style>(*brush::builtins().front().style);
        style->size = std::max(2., pad.h / 12.);
        if (edit.tilt) {
            auto& size = style->control(brush::Channel::Size);
            size.flags = 32;
            size.tilt_min = .1;
            size.tilt_max = 1;
            size.tilt.points = {{0, 1}, {1, 0}};
        }
        tool.ink_style = std::move(style);
        tool.color = 0xffff35352b2b2424ull;
        test.contact = strokes.begin(test.paper, tool, s, axes, tool.ink_title, window->waker());
    } else if (e.type == Up) {
        edit.tests.back().contact->end(s, axes);
        edit.pen_down = false;
        if (edit.mode != 2) {
            if (tablet && edit.capture.add(edit.samples, edit.mode == 0)) {
                edit.curve = brush::PressureCurve(edit.capture.fit());
                edit.curve_changed = true;
                edit.node.reset();
            } else
                edit.notice = tr(edit.tilt ? "tilt.need" : "pressure.need_pen");
            edit.samples.clear();
        }
    } else
        edit.tests.back().contact->feed(s, axes);
    if (edit.pen_down && tablet && edit.mode != 2)
        edit.samples.push_back(edit.raw);
    scene().set_text(Readout, pressure_text(edit));
    scene().invalidate(Chart);
    if (e.type == Up)
        scene().invalidate(Pad);
}
void App::poll_pressure() {
    auto& edit = *calibration;
    if (!scene().contains(Pad))
        return;
    for (auto& test : edit.tests)
        if (test.contact) {
            try {
                auto pending = test.contact->poll(test.paper);
                if (!pending)
                    continue;
                if (pending->patch)
                    publish_pad(test, *pending->patch);
                if (pending->complete) {
                    test.contact.reset();
                    test.paper = Project{};
                }
                scene().invalidate(Pad);
            } catch (const std::exception& e) {
                test.contact.reset();
                test.paper = Project{};
                if (&test == &edit.tests.back())
                    edit.pen_down = false;
                edit.notice = tr(e.what());
                scene().invalidate(Pad);
            }
        }
}
void App::pressure_panel(Box v) {
    using enum ui::Input;
    auto& edit = *calibration;
    const auto w = std::min(872.f, v.w - 24), h = std::min(574.f, v.h - 24);
    Box r{(v.w - w) * .5f, (v.h - h) * .5f, w, h};
    ui::Widget modal{Dlg, 0, ui::Kind::Modal, r, 25};
    settings_modal(std::move(modal), SettingsClose,
                   [this] {
                       const auto& edit = *calibration;
                       auto changed = [&](ui::TabletModel model, const PressureDraft& draft) {
                           const auto& saved = preferences_.response(model.vendor, edit.tilt, model.product);
                           return (draft.binding_changed && draft.eraser_buttons != preferences_.side_eraser(model)) ||
                                  (draft.curve_changed &&
                                   !std::ranges::equal(draft.curve.response.points, saved.response.points,
                                                       [](auto a, auto b) { return a.x == b.x && a.y == b.y; }));
                       };
                       bool dirty =
                           changed(edit.model, edit) || std::ranges::any_of(edit.drafts, [&](const auto& entry) {
                               return changed(entry.first, entry.second);
                           });
                       request_settings_exit(SettingsArea::Pressure, dirty, [this](SettingsChoice choice) {
                           close_pressure(choice != SettingsChoice::Discard, choice == SettingsChoice::Save);
                       });
                   },
                   {w - 44, 12, 32, 32});
    const bool small = w < 690;
    const float mode_width = small ? std::min(115.f, w * .29f) : 158;
    const float auto_width = small ? std::min(92.f, w * .22f) : 116;
    const float left = small ? 16 : 181;
    const float gap = 7;
    const float device_width = w - left - 51 - auto_width - mode_width - gap * 2;
    if (!small)
        label(3740, Dlg, {18, 12, 158, 32}, tr(edit.tilt ? "tilt.title" : "pressure.title"), 18);
    edit.choices.clear();
    std::vector<std::string> devices;
    auto add = [&](ui::TabletModel id) {
        if (std::ranges::find(edit.choices, id) != edit.choices.end())
            return;
        edit.choices.push_back(id);
        devices.push_back(tablet_name(id));
    };
    add({});
    for (const auto& device : tablets)
        add(device.model);
    add(edit.model);
    const auto selected = std::ranges::find(edit.choices, edit.model) - edit.choices.begin();
    dropdown(3744, Dlg, {left, 12, device_width, 32}, std::move(devices), selected, [this](auto i) {
        calibration->automatic = false;
        choose_tablet(calibration->choices.at(i));
        rebuild = true;
    });
    button(
        3754, Dlg, {left + device_width + gap, 12, auto_width, 32}, tr("tablet.follow"),
        [this] {
            auto& state = *calibration;
            state.automatic = !state.automatic;
            if (state.automatic && last_tablet != ui::TabletModel{})
                choose_tablet(last_tablet);
            rebuild = true;
        },
        edit.automatic, true, tr("tablet.follow_tip"));
    dropdown(3745, Dlg, {w - mode_width - 51, 12, mode_width, 32},
             {tr("pressure.multi"), tr("pressure.single"), tr("pressure.test")}, edit.mode, [this](auto n) {
                 auto& state = *calibration;
                 state.mode = unsigned(n);
                 state.notice.clear();
                 state.tests.clear();
                 state.samples.clear();
                 rebuild = true;
             });
    const auto it = std::ranges::find(tablets, edit.model, &ui::TabletInfo::model);
    auto driver = it != tablets.end() ? it->driver : std::string{};
    if (driver.empty())
        driver = edit.model == ui::TabletModel{} ? tr("tablet.detect_hint") : tr("tablet.no_driver");
    const float choose_width = small ? 163.f : 237.f;
    label(3755, Dlg, {18, 51, w - choose_width - 47, 29}, driver, 12);
    dropdown(
        3756, Dlg, {w - choose_width - 16, 50, choose_width, 31},
        {tr("tablet.native_eraser"), tr("tablet.lower_eraser"), tr("tablet.upper_eraser"), tr("tablet.both_eraser")},
        edit.eraser_buttons, [this](auto n) {
            calibration->eraser_buttons = unsigned(n);
            calibration->binding_changed = true;
            calibration->signal.clear();
            rebuild = true;
        });
    const bool hint = h > 431;
    float top = hint ? 119 : 89;
    if (hint)
        label(3746, Dlg, {18, 84, w - 36, 27},
              tr(edit.tilt        ? "tilt.hint"
                 : edit.mode == 2 ? "pressure.proof_hint"
                                  : "pressure.hint"),
              13);
    auto height = h - top - 130;
    auto side = std::min(.4f * w, height);
    auto cw = w - 48 - side;
    ui::Widget pad{Pad, Dlg, ui::Kind::Canvas, {18, top, cw, height}};
    pad.accessible_name = tr(edit.tilt ? "tilt.pad" : "pressure.pad");
    pad.paint = [this](ui::Painter& p, Box b) {
        if (!calibration)
            return;
        auto& state = *calibration;
        p.box(b, ui::Color::rgb(0xf9f9fa), 9);
        if (state.tests.empty())
            p.text(b, tr(state.tilt ? "tilt.pad" : "pressure.pad"), ui::Color::rgb(0x626974), 15, ui::Align::Center);
        for (auto& test : state.tests)
            if (test.picture) {
                auto r = test.region;
                p.image({b.x + r.x, b.y + r.y, float(r.width), float(r.height)}, test.picture);
            }
        if (!state.notice.empty())
            p.text({b.x + 8, b.y + b.h - 36, b.w - 16, 28}, state.notice, ui::Color::rgb(0xa8482a), 12,
                   ui::Align::Center);
    };
    pad.on_event = [this](auto& scene, ui::Id id, const auto& e) { pressure_sample(e, scene.bounds(id)); };
    put(std::move(pad));
    float x = w - side - 18;
    ui::Widget chart{Chart, Dlg, ui::Kind::Canvas, {x, top, side, height}};
    chart.accessible_name = tr(edit.tilt ? "tilt.title" : "pressure.title");
    chart.paint = [this](ui::Painter& p, Box b) {
        if (calibration)
            graph(p, b, *calibration, ui::palette(scene().theme()));
    };
    chart.on_event = [this](auto& s, ui::Id id, const auto& e) {
        if (!calibration)
            return;
        auto& edit = *calibration;
        if (e.type == Cancel || e.type == Up) {
            edit.dragging = false;
            return;
        }
        if (e.type != Down && (e.type != Move || !edit.dragging))
            return;
        auto b = s.bounds(id).inset(14);
        Point q{std::clamp(double(e.position.x - b.x) / b.w, 0., 1.),
                std::clamp(1. - (e.position.y - b.y) / b.h, 0., 1.)};
        auto g = edit.curve.response;
        auto& pts = g.points;
        if (e.type == Down) {
            auto dist = [&](Point a) {
                auto p = knot(b, a);
                return std::hypot(e.position.x - p.x, e.position.y - p.y);
            };
            auto it = std::ranges::min_element(pts, {}, dist);
            if (dist(*it) > 13) {
                it = std::ranges::find_if(pts, [&](Point p) { return p.x >= q.x; });
                if (it == pts.begin())
                    ++it;
                it = pts.insert(it, q);
            }
            edit.node = std::size_t(it - pts.begin());
            edit.dragging = true;
        }
        if (!edit.node || *edit.node >= pts.size())
            return;
        auto i = *edit.node;
        if (i == 0 || i + 1 == pts.size())
            q.x = pts[i].x;
        else
            q.x = std::max(pts[i - 1].x, std::min(pts[i + 1].x, q.x));
        pts[i] = q;
        edit.curve = brush::PressureCurve(std::move(g));
        edit.curve_changed = true;
        edit.capture = {};
        s.invalidate(Chart);
        s.set_text(Readout, pressure_text(edit));
    };
    put(std::move(chart));
    label(Readout, Dlg, {18, h - 126, w - 36, 23}, pressure_text(edit), 12);
    label(3757, Dlg, {18, h - 102, w - 36, 23}, edit.signal.empty() ? tr("tablet.signal_hint") : edit.signal, 12);
    auto adjust = [this](bool softer) {
        auto& state = *calibration;
        state.curve_changed = true;
        state.curve = brush::PressureCurve(brush::adjust_pressure(state.curve.response, softer));
        state.node.reset();
        scene().invalidate(Chart);
    };
    auto bw = (w - 50) / 4;
    button(3747, Dlg, {18, h - 72, bw, 28}, tr(edit.tilt ? "tilt.less" : "pressure.harder"),
           [adjust] { adjust(false); });
    button(3748, Dlg, {23 + bw, h - 72, bw, 28}, tr(edit.tilt ? "tilt.more" : "pressure.softer"),
           [adjust] { adjust(true); });
    button(3749, Dlg, {28 + bw * 2, h - 72, bw, 28}, tr("pressure.remove"), [this] {
        auto& edit = *calibration;
        auto g = edit.curve.response;
        if (edit.node && *edit.node && *edit.node + 1 < g.points.size()) {
            g.points.erase(g.points.begin() + *edit.node);
            edit.curve_changed = true;
            edit.curve = brush::PressureCurve(std::move(g));
            edit.node.reset();
            scene().invalidate(Chart);
        }
    });
    button(3750, Dlg, {33 + bw * 3, h - 72, bw, 28}, tr("pressure.reset"), [this] {
        auto& edit = *calibration;
        edit.curve_changed = true;
        edit.curve = brush::PressureCurve{};
        edit.node.reset();
        edit.capture = {};
        edit.notice.clear();
        edit.tests.clear();
        rebuild = true;
    });
    button(3751, Dlg, {18, h - 39, bw, 29}, tr("pressure.clear"), [this] {
        calibration->tests.clear();
        calibration->notice.clear();
        scene().invalidate(Pad);
    });
    button(3752, Dlg, {28 + 2 * bw, h - 39, bw, 29}, tr("settings.close"), [this] { dismiss_settings(); });
    button(3753, Dlg, {33 + 3 * bw, h - 39, bw, 29}, tr("pressure.apply"), [this] { close_pressure(true); }, true);
}
}  // namespace retas::studio
