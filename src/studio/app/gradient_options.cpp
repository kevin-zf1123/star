#include "app.hpp"
#include "../../tools/gradient.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace retas::studio {
namespace {
using Box = ui::Rect;
using ui::Id;
using ui::Widget;
using ui::Kind;
using ui::Color;
constexpr auto body = PropertyBody;
Pixel ink(unsigned c) {
    return Pixel::rgba8(c >> 16, (c >> 8) & 255, c & 255);
}
RampStop solid(double t, unsigned c) {
    const auto rgb = ink(c);
    return {t, RampInk::Fixed, {rgb.r, rgb.g, rgb.b}};
}
void place_stop(RampSettings& g, std::size_t index, double t) {
    auto& stops = g.stops;
    if (index >= stops.size())
        return;
    const auto lo = index ? stops[index - 1].at : 0., hi = index + 1 < stops.size() ? stops[index + 1].at : 1.;
    stops[index].at = std::clamp(g.reverse ? 1. - t : t, lo, hi);
}
std::size_t add_stop(RampSettings& g, double t, unsigned color) {
    auto pos = std::ranges::upper_bound(g.stops, t, {}, &RampStop::at);
    return std::size_t(g.stops.insert(pos, solid(t, color)) - g.stops.begin());
}
void draw_stops(ui::Painter& p, Box box, const RampSettings& cfg, Pixel main, Pixel sub, std::size_t selected,
                const ui::Palette& theme) {
    Ramp ramp(cfg, main, sub);
    const auto b = box.inset(9);
    const int count = std::max(1, int(std::ceil(b.w)));
    for (int i = 0; i < count; ++i) {
        const auto c = ramp.preview((i + .5) / count);
        for (int row = 0; row < 3; ++row) {
            const auto background = ((i / 8 + row) & 1) ? 190 : 242;
            auto blend = [&](unsigned value) {
                return unsigned(std::lerp(double(background), value / 257., c.a / 65535.) + .5);
            };
            auto rgb = (blend(c.r) << 16) | (blend(c.g) << 8) | blend(c.b);
            p.box({b.x + i, b.y + row * 8, 1, 8}, Color::rgb(rgb), 0, {}, 0, 1);
        }
    }
    p.box({b.x, b.y, b.w, 24}, Color::rgb(0, 0), 0, theme.edge, 1);
    auto paint = [&](std::size_t i) {
        const auto& node = cfg.stops[i];
        auto x = b.x + b.w * float(cfg.reverse ? 1. - node.at : node.at);
        auto c = ramp.preview(cfg.reverse ? 1. - node.at : node.at);
        auto color = (unsigned(c.r >> 8) << 16) | (unsigned(c.g >> 8) << 8) | (c.b >> 8);
        if (i == selected)
            p.box({x - 9, b.y + 24, 18, 20}, theme.accent, 5);
        p.box({x - 6, b.y + 27, 12, 14}, Color::rgb(color), 3, theme.ink, 1, 1);
    };
    for (std::size_t i = 0; i < cfg.stops.size(); ++i)
        if (i != selected)
            paint(i);
    if (selected < cfg.stops.size())
        paint(selected);
}
}  // namespace

void App::gradient_options(const std::string& key, float w, float& y) {
    auto* item = keys.slot(key);
    if (!item)
        return;
    const auto& cfg = item->options.process;
    const auto& ramp = cfg.ramp;
    const bool fields = contours(cfg.output);
    const auto mode = key + "/" + std::to_string(unsigned(cfg.output));
    if (ramp_key != mode) {
        ramp_key = mode;
        ramp_stop = 0;
    }
    auto get = [this, key, op = cfg.output]() -> RampSettings* {
        auto* slot = keys.edit_slot(key);
        if (!slot || slot->options.process.output != op)
            return nullptr;
        return &slot->options.process.ramp;
    };
    auto list = [&](Id id, const char* name, std::initializer_list<const char*> titles, unsigned current, auto change) {
        std::vector<std::string> items;
        for (auto k : titles)
            items.push_back(tr(std::string("gradient.") + k));
        const auto side = name ? std::min(.36f * w, 95.f) : 0.f;
        if (name)
            label(id + 40, body, {13, y, side - 3, 32}, tr(name), 12);
        dropdown(
            id, body, {12 + side, y, w - side, 32}, items, current,
            [this, get, change](std::size_t n) {
                if (auto* state = get()) {
                    change(*state, n);
                    rebuild = true;
                }
            },
            true);
        y += 37;
    };
    auto pair = [&](Id id, const char* first, bool RampSettings::* a, const char* second, bool RampSettings::* b) {
        const auto width = (w - 5) * .5f;
        int n = 0;
        for (auto [key, field] : {std::pair{first, a}, std::pair{second, b}}) {
            button(
                id + n, body, {12 + n * (width + 5), y, width, 32}, tr(key),
                [this, get, field] {
                    if (auto* state = get()) {
                        state->*field = !(state->*field);
                        rebuild = true;
                    }
                },
                ramp.*field, field != &RampSettings::new_layer || !cfg.erase);
            ++n;
        }
        y += 37;
    };
    if (fields) {
        list(25731, "gradient.black", {"ignore", "use", "replace"}, unsigned(ramp.black),
             [](auto& g, auto n) { g.black = BoundaryInk(n); });
        list(25732, "gradient.clear", {"ignore", "use", "replace"}, unsigned(ramp.clear),
             [](auto& g, auto n) { g.clear = BoundaryInk(n); });
    } else {
        if (ramp.stops.empty())
            return;
        ramp_stop = std::min(ramp_stop, ramp.stops.size() - 1);
        auto position = ramp_stop;
        const auto& mark = ramp.stops[position];
        Widget bar{25700, body, Kind::Canvas, {12, y, w, 57}};
        bar.accessible_name = bar.tip = tr("gradient.bar");
        bar.paint = [this, get](auto& p, Box b) {
            if (auto* g = get())
                draw_stops(p, b, *g, ink(ink_colors[ink_index]), ink(ink_colors[1 - ink_index]), ramp_stop,
                           ui::palette(scene().theme()));
        };
        bar.on_event = [this, get](auto& scene, Id id, const auto& e) {
            using enum ui::Input;
            auto* g = get();
            if (!g || g->stops.empty())
                return;
            if (e.type == Cancel || e.type == Up) {
                rebuild = true;
                return;
            }
            if (e.type != Down && !(e.type == Move && scene.captured() == id))
                return;
            auto box = scene.bounds(id).inset(9);
            if (!(box.w > 0))
                return;
            auto t = std::clamp(double(e.position.x - box.x) / box.w, 0., 1.);
            if (e.type == Down) {
                auto u = g->reverse ? 1. - t : t;
                auto distance = [&](auto& node) { return std::abs(node.at - u) * box.w; };
                auto it = std::ranges::min_element(g->stops, {}, distance);
                if (distance(*it) > 12 && g->stops.size() < 1024)
                    ramp_stop = add_stop(*g, u, ink_colors[ink_index]);
                else
                    ramp_stop = std::size_t(it - g->stops.begin());
            } else
                place_stop(*g, ramp_stop, t);
            scene.invalidate(id);
        };
        put(std::move(bar));
        y += 60;
        const auto half = (w - 5) * .5f;
        button(
            25701, body, {12, y, half, 32}, tr("gradient.insert"),
            [this, get, position] {
                if (auto* g = get(); g && position < g->stops.size() && g->stops.size() < 1024) {
                    auto index = position + 1 < g->stops.size() ? position : position - 1;
                    auto u = std::midpoint(g->stops[index].at, g->stops[index + 1].at);
                    ramp_stop = add_stop(*g, u, ink_colors[ink_index]);
                    rebuild = true;
                }
            },
            false, ramp.stops.size() < 1024);
        button(
            25702, body, {17 + half, y, half, 32}, tr("gradient.drop"),
            [this, get, position] {
                if (auto* g = get(); g && position < g->stops.size() && g->stops.size() > 2) {
                    g->stops.erase(g->stops.begin() + position);
                    ramp_stop = std::min(position, g->stops.size() - 1);
                    rebuild = true;
                }
            },
            false, ramp.stops.size() > 2);
        y += 37;
        list(25703, nullptr, {"fixed", "main", "sub"}, unsigned(mark.ink), [this, position](auto& g, auto n) {
            if (position >= g.stops.size())
                return;
            auto& stop = g.stops[position];
            if (RampInk(n) == RampInk::Fixed && stop.ink != RampInk::Fixed)
                stop.rgb = solid(stop.at, ink_colors[stop.ink == RampInk::Primary ? ink_index : 1 - ink_index]).rgb;
            stop.ink = RampInk(n);
        });
        auto rgb =
            mark.ink == RampInk::Fixed
                ? (unsigned(mark.rgb[0] >> 8) << 16 | unsigned(mark.rgb[1] >> 8) << 8 | unsigned(mark.rgb[2] >> 8))
                : ink_colors[mark.ink == RampInk::Primary ? ink_index : 1 - ink_index];
        color_button(ColorPickStop, body, {12, y, 31, 31}, rgb, true, [this, get, position](unsigned value) {
            if (auto* g = get(); g && position < g->stops.size()) {
                auto& stop = g->stops[position];
                stop.ink = RampInk::Fixed;
                stop.rgb = solid(stop.at, value).rgb;
                queue_input_settings();
            }
        });
        button(25704, body, {48, y, w - 36, 31}, tr("gradient.sample"), [this, get, position] {
            if (auto* g = get(); g && position < g->stops.size()) {
                auto& stop = g->stops[position];
                stop.ink = RampInk::Fixed;
                stop.rgb = solid(stop.at, ink_colors[ink_index]).rgb;
                rebuild = true;
            }
        });
        y += 36;
        auto pct = [&](Id id, const char* key, double initial, auto apply) {
            auto title = [prefix = tr(key)](double v) {
                return prefix + "    " + std::to_string(std::lround(v * 100)) + "%";
            };
            label(id, body, {13, y, w - 3, 21}, title(initial), 12);
            slider(id + 1, body, {12, y + 21, w, 24}, 0, 1, initial,
                   [this, get, id, title, apply, position](double value) {
                       if (auto* g = get(); g && position < g->stops.size()) {
                           auto next = apply(*g, position, value);
                           sync_text(id, title(next));
                           sync_value(id + 1, next);
                           redraw(25700);
                       }
                   });
            y += 49;
        };
        pct(25705, "gradient.position", ramp.reverse ? 1. - mark.at : mark.at, [](auto& g, auto index, double value) {
            place_stop(g, index, value);
            auto t = g.stops[index].at;
            return g.reverse ? 1. - t : t;
        });
        pct(25707, "gradient.amount", mark.opacity / 65535., [](auto& g, auto at, double value) {
            g.stops[at].opacity = std::uint16_t(std::lround(value * 65535));
            return value;
        });
        list(25709, nullptr, {"line", "circle", "ellipse", "mirror"}, unsigned(ramp.shape),
             [](auto& g, auto n) { g.shape = RampShape(n); });
        list(25710, nullptr, {"extend", "repeat", "reflect", "clip"}, unsigned(ramp.edge),
             [](auto& g, auto n) { g.edge = RampEdge(n); });
        list(25711, nullptr, {"standard", "pigment", "lab", "linear"}, unsigned(ramp.mix),
             [](auto& g, auto n) { g.mix = RampMix(n); });
        if (ramp.mix == RampMix::Perceptual) {
            const auto side = std::min(.36f * w, 95.f);
            label(25725, body, {13, y, side - 3, 32}, tr("brush.luminance"), 12);
            dropdown(
                25726, body, {12 + side, y, w - side, 32},
                {tr("brush.off"), tr("brush.light"), tr("brush.medium"), tr("brush.strong"), tr("brush.maximum")},
                ramp.luminance,
                [this, get](auto n) {
                    if (auto* state = get()) {
                        state->luminance = unsigned(n);
                        rebuild = true;
                    }
                },
                true);
            y += 37;
        }
        pair(25712, "gradient.reverse", &RampSettings::reverse, "gradient.dither", &RampSettings::dither);
        pair(25714, "gradient.center", &RampSettings::center, "gradient.layer", &RampSettings::new_layer);
        auto snap = [title = tr("gradient.angle"), off = tr("gradient.disabled")](double value) {
            return value <= 0 ? off : title + "   " + std::to_string(std::lround(value)) + "°";
        };
        label(25716, body, {13, y, w - 3, 21}, snap(ramp.angle_step), 12);
        slider(25717, body, {12, y + 21, w, 24}, 0, 180, ramp.angle_step, [this, get, snap](double value) {
            if (auto* g = get()) {
                g->angle_step = std::round(value);
                sync_text(25716, snap(g->angle_step));
            }
        });
        y += 49;
        button(
            25718, body, {12, y, w, 32}, tr("studioTools.erase"),
            [this, key] {
                if (auto* s = keys.edit_slot(key)) {
                    auto& cfg = s->options.process;
                    cfg.erase = !cfg.erase;
                    if (cfg.erase)
                        cfg.ramp.new_layer = false;
                    rebuild = true;
                }
            },
            cfg.erase);
        y += 37;
        if (position + 1 == ramp.stops.size())
            return;
    }
    auto points = [get, fields, index = ramp_stop]() -> std::vector<Point>* {
        auto* g = get();
        if (!g)
            return nullptr;
        if (fields)
            return &g->density;
        return index < g->stops.size() ? &g->stops[index].rate : nullptr;
    };
    label(25721, body, {13, y, w - 3, 24}, tr(fields ? "gradient.density" : "gradient.rate"), 12);
    y += 26;
    Widget graph{25722, body, Kind::Canvas, {12, y, w, 124}};
    graph.tip = graph.accessible_name = tr("gradient.adjust");
    graph.paint = [this, points](auto& p, Box b) {
        auto* nodes = points();
        if (!nodes)
            return;
        const auto c = ui::palette(scene().theme());
        p.box(b, c.background, 7, c.edge, 1);
        b = b.inset(11);
        auto pos = [&](double x, double y) { return ui::Point{b.x + float(x) * b.w, b.y + (1.f - float(y)) * b.h}; };
        for (double m : {.25, .5, .75}) {
            p.line(pos(m, 0), pos(m, 1), c.edge);
            p.line(pos(0, m), pos(1, m), c.edge);
        }
        brush::Graph curve{*nodes};
        if (nodes->empty())
            curve.points = {{0, 0}, {1, 1}};
        auto start = pos(0, curve.value(0));
        const auto steps = std::max(1, int(b.w));
        for (int i = 1; i <= steps; ++i) {
            auto t = double(i) / steps;
            auto end = pos(t, curve.value(t));
            p.line(start, end, c.accent, 2);
            start = end;
        }
        for (auto point : curve.points) {
            auto v = pos(point.x, point.y);
            p.box({v.x - 4, v.y - 4, 8, 8}, c.ink, 4);
        }
    };
    graph.on_event = [this, points, state = std::make_shared<std::optional<std::size_t>>()](auto& scene, Id id,
                                                                                            const auto& e) {
        auto& drag = *state;
        using enum ui::Input;
        if (e.type == Cancel || e.type == Up) {
            drag.reset();
            return;
        }
        if (e.type != Down && !(e.type == Move && drag))
            return;
        auto* list = points();
        if (!list)
            return;
        auto& pts = *list;
        const auto b = scene.bounds(id).inset(11);
        if (b.empty())
            return;
        Point target{std::clamp(double(e.position.x - b.x) / b.w, 0., 1.),
                     std::clamp(1. - double(e.position.y - b.y) / b.h, 0., 1.)};
        if (pts.empty())
            pts = {{0, 0}, {1, 1}};
        if (e.type == Down) {
            auto distance = [&](Point p) { return std::hypot((p.x - target.x) * b.w, (p.y - target.y) * b.h); };
            auto it = std::ranges::min_element(pts, {}, distance);
            if (distance(*it) > 13 && pts.size() < 256) {
                it = std::ranges::lower_bound(pts, target.x, {}, &Point::x);
                if (it == pts.begin())
                    ++it;
                it = pts.insert(it, target);
            } else if (e.clicks >= 2 && it != pts.begin() && std::next(it) != pts.end()) {
                pts.erase(it);
                drag.reset();
                scene.invalidate(id);
                redraw(25700);
                return;
            }
            drag = std::size_t(it - pts.begin());
        }
        if (!drag || *drag >= pts.size())
            return;
        auto n = *drag;
        target.x = n && n + 1 < pts.size() ? std::clamp(target.x, pts[n - 1].x, pts[n + 1].x) : pts[n].x;
        pts[n] = target;
        scene.invalidate(id);
        redraw(25700);
    };
    put(std::move(graph));
    y += 129;
    button(25723, body, {12, y, w, 32}, tr("gradient.reset"), [this, points] {
        if (auto* p = points()) {
            p->clear();
            rebuild = true;
        }
    });
    y += 37;
}
}  // namespace retas::studio
