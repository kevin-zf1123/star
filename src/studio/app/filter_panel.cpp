#include "filter_editor.hpp"
#include "filter_icons.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Widget;
using ui::Kind;
using ui::Input;
using ui::Align;
using ui::Color;
using Box = ui::Rect;
using Editor = App::FilterEditor;
std::string title(fx::Op op) {
    return tr("fx.op." + std::string(fx::describe(op).key));
}
std::vector<ui::MenuItem> catalog(bool enabled) {
    std::vector<ui::MenuItem> groups;
    for (auto key : {"Tone", "Blur", "Detail", "Art", "Distort", "Layer"})
        groups.push_back({tr("fx." + std::string(key)), {}, {}, enabled});
    for (const auto& d : fx::catalog())
        groups.at(unsigned(d.group)).children.push_back({title(d.op), "FX/" + std::string(d.key), {}, enabled});
    return groups;
}
std::string number(float v) {
    char s[48];
    std::snprintf(s, sizeof(s), "%.2f", double(v));
    auto str = std::string(s);
    while (str.ends_with('0'))
        str.pop_back();
    if (str.ends_with('.') || str.ends_with(','))
        str.pop_back();
    return str;
}
std::uint32_t rgb(fx::Word word) {
    return ((word & 255) << 16) | (word & 0xff00) | ((word >> 16) & 255);
}
std::size_t add_stop(fx::Node& node, float at, float level) {
    auto& points = node.stops;
    const auto right = std::ranges::lower_bound(points, at, {}, &fx::Stop::position);
    if (points.size() >= 64 || right == points.end())
        return points.size() - 1;
    if (right == points.begin())
        return 0;
    const auto left = right - 1;
    if (at - left->position < .002f)
        return std::size_t(left - points.begin());
    if (right->position - at < .002f)
        return std::size_t(right - points.begin());
    const float k = (at - left->position) / (right->position - left->position);
    auto channel = [&](unsigned bit) {
        return unsigned(std::round(std::lerp(float((left->color >> bit) & 255), float((right->color >> bit) & 255), k)))
               << bit;
    };
    auto color = node.op == fx::Op::Curve ? unsigned(std::lround(255 * level)) * 0x010101u
                                          : channel(16) | channel(8) | channel(0);
    auto index = std::size_t(right - points.begin());
    points.insert(right, {at, color});
    return index;
}
}  // namespace
ui::MenuItem App::filter_menu(bool enabled) const {
    ui::MenuItem root{tr("fx.title")};
    root.children.push_back({tr("fx.stack") + "…", "FX/stack", {}, enabled});
    root.children.push_back({tr("fx.newLayer") + "…", "FX/new", {}, enabled});
    root.children.emplace_back();
    for (auto& group : catalog(enabled))
        root.children.push_back(std::move(group));
#ifndef RETAS_MOBILE
    for (auto& item : plugins.contributions()) {
        if (item.grant == STAR_FILTERS)
            root.children.push_back({item.title,
                                     "SDK_FILTER/" + item.plugin + "/" + item.id + "/" + std::to_string(item.version),
                                     {},
                                     enabled});
    }
#endif
    return root;
}
void App::filter_scroll() {
    if (filter_editor && scene().contains(FilterList))
        filter_editor->scroll = scene().scroll_y(FilterList);
}
void Editor::insert(App& app, fx::Op op) {
    if (draft.nodes.size() >= fx::max_nodes)
        return;
    draft.nodes.push_back(fx::make(op));
    expanded = draft.nodes.size() - 1;
    selected_stop = 0;
    changed(app);
    app.rebuild = true;
    // A long stack opens the new node at the top of the visible region.
    if (app.scene().contains(FilterList))
        app.scene().set_vertical_scroll(FilterList, 100000.f, 40.f * float(*expanded));
    scroll = 40.f * float(*expanded);
}
void Editor::stops(App& app, Id parent, float w, float& y) {
    const auto who = app.filter_editor;
    const auto index = *expanded;
    auto& n = draft.nodes.at(index);
    const bool curve = n.op == fx::Op::Curve;
    const auto h = curve ? 128.f : 52.f;
    selected_stop = std::min(selected_stop, n.stops.size() - 1);
    Widget chart{FilterCurve, parent, Kind::Canvas, {6, y, w - 12, h}};
    chart.accessible_name = chart.tip = tr("fx.stops");
    chart.paint = [who, index, &app, curve](auto& p, Box r) {
        if (index >= who->draft.nodes.size())
            return;
        auto& node = who->draft.nodes[index];
        auto c = ui::palette(app.scene().theme());
        p.control(r, c.elevated, 9, false, c.edge, 1);
        const auto grid = r.inset(9);
        auto ramp = node;
        ramp.enabled = true;
        ramp.opacity = 1;
        if (curve)
            ramp.p[0] = 0;
        auto stages = fx::prepare({1, 1}, {{ramp}});
        const auto& t = stages.steps.front().table;
        if (curve) {
            for (int i = 0; i <= 4; ++i) {
                auto x = grid.x + grid.w * i / 4, y = grid.y + grid.h * i / 4;
                p.line({x, grid.y}, {x, grid.y + grid.h}, c.edge, 1);
                p.line({grid.x, y}, {grid.x + grid.w, y}, c.edge, 1);
            }
            auto at = [&](int i) {
                return ui::Point{grid.x + i * grid.w / 255, grid.y + (255 - int(t[i] & 255)) * grid.h / 255};
            };
            for (int i = 0; i < 255; i += 3)
                p.line(at(i), at(i + 3), c.accent, 1.6f);
        } else {
            for (unsigned i = 0; i < 128; ++i)
                p.box({grid.x + grid.w * i / 128, grid.y, grid.w / 128 + 1, grid.h}, Color::rgb(rgb(t[2 * i])), 0, {},
                      0, 1);
        }
        for (std::size_t i = 0; i < node.stops.size(); ++i) {
            const auto& stop = node.stops[i];
            float x = grid.x + stop.position * grid.w;
            float cy = grid.y + (curve ? 1 - (stop.color & 255) / 255.f : .8f) * grid.h;
            const auto radius = i == who->selected_stop ? 6.f : 4.6f;
            p.box({x - radius - 1, cy - radius - 1, 2 * radius + 2, 2 * radius + 2}, Color::rgb(0x111111), radius + 1);
            p.box({x - radius, cy - radius, 2 * radius, 2 * radius}, Color::rgb(stop.color), radius,
                  i == who->selected_stop ? c.accent : Color::rgb(0xffffff), 2);
        }
    };
    chart.on_event = [who, &app, curve, index, holding = false](auto& scene, Id id, const ui::Event& e) mutable {
        if (app.filter_editor != who || index >= who->draft.nodes.size())
            return;
        if (e.type == Input::Cancel || e.type == Input::Up) {
            holding = false;
            app.rebuild = true;
            return;
        }
        if (e.type != Input::Down && !(holding && e.type == Input::Move))
            return;
        auto& n = who->draft.nodes[index];
        auto grid = scene.bounds(id).inset(9);
        if (grid.empty())
            return;
        float pos = std::clamp((e.position.x - grid.x) / grid.w, 0.f, 1.f);
        float level = std::clamp(1 - (e.position.y - grid.y) / grid.h, 0.f, 1.f);
        if (e.type == Input::Down) {
            holding = true;
            float closest = std::numeric_limits<float>::max();
            for (std::size_t k = 0; k < n.stops.size(); ++k) {
                const auto& item = n.stops[k];
                const auto dist = std::hypot((item.position - pos) * grid.w,
                                             curve ? ((item.color & 255) / 255.f - level) * grid.h : 0.f);
                if (dist < closest) {
                    closest = dist;
                    who->selected_stop = k;
                }
            }
            if (closest > 13 && n.stops.size() < 64)
                who->selected_stop = add_stop(n, pos, level);
            else {
                scene.invalidate(id);
                return;
            }
        }
        auto k = who->selected_stop;
        auto& s = n.stops.at(k);
        if (k && k + 1 < n.stops.size()) {
            float lo = n.stops[k - 1].position, hi = n.stops[k + 1].position;
            const float pad = std::min(.001f, (hi - lo) * .25f);
            if (hi - lo > .0001f)
                s.position = std::clamp(pos, lo + pad, hi - pad);
        }
        if (curve)
            s.color = unsigned(std::lround(level * 255)) * 0x010101u;
        who->changed(app);
        scene.invalidate(id);
    };
    app.put(std::move(chart));
    y += h + 2;
    if (!curve) {
        app.color_button(FilterPicker, parent, {6, y, 32, 32}, n.stops[selected_stop].color, true,
                         [who, index, &app](unsigned rgb) {
                             if (app.filter_editor != who)
                                 return;
                             who->draft.nodes.at(index).stops.at(who->selected_stop).color = rgb & 0xffffff;
                             who->changed(app);
                             app.rebuild = true;
                         });
    }
    app.label(app.dynamic_id++, parent, {curve ? 8.f : 44.f, y, w - (curve ? 82 : 120), 32},
              tr(curve ? "fx.stops" : "fx.selected"), 12);
    app.icon(
        FilterAddPoint, parent, {w - 71, y, 31, 32}, Glyph::Add, tr("fx.point"),
        [who, index, &app] {
            auto& node = who->draft.nodes.at(index);
            auto k = std::min(who->selected_stop, node.stops.size() - 2);
            auto& a = node.stops[k];
            auto& b = node.stops[k + 1];
            who->selected_stop =
                add_stop(node, (a.position + b.position) * .5f, ((a.color & 255) + (b.color & 255)) / 510.f);
            who->changed(app);
            app.rebuild = true;
        },
        false, n.stops.size() < 64, 15);
    app.icon(
        FilterRemovePoint, parent, {w - 35, y, 31, 32}, Glyph::Remove, tr("fx.removePoint"),
        [who, index, &app] {
            auto& points = who->draft.nodes.at(index).stops;
            if (!who->selected_stop || who->selected_stop + 1 >= points.size())
                return;
            points.erase(points.begin() + who->selected_stop);
            --who->selected_stop;
            who->changed(app);
            app.rebuild = true;
        },
        false, selected_stop > 0 && selected_stop + 1 < n.stops.size(), 15);
    y += 34;
}
void Editor::controls(App& app, Id parent, float w, float& y) {
    auto who = app.filter_editor;
    const auto index = *expanded;
    auto& node = draft.nodes.at(index);
    const auto& def = fx::describe(node.op);
    auto set = [who, &app, index](unsigned field, float v) {
        auto& n = who->draft.nodes.at(index);
        if (field == 8)
            n.opacity = std::clamp(std::round(v) * .01f, 0.f, 1.f);
        else
            fx::change(n, field, v);
        who->changed(app, field == 8);
        return field == 8 ? std::round(n.opacity * 100) : n.p[field];
    };
    auto row = [&](unsigned field, float lo, float hi, float initial, std::string caption) {
        auto x = std::min(121.f, .36f * w);
        Id id = FilterParam + field * 3;
        app.label(id + 1, parent, {10, y, x - 12, 32}, caption, 12);
        if (field < 8 && def.fields[field].label == "directions") {
            const auto step = (w - x - 8) / 4;
            for (unsigned i = 0; i < 4; ++i) {
                const auto flag = 1u << i;
                auto icon = std::array{Glyph::Back, Glyph::Up, Glyph::Forward, Glyph::Down}[i];
                auto name = tr(std::array{"export.left", "export.top", "export.right", "export.bottom"}[i]);
                app.icon(
                    app.dynamic_id++, parent, {x + i * step, y, step - 2, 29}, icon, name,
                    [&app, set, initial, field, flag] {
                        set(field, float(unsigned(initial) ^ flag));
                        app.rebuild = true;
                    },
                    (unsigned(initial) & flag) != 0, true, 15);
            }
        } else if (field < 8 && def.fields[field].label == "densityMode") {
            app.dropdown(id, parent, {x, y, w - x - 9, 31},
                         {tr("pattern.fixed"), tr("pattern.luma"), tr("pattern.alpha")}, std::size_t(initial),
                         [&app, set, field](auto i) {
                             set(field, float(i));
                             app.rebuild = true;
                         });
        } else if (field < 8 && def.fields[field].label == "shape") {
            app.dropdown(id, parent, {x, y, w - x - 9, 31},
                         {tr("fx.dots"), tr("fx.lines"), tr("fx.diamonds"), tr("fx.crosses")}, std::size_t(initial),
                         [set, field](auto i) { set(field, float(i)); });
        } else if (lo == 0 && hi == 1) {
            app.icon(
                id, parent, {w - 41, y, 34, 32}, initial ? Glyph::Check : Glyph::Rectangle, caption,
                [&app, set, field, initial] {
                    set(field, !initial);
                    app.rebuild = true;
                },
                initial, true, 16);
        } else if (field < 8 && (def.fields[field].label == "channel" || def.fields[field].label == "range")) {
            auto channel = def.fields[field].label == "channel";
            app.dropdown(id, parent, {x, y, w - x - 9, 31},
                         channel ? std::vector<std::string>{"RGB", tr("fx.p.red"), tr("fx.p.green"), tr("fx.p.blue")}
                                 : std::vector<std::string>{tr("fx.all"), tr("fx.shadows"), tr("fx.midtones"),
                                                            tr("fx.highlights")},
                         std::size_t(initial), [set, field](auto i) { set(field, float(i)); });
        } else {
            Widget bar{id, parent, Kind::Slider, {x, y, w - x - 64, 32}};
            bar.minimum = lo;
            bar.maximum = hi;
            bar.value = initial;
            bar.tip = bar.accessible_name = caption;
            bar.on_event = [set, field, initial, held = false](auto& scene, Id id, const ui::Event& e) mutable {
                if (e.type == Input::Up) {
                    held = false;
                    return;
                }
                const bool undo = e.type == Input::Cancel;
                if (e.type != Input::Change && !(held && undo))
                    return;
                auto value = set(field, undo ? initial : float(scene.get(id).value));
                held = !undo && scene.captured() == id;
                scene.set_value(id, value);
                scene.set_text(id + 2, number(value) + (field == 8 ? "%" : ""));
            };
            app.put(std::move(bar));
            app.label(id + 2, parent, {w - 61, y, 56, 32}, number(initial) + (field == 8 ? "%" : ""), 12,
                      Align::Center);
        }
        y += 33;
    };
    row(8, 0, 100, std::round(node.opacity * 100), tr("layers.opacity"));
    for (unsigned j = 0; j < def.count; ++j) {
        const auto& p = def.fields[j];
        if (node.op == fx::Op::Tone && j == 1 && node.p[4])
            continue;
        if ((p.label == "red" || p.label == "paperR" || p.label == "targetR") && node.op != fx::Op::Grayscale) {
            const auto swatch =
                std::uint32_t(node.p[j]) << 16 | std::uint32_t(node.p[j + 1]) << 8 | std::uint32_t(node.p[j + 2]);
            app.label(app.dynamic_id++, parent, {10, y, w - 61, 34},
                      tr(p.label == "paperR" ? "fx.second" : "picker.choose"), 12);
            app.color_button(app.dynamic_id++, parent, {w - 42, y, 34, 34}, swatch, true,
                             [&app, who, index, j](unsigned v) {
                                 if (app.filter_editor != who)
                                     return;
                                 auto& n = who->draft.nodes.at(index);
                                 for (unsigned k = 0; k < 3; ++k)
                                     fx::change(n, j + k, float((v >> (16 - 8 * k)) & 255));
                                 who->changed(app);
                                 app.rebuild = true;
                             });
            y += 37;
            j += 2;
            continue;
        }
        row(j, p.low, p.high, node.p[j], tr("fx.p." + std::string(p.label)));
    }
    if (!node.stops.empty())
        stops(app, parent, w, y);
    const float step = std::min(34.f, (w - 48) / 5.f);
    const float x = w - 5 * step - 6;
    app.label(app.dynamic_id++, parent, {9, y, x - 12, 32}, tr(node.mask_source ? "fx.linkedMask" : "fx.mask"), 12);
    app.icon(
        FilterPaintMask, parent, {x, y, step, 32}, node.mask_source ? Glyph::BreakLink : Glyph::Pen,
        tr(node.mask_source ? "fx.detachPaint" : "fx.paintMask"), [&app] { app.edit_filter_mask(false); }, false, true,
        16);
    app.icon(
        FilterLinkMask, parent, {x + step, y, step, 32}, Glyph::Link, tr("matte.title"),
        [&app] { app.edit_filter_mask(true); }, bool(node.mask_source), !app.masks.busy(), 15);
    app.icon(
        FilterMaskToggle, parent, {x + 2 * step, y, step, 32}, node.mask_enabled ? Glyph::Eye : Glyph::EyeOff,
        tr("layers.showMask"),
        [&app, who, index] {
            auto& n = who->draft.nodes[index];
            n.mask_enabled = !n.mask_enabled;
            who->changed(app);
            app.rebuild = true;
        },
        false, bool(node.mask), 16);
    app.icon(
        FilterMaskInvert, parent, {x + 3 * step, y, step, 32}, Glyph::MaskInvert, tr("layers.invertMask"),
        [&app, who, index] {
            auto& n = who->draft.nodes[index];
            n.mask_inverted = !n.mask_inverted;
            who->changed(app);
            app.rebuild = true;
        },
        node.mask_inverted, bool(node.mask), 16);
    app.icon(
        FilterClearMask, parent, {x + 4 * step, y, step, 32}, Glyph::Remove, tr("layers.removeMask"),
        [&app, who, index] {
            auto& n = who->draft.nodes[index];
            n.mask.reset();
            n.mask_source.reset();
            n.mask_enabled = true;
            n.mask_inverted = false;
            who->changed(app);
            app.rebuild = true;
        },
        false, bool(node.mask), 16);
    y += 38;
}
void App::filter_panel(Box viewport) {
    auto f = filter_editor;
    if (!f || f->published)
        return;
    if (!f->current(*this)) {
        close_filters(false);
        return;
    }
    if (f->surface) {
        auto dock = panels.detached.find(f->surface);
        if (dock != panels.detached.end()) {
            f->anchor.x += dock->second.x;
            f->anchor.y += dock->second.y;
        }
        f->surface = 0;
    }
    const auto safe = liquid.walls.empty() ? viewport : liquid.walls.clipped(viewport);
    if (safe.w < 176 || safe.h < 140)
        return;
    const float w = std::min(392.f, safe.w - 14);
    float content = std::max(53.f, 40.f * f->draft.nodes.size());
    if (f->expanded && *f->expanded < f->draft.nodes.size()) {
        const auto& node = f->draft.nodes[*f->expanded];
        const auto& def = fx::describe(node.op);
        content += 33 + 38 + 37;
        for (unsigned i = 0; i < def.count; ++i) {
            const auto key = def.fields[i].label;
            if (node.op == fx::Op::Tone && i == 1 && node.p[4])
                continue;
            if ((key == "red" || key == "paperR" || key == "targetR") && node.op != fx::Op::Grayscale) {
                content += 37;
                i += 2;
            } else
                content += 33;
        }
        if (!node.stops.empty())
            content += node.op == fx::Op::Curve ? 164 : 88;
    }
    const float h = std::min({581.f, safe.h - 14, 134.f + content});
    auto anchor = f->anchor;
    if (anchor.empty())
        anchor = {safe.x + safe.w - 8, safe.y + 65, 0, 0};
    float x = anchor.x > w + safe.x + 13 ? anchor.x - w - 6 : anchor.x + anchor.w + 6;
    auto bounds = Box{std::clamp(x, safe.x + 7, safe.x + safe.w - w - 7),
                      std::clamp(anchor.y - 44, safe.y + 7, safe.y + safe.h - h - 7), w, h};
    Widget pop{FilterFlyout, 0, Kind::Modal, bounds, 82};
    pop.plain = true;
    pop.radius = 17;
    pop.translucent = preferences_.placement != GlassPlacement::Off;
    pop.on_event = [this, bounds](auto&, Id, const ui::Event& e) {
        if (e.type == Input::Dismiss || (e.type == Input::Down && !bounds.contains(e.position)))
            close_filters(false);
    };
    put(std::move(pop));
    const float step = w < 278 ? 30 : 36;
    label(dynamic_id++, FilterFlyout, {14, 8, w - 2 * step - 24, 32},
          tr(f->group    ? "fx.folder"
             : f->create ? "fx.newLayer"
                         : "fx.stack") +
              " · " + std::to_string(f->draft.nodes.size()),
          15);
    icon(
        FilterPreview, FilterFlyout, {w - 2 * step - 9, 7, step - 2, 33}, f->show ? Glyph::Eye : Glyph::EyeOff,
        tr("fx.preview"),
        [this, f] {
            f->show = !f->show;
            f->changed(*this);
            rebuild = true;
        },
        f->show, true, 17);
    icon(
        FilterAdd, FilterFlyout, {w - step - 7, 7, step - 2, 33}, Glyph::Add, tr("fx.add"),
        [this, f] {
            auto origin = scene().bounds(FilterAdd);
            scene().context_menu(FilterAdd, {origin.x, origin.y + origin.h}, catalog(true), [this, f](auto action) {
                if (f != filter_editor || !action.starts_with("FX/"))
                    return;
                for (const auto& d : fx::catalog())
                    if (action.substr(3) == d.key) {
                        f->insert(*this, d.op);
                        return;
                    }
            });
        },
        false, f->draft.nodes.size() < fx::max_nodes, 17);
    const float footer = h < 246 ? 49 : 80;
    const float window = h - 47 - footer;
    put({FilterList, FilterFlyout, Kind::Group, {7, 46, w - 14, window}});
    float y = 0;
    const float full = w - 24;
    const float side = full < 320 ? 27 : 32;
    if (f->draft.nodes.empty())
        label(dynamic_id++, FilterList, {8, 8, full - 16, 36}, tr("fx.empty"), 13, Align::Center);
    for (std::size_t i = 0; i < f->draft.nodes.size(); ++i) {
        auto& node = f->draft.nodes[i];
        const auto count = f->draft.nodes.size();
        const bool selected = f->expanded == i;
        const auto title_text = title(node.op);
        auto task = [this, i, f](int action) {
            if (f != filter_editor || i >= f->draft.nodes.size())
                return;
            auto& items = f->draft.nodes;
            auto& n = items[i];
            switch (action) {
            case 0:
                n.enabled = !n.enabled;
                break;
            case 1:
                if (i) {
                    std::swap(items[i - 1], n);
                    f->expanded = i - 1;
                }
                break;
            case 2:
                if (i + 1 < items.size()) {
                    std::swap(items[i + 1], n);
                    f->expanded = i + 1;
                }
                break;
            case 3:
                items.erase(items.begin() + i);
                f->expanded.reset();
                break;
            case 4: {
                auto def = fx::make(n.op);
                n.p = def.p;
                n.stops = std::move(def.stops);
                n.opacity = 1;
                break;
            }
            case 5:
                if (items.size() < fx::max_nodes) {
                    auto copy = n;
                    items.insert(items.begin() + i + 1, std::move(copy));
                    f->expanded = i + 1;
                }
                break;
            }
            f->selected_stop = 0;
            f->changed(*this);
            rebuild = true;
        };
        auto base = i ? dynamic_id : Id(FilterStackRow);
        if (i)
            dynamic_id += 8;
        icon(
            base, FilterList, {0, y, side, 35}, node.enabled ? Glyph::Eye : Glyph::EyeOff,
            tr(node.enabled ? "fx.disabled" : "fx.enabled"), [task] { task(0); }, false, true, 16);
        const float controls = side * (full > 292 ? 3 : 1);
        Widget line{base + 1, FilterList, Kind::Button, {side + 2, y, full - controls - side - 5, 35}};
        line.selected = selected;
        line.plain = true;
        line.radius = 8;
        line.tip = line.accessible_name = title_text;
        line.paint = [this, selected, title_text, op = node.op, mask = bool(node.mask), enabled = node.enabled](auto& p,
                                                                                                                Box b) {
            const auto colors = ui::palette(scene().theme());
            auto ink = selected ? colors.on_accent : colors.ink;
            if (!enabled)
                ink.a *= .57f;
            symbols::draw(p, {b.x + 5, b.y, 22, b.h}, op, ink);
            float right = b.x + b.w - 22;
            glyph(p, {right, b.y, 20, b.h}, selected ? Glyph::Down : Glyph::Expand, ink, 13);
            if (mask && b.w > 125) {
                right -= 21;
                glyph(p, {right, b.y, 18, b.h}, Glyph::MaskInvert, ink, 14);
            }
            p.text({b.x + 34, b.y, std::max(0.f, right - b.x - 34), b.h}, title_text, ink, 13);
        };
        line.on_event = [this, i, f, selected](auto&, Id, const ui::Event& e) {
            if (e.type != Input::Action || filter_editor != f)
                return;
            if (selected)
                f->expanded.reset();
            else
                f->expanded = i;
            f->selected_stop = 0;
            rebuild = true;
        };
        put(std::move(line));
        if (full > 292) {
            icon(
                base + 2, FilterList, {full - 3 * side, y, side, 35}, Glyph::Up, tr("fx.earlier"), [task] { task(1); },
                false, i > 0, 15);
            icon(
                base + 3, FilterList, {full - 2 * side, y, side, 35}, Glyph::Down, tr("fx.later"), [task] { task(2); },
                false, i + 1 < count, 15);
        }
        icon(
            base + 4, FilterList, {full - side, y, side, 35}, Glyph::Remove, tr("fx.remove"), [task] { task(3); },
            false, true, 16);
        y += 40;
        if (!selected)
            continue;
        f->controls(*this, FilterList, full, y);
        if (full <= 292) {
            icon(
                base + 2, FilterList, {6, y, 31, 30}, Glyph::Up, tr("fx.earlier"), [task] { task(1); }, false, i > 0,
                15);
            icon(
                base + 3, FilterList, {39, y, 31, 30}, Glyph::Down, tr("fx.later"), [task] { task(2); }, false,
                i + 1 < count, 15);
        }
        icon(
            base + 5, FilterList, {full - 70, y, 32, 30}, Glyph::Duplicate, tr("fx.copy"), [task] { task(5); }, false,
            count < fx::max_nodes, 15);
        icon(
            base + 6, FilterList, {full - 36, y, 32, 30}, Glyph::Reset, tr("fx.reset"), [task] { task(4); }, false,
            true, 15);
        y += 37;
    }
    scene().set_vertical_scroll(FilterList, y + 4, f->scroll, 40);
    if (footer > 50)
        label(FilterInfo, FilterFlyout, {12, h - footer, w - 24, 27},
              tr(f->failed                ? "fx.failed"
                 : f->show && !f->picture ? "fx.busy"
                                          : "fx.hint"),
              12, Align::Center);
    const auto half = (w - 34) / 2;
    button(FilterCancel, FilterFlyout, {12, h - 45, half, 34}, tr("dialogs.cancel"), [this] { close_filters(false); });
    button(
        FilterApply, FilterFlyout, {22 + half, h - 45, half, 34}, tr("fx.apply"), [this] { close_filters(true); }, true,
        !f->failed && f->draft != f->initial && (!f->create || !f->draft.nodes.empty()));
}
}  // namespace retas::studio
